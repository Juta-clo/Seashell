#include <assert.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

#include <linc/array.h>
#include "lexer.h"
#include "linc/xsys.h"
#include "state.h" // IWYU pragma: keep
#include "utils.h"

typedef struct {
    lx_mode mode;
    lx_mode prev_mode;
    lx_tok *cur_tok;
    const char *part_start;
    const char *cur_ch;
    size_t i;
    const char *cmd;
    size_t n;
    bool esc_pending;
    bool comment_pending;
    int status;
    lx_kind kind;
    int paren_count;
    bool word_active;
} lx_scan;

#define TOK_ENT(_kind, _str, _rend_str, _redir, _delim) \
    [_kind] = { \
        .kind = (_kind), \
        .str = (_str), \
        .rend_str = (_rend_str), \
        .len = sizeof(_str) - 1, \
        .delim = (_delim), \
        .redir = (_redir) \
    }

#define TOK_RDR(_kind, _str, _def_io) \
    [_kind] = { \
        .kind = (_kind), \
        .str = (_str), \
        .rend_str = (_str), \
        .len = sizeof(_str) - 1, \
        .delim = true, \
        .redir = true, \
        .def_io = (_def_io), \
    }

#define TOK_SHELL(_kind, _str) \
    TOK_ENT(_kind, _str, _str, false, true)

[[maybe_unused]] const static struct {
    lx_kind kind;
    char *str;
    char *rend_str;
    size_t len;
    bool delim;
    bool redir;
    int def_io;
} tok_ents[LX_TOK_END] = {
    TOK_RDR(LX_TOK_RDR_IN,   "<",  0),
    TOK_RDR(LX_TOK_RDR_OUT,  ">",  1),
    TOK_RDR(LX_TOK_FD_IN,    "<&", 0),
    TOK_RDR(LX_TOK_FD_OUT,   ">&", 1),
    TOK_RDR(LX_TOK_APPEND,   ">>", 1),
    TOK_RDR(LX_TOK_RDR_EXCL, ">?", 1),
    TOK_RDR(LX_TOK_RDR_IO,   "<>", 0),
    TOK_SHELL(LX_TOK_PIPE,   "|"),
    TOK_SHELL(LX_TOK_AMPER,  "&"),
    TOK_SHELL(LX_TOK_AND_IF, "&&"),
    TOK_SHELL(LX_TOK_OR_IF,  "||"),
    TOK_SHELL(LX_TOK_LPAREN, "("),
    TOK_SHELL(LX_TOK_RPAREN, ")"),
    TOK_SHELL(LX_TOK_LBRACE, "{"),
    TOK_SHELL(LX_TOK_RBRACE, "}"),
    TOK_SHELL(LX_TOK_SEMI,   ";"),
    TOK_ENT(LX_TOK_CMD_SUB,  "$(",      "$(",      false, false),
    TOK_ENT(LX_TOK_PROC_SUB, "<(",      "$<",      false, false),
    TOK_ENT(LX_TOK_IO_NUM,   "io",      "io",      false, false),
    TOK_ENT(LX_TOK_WORD,     "word",    "word",    false, false),
    TOK_ENT(LX_TOK_UNKNOWN,  "unknown", "unknown", false, false),
    TOK_ENT(LX_TOK_EOF,      "eof",     "eof",     false, false),
    TOK_ENT(LX_TOK_NL,       "\n",      "\\n",     false, true),
    TOK_ENT(LX_TOK_SPACE,    " ",       "SPACE",   false, true),
};

char *lx_tok_str(lx_kind kind) {
    return tok_ents[kind].rend_str;
}

int lx_rdr_def_io(lx_kind kind) {
    ASSERT(tok_ents[kind].redir);
    return tok_ents[kind].def_io;
}

void log_toks(da_tok *toks) {
    if (!toks)
        return;

    if (toks->size == 0) {
        LOG_INFO("tokens = { NONE }");
        return;
    }

    LOG_INFO("tokens = {");

    for (size_t i = 0; i < toks->size; ++i) {
        lx_tok *tok = &toks->data[i];

        if (tok->kind == LX_TOK_WORD) {
            for (size_t i = 0; i < tok->parts.size; ++i) {
                lx_part *part = &tok->parts.data[i];

                if (part->quote == LX_Q_DOUBLE) {
                    LOG_INFO("    [\"%s\"], i=%d, n=%d", tok->parts.data->raw,
                            tok->i, tok->n);
                } else if (part->quote == LX_Q_SINGLE) {
                    LOG_INFO("    ['%s'], i=%d, n=%d", tok->parts.data->raw,
                            tok->i, tok->n);
                } else {
                    LOG_INFO("    [%s], i=%d, n=%d", tok->parts.data->raw,
                            tok->i, tok->n);
                }
            }
        } else {
            LOG_INFO("    %s, i=%d, n=%d", tok_ents[tok->kind].str,
                    tok->i, tok->n);
        }
    }

    LOG_INFO("}");
}

static lx_kind get_kind(const char *cur_char, bool last) {
    if (!last) {
        for (int i = LX_TOK_BEGIN + 1; i < LX_TOK_END; ++i) {
            if (tok_ents[i].len != 2)
                continue;
            if (strncmp(tok_ents[i].str, cur_char, 2) == 0)
                return tok_ents[i].kind;
        }
    }

    for (int i = LX_TOK_BEGIN; i < LX_TOK_END; ++i) {
        if (tok_ents[i].len != 1)
            continue;
        if (strncmp(tok_ents[i].str, cur_char, 1) == 0)
            return tok_ents[i].kind;
    }

    return LX_TOK_UNKNOWN;
}

static void ensure_tok(da_tok *toks, lx_kind kind, lx_scan *scan) {
    if (kind == LX_TOK_WORD)
        scan->word_active = true;

    if (!toks)
        return;

    if (!scan->cur_tok) {
        lx_tok *tok = linc_array_push(toks);

        *tok = (lx_tok){
            .kind = kind,
            .i = scan->cur_ch - scan->cmd
        };

        scan->cur_tok = tok;
    }
}

static void ensure_part(lx_scan *scan, lx_quote quote) {
    if (!scan->cur_tok)
        return;

    if (!scan->part_start) {
        lx_part *part = linc_array_push(&scan->cur_tok->parts);
        *part = (lx_part){ .quote = quote };
        scan->part_start = scan->cur_ch;
    }
}

static int lex_io_num(const lx_scan *scan) {
    const lx_tok *tok = scan->cur_tok;
    int io_num;

    for (const char *c = tok->parts.data[0].raw; *c != '\0'; ++c)
        if (*c < 48 || *c > 57)
            return LX_FAIL;

    if (get_int(tok->parts.data[0].raw, &io_num, GET_INT_NON_NEG) == -1) {
        LOG_INFO("io-num conversion failed: %s", tok->parts.data[0].raw);
        return LX_FAIL;
    }

    return io_num;
}

static void classify_word(lx_tok *word) {
    ASSERT(word && word->kind == LX_TOK_WORD);

    lx_part *part = &word->parts.data[0];

    if (word->parts.size > 1 || part->quote != LX_Q_NONE) {
        word->spec = LX_SP_NONE;
        return;
    }

    char *endptr;
    strtol(word->parts.data[0].raw, &endptr, 10);
    word->is_num = (*endptr == '\0');

    if (STREQ("if", part->raw)) {
        word->spec = LX_SP_IF;
    } else if (STREQ("else", part->raw)) {
        word->spec = LX_SP_ELSE;
    } else if (STREQ("while", part->raw)) {
        word->spec = LX_SP_WHILE;
    } else if (STREQ("for", part->raw)) {
        word->spec = LX_SP_FOR;
    } else if (STREQ("!", part->raw)) {
        word->spec = LX_SP_NEGATE;
    } else if (STREQ("switch", part->raw)) {
        word->spec = LX_SP_SWITCH;
    } else if (STREQ("case", part->raw)) {
        word->spec = LX_SP_CASE;
    } else if (STREQ("in", part->raw)) {
        word->spec = LX_SP_IN;
    } else {
        word->spec = LX_SP_SIMPLE;
    }
}

static void try_end_tok(lx_scan *scan, lx_kind delim) {
    scan->word_active = false;

    if (!scan->cur_tok)
        return;

    if (scan->cur_tok->kind != LX_TOK_WORD) {
        scan->cur_tok->i = scan->cur_ch - scan->cmd;
        scan->cur_tok->n = tok_ents[scan->cur_tok->kind].len;
        scan->cur_tok = nullptr;
        return;
    } else {
        classify_word(scan->cur_tok);
        scan->cur_tok->n = (scan->cur_ch - scan->cmd) - scan->cur_tok->i;

        if (!tok_ents[delim].redir) {
            scan->cur_tok = nullptr;
            return;
        }
    }

    if (scan->cur_tok->is_num) {
        int io_num = lex_io_num(scan);

        if (io_num != LX_FAIL) {
            lx_free_tok(scan->cur_tok);
            scan->cur_tok->kind = LX_TOK_IO_NUM;
            scan->cur_tok->io_num = io_num;
        }
    }

    scan->cur_tok = nullptr;
}

static void try_end_part(lx_scan *scan) {
    ASSERT(scan);

    if (!scan->cur_tok || !scan->part_start)
        return;

    da_part *parts = &scan->cur_tok->parts;
    lx_part *part = &parts->data[parts->size - 1];

    size_t len = 0;
    for (const char *c = scan->part_start; c != scan->cur_ch; ++c)
        ++len;

    part->raw = xmalloc(len + 1);

    memcpy(part->raw, scan->part_start, len);
    part->raw[len] = '\0';

    part->i = scan->part_start - scan->cmd;
    part->n = strlen(part->raw);

    scan->part_start = nullptr;
}

static void scan_advance(lx_scan *scan, size_t n) {
    ASSERT_(LEQ, n, scan->n - scan->i);

    scan->i += n;
    scan->cur_ch += n;
    scan->kind = get_kind(scan->cur_ch, (scan->i == scan->n - 1));
}

static void handle_single_quote(lx_scan *scan) {
    if (*scan->cur_ch == '\'') {
        try_end_part(scan);
        scan->mode = LX_M_NORMAL;
    }
}

static void handle_double_quote(lx_scan *scan, lx_kind kind) {
    if (scan->esc_pending) {
        scan->esc_pending = false;
    } else if (*scan->cur_ch == '\\') {
        scan->esc_pending = true;
    } else if (*scan->cur_ch == '"') {
        try_end_part(scan);
        scan->mode = LX_M_NORMAL;
    } else if (kind == LX_TOK_CMD_SUB || kind == LX_TOK_PROC_SUB) {
        int rp = lx_get_rparen(
            &scan->cur_ch[1],
            scan->n - (&scan->cur_ch[1] - scan->cmd)
        );

        if (rp == -1) {
            scan->cur_ch = &scan->cmd[scan->n - 1];
            scan->i = scan->n - 1;
            scan->status = LX_ERRMISSINGDLIM;
        } else {
            scan_advance(scan, rp + 1);
        }
    }
}

static int tokenize(const char *cmd, size_t n, da_tok *toks, int *closing_i) {
    ASSERT(cmd);

    if (toks)
        *toks = (da_tok){0};

    if (n == 0)
        return LX_OK;

    lx_scan scan = {
        .mode = LX_M_NORMAL,
        .prev_mode = LX_M_NORMAL,
        .cur_ch = cmd,
        .cmd = cmd,
        .n = n,
        .status = LX_OK,
        .kind = get_kind(cmd, n == 1)
    };

    for (; scan.i < scan.n; scan_advance(&scan, 1)) {
        if (scan.mode == LX_M_NORMAL) {
            if (scan.esc_pending) {
                scan.esc_pending = false;
                continue;
            }

            if (*scan.cur_ch == '#' && !scan.word_active)
                scan.comment_pending = true;

            if (scan.comment_pending) {
                if (*scan.cur_ch == '\n')
                    scan.comment_pending = false;

                continue;
            }

            if (*scan.cur_ch == '"') {
                scan.mode = LX_M_DOUBLEQ;

                try_end_part(&scan);
                ensure_tok(toks, LX_TOK_WORD, &scan);
                scan_advance(&scan, 1);
                ensure_part(&scan, LX_Q_DOUBLE);

                if (scan.i >= scan.n)
                    break;

                handle_double_quote(&scan, scan.kind);
            } else if (*scan.cur_ch == '\'') {
                scan.mode = LX_M_SINGLEQ;

                try_end_part(&scan);
                ensure_tok(toks, LX_TOK_WORD, &scan);
                scan_advance(&scan, 1);
                ensure_part(&scan, LX_Q_SINGLE);

                if (scan.i >= scan.n)
                    break;

                handle_single_quote(&scan);
            } else if (scan.kind == LX_TOK_NL) {
                try_end_part(&scan);
                try_end_tok(&scan, LX_TOK_SPACE);
            } else if (*scan.cur_ch == ' ' || *scan.cur_ch == '\t') {
                try_end_part(&scan);
                try_end_tok(&scan, LX_TOK_SPACE);
            } else if(*scan.cur_ch == '\\') {
                ensure_tok(toks, LX_TOK_WORD, &scan);
                ensure_part(&scan, LX_Q_NONE);
                scan.esc_pending = true;
            } else if (scan.kind == LX_TOK_CMD_SUB ||
                       scan.kind == LX_TOK_PROC_SUB) {
                ensure_tok(toks, LX_TOK_WORD, &scan);
                ensure_part(&scan, LX_Q_NONE);

                int rp = lx_get_rparen(
                    &scan.cur_ch[1],
                    n - (&scan.cur_ch[1] - cmd)
                );

                if (rp == -1) {
                    scan_advance(&scan, scan.n - 1 - scan.i);
                    scan.status = LX_ERRMISSINGDLIM;
                } else {
                    scan_advance(&scan, rp + 1);
                }
            } else if (tok_ents[scan.kind].delim) {
                try_end_part(&scan);
                try_end_tok(&scan, scan.kind);

                if (closing_i) {
                    if (scan.kind == LX_TOK_LPAREN) {
                        ++scan.paren_count;
                    } else if (scan.kind == LX_TOK_RPAREN) {
                        if (--scan.paren_count == 0) {
                            *closing_i = scan.i;
                            return scan.status;
                        }
                    }
                }

                ensure_tok(toks, scan.kind, &scan);
                try_end_tok(&scan, scan.kind);

                scan_advance(&scan, tok_ents[scan.kind].len - 1);
            } else if (scan.kind == LX_TOK_UNKNOWN) {
                ensure_tok(toks, LX_TOK_WORD, &scan);
                ensure_part(&scan, LX_Q_NONE);
            }
        } else if (scan.mode == LX_M_DOUBLEQ) {
            handle_double_quote(&scan, scan.kind);
        } else {
            handle_single_quote(&scan);
        }
    }

    if (scan.mode == LX_M_DOUBLEQ || scan.mode == LX_M_SINGLEQ)
        scan.status = LX_ERRNOENDQUOTE;

    if (scan.esc_pending)
        scan.status = LX_ERREMPTYESC;

    try_end_part(&scan);
    try_end_tok(&scan, LX_TOK_EOF);

    if (false)
        log_toks(toks);

    return scan.status;
}

int lx_get_rparen(const char *str, size_t n) {
    ASSERT(str);

    if (n == 0 || str[0] != '(')
        return -1;

    int closing_i = -1;
    tokenize(str, n, nullptr, &closing_i);
    return closing_i;
}

int lx_tokenize(const char *cmd, size_t n, da_tok *toks) {
    return tokenize(cmd, n, toks, nullptr);
}

char *lx_word_str(lx_tok *tok) {
    static char out[BUFSIZ];

    for (size_t part_i = 0; part_i < tok->parts.size; ++part_i) {
        lx_part *part = &tok->parts.data[part_i];

        if (part->quote == LX_Q_NONE) {
            snprintf(out, BUFSIZ - 1, "%s", part->raw);
        } else if (part->quote == LX_Q_DOUBLE) {
            snprintf(out, BUFSIZ - 1, "\"%s\"", part->raw);
        } else if (part->quote == LX_Q_SINGLE) {
            snprintf(out, BUFSIZ - 1, "'%s'", part->raw);
        }
    }

    return out;
}

bool lx_is_redir(lx_kind kind) {
    return tok_ents[kind].redir;
}

void lx_shift_toks(int shift, size_t shift_n, lx_tok *toks) {
    if (shift == 0)
        return;

    for (size_t i = 0; i < shift_n; ++i) {
        toks[i].i += shift;

        if (toks[i].kind == LX_TOK_WORD)
            for (size_t y = 0; y < toks[i].parts.size; ++y)
                toks[i].parts.data[y].i += shift;
    }
}

void lx_tkcpy(lx_tok *dest, lx_tok *src, linc_allo *allo) {
    *dest = *src;

    if (src->kind == LX_TOK_WORD) {
        dest->parts = (da_part){0};

        if (allo)
            dest->parts.allo = *allo;

        for (size_t i = 0; i < src->parts.size; ++i) {
            lx_part *src_part = &src->parts.data[i];
            lx_part *dest_part = linc_array_push(&dest->parts);

            *dest_part = *src_part;

            if (allo) {
                dest_part->raw = strdup_alloc(src_part->raw, allo);
            } else {
                dest_part->raw = xstrdup(src_part->raw);
            }
        }
    }
}

void lx_free_tok(lx_tok *tok) {
    if (tok->kind == LX_TOK_WORD) {
        for (size_t i = 0; i < tok->parts.size; ++i)
            free(tok->parts.data[i].raw);

        linc_array_free(&tok->parts);
    }
}

void lx_free(da_tok *toks) {
    if (!toks)
        return;

    for (size_t i = 0; i < toks->size; ++i)
        lx_free_tok(&toks->data[i]);

    linc_array_free(toks);
    *toks = (da_tok){0};
}

char *lx_errstr(lx_status stat) {
    switch (stat) {
    case LX_ERRNOENDQUOTE:    return "lex error finding matching '\"'";
    case LX_ERREMPTYESC:      return "lex error on '\\'";
    case LX_ERRMISSINGDLIM:   return "lex error finding matching ')'";
    case LX_OK:               return "success";
    default:                  return "???";
    }
}
