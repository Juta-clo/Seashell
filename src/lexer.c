#include <assert.h>
#include <ctype.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

#include <linc/array.h>
#include "lexer.h"
#include "linc/xsys.h"
#include "state.h" // IWYU pragma: keep
#include "utils.h"

#define ISSPACE(_c) \
    (isspace((unsigned char)(_c)) && (_c) != '\n')

#define SRC_I(_l) \
    (size_t)((_l)->cur_ch - (_l)->src)

#define AT_EOF(_l) \
    (SRC_I(_l) == (_l)->src_n)

#define TOK_ENT(_kind, _str, _rend_str, _redir, _delim, _word_part) \
    [_kind] = { \
        .kind = (_kind), \
        .str = (_str), \
        .rend_str = (_rend_str), \
        .len = sizeof(_str) - 1, \
        .delim = (_delim), \
        .redir = (_redir), \
        .word_part = (_word_part), \
    }

#define TOK_WORD(_kind, _str) \
    TOK_ENT(_kind, _str, _str, false, false, true)

#define TOK_RDR(_kind, _str, _def_io) \
    [_kind] = { \
        .kind = (_kind), \
        .str = (_str), \
        .rend_str = (_str), \
        .len = sizeof(_str) - 1, \
        .delim = true, \
        .redir = true, \
        .default_io = (_def_io), \
    }

#define TOK_SHELL(_kind, _str, _rend_str) \
    TOK_ENT(_kind, _str, _rend_str, false, true, false)

typedef struct {
    lx_kind kind;
    char *str;
    char *rend_str;
    size_t len;
    int default_io;
    bool delim;
    bool redir;
    bool word_part;
} tok_ent;

tok_ent tok_ents[LX_TOK_END] = {
    TOK_RDR(LX_TOK_RDR_IN,    "<",  0),
    TOK_RDR(LX_TOK_RDR_OUT,   ">",  1),
    TOK_RDR(LX_TOK_FD_IN,     "<&", 0),
    TOK_RDR(LX_TOK_FD_OUT,    ">&", 1),
    TOK_RDR(LX_TOK_APPEND,    ">>", 1),
    TOK_RDR(LX_TOK_RDR_EXCL,  ">?", 1),
    TOK_RDR(LX_TOK_RDR_IO,    "<>", 0),
    TOK_SHELL(LX_TOK_PIPE,    "|", "|"),
    TOK_SHELL(LX_TOK_AMPER,   "&",  "&"),
    TOK_SHELL(LX_TOK_AND_IF,  "&&", "&&"),
    TOK_SHELL(LX_TOK_OR_IF,   "||", "||"),
    TOK_SHELL(LX_TOK_LPAREN,  "(",  "("),
    TOK_SHELL(LX_TOK_RPAREN,  ")",  ")"),
    TOK_SHELL(LX_TOK_LBRACE,  "{",  "{"),
    TOK_SHELL(LX_TOK_RBRACE,  "}",  "}"),
    TOK_SHELL(LX_TOK_SEMI,    ";",  ";"),
    TOK_SHELL(LX_TOK_NL,      "\n", "\\n"),
    /* The str for these has to be larger then 2 so they don't
     * get treated like actual tokens, this is bad, fixing soon. */
    TOK_ENT(LX_TOK_IO_NUM,   "[IONUM]", "io",      false, false, false),
    TOK_ENT(LX_TOK_SPACE,    "[SPACE]", "SPACE",   false, true,  false),
    TOK_ENT(LX_TOK_EOF,      "[EOF]",   "eof",     false, false, false),
    /* Tokens that only appear inside of words */
    TOK_WORD(LX_TOK_CMD_SUB,  "$("),
    TOK_WORD(LX_TOK_PROC_SUB, "<("),
    TOK_WORD(LX_TOK_DOUBLEQ,  "\""),
    TOK_WORD(LX_TOK_SINGLEQ,  "'"),
    TOK_WORD(LX_TOK_BACKSL,   "\\"),
    TOK_WORD(LX_TOK_WORD,     "[WORD]"),
};

bool tok_kind_in(lx_kind kind, lx_kind *vals, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if (kind == vals[i])
            return true;

    return false;
}

char *lx_err_str(lx_status stat) {
    switch (stat) {
    case LX_ERRNOENDQUOTE:    return "lex error finding matching '\"'";
    case LX_ERREMPTYESC:      return "lex error on '\\'";
    case LX_ERRMISSINGDLIM:   return "lex error finding matching ')'";
    case LX_OK:               return "success";
    default:                  return "???";
    }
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

void lx_tok_copy(lx_tok *dest, lx_tok *src, linc_allo *allo) {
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

    tok->parts = (da_part){0};
}

void lx_free(da_tok *toks) {
    if (!toks)
        return;

    for (size_t i = 0; i < toks->size; ++i)
        lx_free_tok(&toks->data[i]);

    linc_array_free(toks);
    *toks = (da_tok){0};
}

char *lx_tok_str(lx_kind kind) {
    return tok_ents[kind].rend_str;
}

int lx_rdr_def_io(lx_kind kind) {
    ASSERT(tok_ents[kind].redir);
    return tok_ents[kind].default_io;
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

        LOG_INFO("    [%.*s], i=%d, n=%d", SPANLEN(tok), tok->start,
                tok->i, tok->n);
    }

    LOG_INFO("}");
}

static const tok_ent *get_tok_ent(lx_lex *l) {
    ASSERT(l);

    if (AT_EOF(l))
        return &tok_ents[LX_TOK_EOF];

    if (ISSPACE(*l->cur_ch))
        return &tok_ents[LX_TOK_SPACE];

    /* Might not be null terminated, can't just check for '\0' */
    bool last_char = (SRC_I(l) == l->src_n - 1);

    if (!last_char) {
        for (int i = LX_TOK_BEGIN + 1; i < LX_TOK_END; ++i) {
            if (tok_ents[i].len != 2)
                continue;
            if (strncmp(tok_ents[i].str, l->cur_ch, 2) == 0)
                return &tok_ents[i];
        }
    }

    for (int i = LX_TOK_BEGIN; i < LX_TOK_END; ++i) {
        if (tok_ents[i].len != 1)
            continue;
        if (strncmp(tok_ents[i].str, l->cur_ch, 1) == 0)
            return &tok_ents[i];
    }

    return &tok_ents[LX_TOK_WORD];
}

static int lex_io_num(lx_tok *tok) {
    int io_num;

    if (tok->spec != LX_SP_SIMPLE)
        return LX_ERROR;

    for (const char *c = tok->parts.data[0].raw; *c != '\0'; ++c)
        if (*c < 48 || *c > 57)
            return LX_ERROR;

    if (get_int(tok->parts.data[0].raw, &io_num, GET_INT_NON_NEG) == -1) {
        LOG_INFO("io-num conversion failed: %s", tok->parts.data[0].raw);
        return LX_ERROR;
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

static bool scan_advance(lx_lex *l, size_t n) {
    ASSERT_(LEQ, n, l->src_n - SRC_I(l));

    if (AT_EOF(l))
        return false;

    l->cur_ch += n;

    return !AT_EOF(l);
}

static void skip_subst(lx_lex *l) {
    int rp = lx_delim_pair(
        &l->cur_ch[1],
        l->src_n - (&l->cur_ch[1] - l->src)
    );

    if (rp == -1) {
        scan_advance(l, (l->src_n - 1) - SRC_I(l));
        l->status = LX_ERRMISSINGDLIM;
    } else {
        scan_advance(l, rp + 2);
    }
}

static bool escape_advance(lx_lex *l) {
    if (!scan_advance(l, 1)) {
        l->status = LX_ERREMPTYESC;
        return false;
    }

    return scan_advance(l, 1);
}

static bool skip_padding(lx_lex *l) {
    ASSERT(l);

    if (AT_EOF(l))
        return false;

    while (ISSPACE(*l->cur_ch)) {
        scan_advance(l, 1);

        if (AT_EOF(l))
            return false;
    }

    return true;
}

void lx_init(lx_lex *l, const char *src, size_t n) {
    ASSERT(l);

    *l = (lx_lex){
        .src = src,
        .cur_ch = src,
        .src_n = n,
    };
}

int lex_singleq(lx_lex *l, lx_part *part) {
    ASSERT(*l->cur_ch == '\'');

    int status = LX_OK;
    l->status = LX_ERRNOENDQUOTE;

    *part = (lx_part){
        .quote = LX_Q_SINGLE,
        .start = &l->cur_ch[1],
        .i = &l->cur_ch[1] - l->src,
    };

    while (true) {
        if (!scan_advance(l, 1)) {
            part->no_term = true;
            break;
        }

        if (*l->cur_ch == '\'') {
            l->status = LX_OK;
            break;
        }
    }

    linc_string raw = LINC_STRING_INIT;
    linc_string_reserve(&raw, 1);
    linc_string_append_n(&raw, part->start, l->cur_ch - part->start);

    part->end = l->cur_ch;
    part->raw = raw.cstr;
    part->n = raw.len;

    if (!part->no_term)
        scan_advance(l, 1);

    return status;
}

int lex_doubleq(lx_lex *l, lx_part *part) {
    ASSERT(*l->cur_ch == '"');

    int status = LX_OK;
    l->status = LX_ERRNOENDQUOTE;

    *part = (lx_part){
        .quote = LX_Q_DOUBLE,
        .start = &l->cur_ch[1],
        .i = &l->cur_ch[1] - l->src,
    };

    scan_advance(l, 1);

    while (true) {
        if (AT_EOF(l)) {
            part->no_term = true;
            break;
        }

        if (*l->cur_ch == '"') {
            l->status = LX_OK;
            break;
        }

        lx_kind kind = get_tok_ent(l)->kind;

        if (TOKIN(kind, LX_TOK_CMD_SUB, LX_TOK_PROC_SUB)) {
            skip_subst(l);
        } else if (*l->cur_ch == '\\') {
            escape_advance(l);
        } else {
            scan_advance(l, 1);
        }
    }

    linc_string raw = LINC_STRING_INIT;
    linc_string_reserve(&raw, 1);
    linc_string_append_n(&raw, part->start, l->cur_ch - part->start);

    part->end = l->cur_ch;
    part->raw = raw.cstr;
    part->n = raw.len;

    if (!part->no_term)
        scan_advance(l, 1);

    return status;
}

int lex_noquote(lx_lex *l, lx_part *part) {
    ASSERT(l && part && !AT_EOF(l));

    int status = LX_OK;

    *part = (lx_part){
        .quote = LX_Q_NONE,
        .start = l->cur_ch,
        .i = SRC_I(l),
    };

    while (true) {
        if (AT_EOF(l))
            goto done;

        const tok_ent *ent = get_tok_ent(l);

        if (ent->delim || TOKIN(ent->kind, LX_TOK_DOUBLEQ, LX_TOK_SINGLEQ))
            break;

        if (TOKIN(ent->kind, LX_TOK_CMD_SUB, LX_TOK_PROC_SUB)) {
            skip_subst(l);
        } else if (ent->kind == LX_TOK_BACKSL) {
            escape_advance(l);
        } else {
            scan_advance(l, 1);
        }
    }

done:
    linc_string raw = LINC_STRING_INIT;
    linc_string_reserve(&raw, 1);
    linc_string_append_n(&raw, part->start, l->cur_ch - part->start);

    part->end = l->cur_ch;
    part->raw = raw.cstr;
    part->n = raw.len;

    return status;
}

int lex_word(lx_lex *l, lx_tok *word) {
    ASSERT(l && word && !AT_EOF(l));

    int status = LX_OK;

    *word = (lx_tok){
        .kind = LX_TOK_WORD,
        .start = l->cur_ch,
        .i = SRC_I(l),
    };

    const tok_ent *ent;

    while (!AT_EOF(l)) {
        ent = get_tok_ent(l);

        if (ent->delim)
            break;

        if (ent->kind == LX_TOK_DOUBLEQ) {
            status = lex_doubleq(l, linc_array_push(&word->parts));
        } else if (ent->kind == LX_TOK_SINGLEQ) {
            status = lex_singleq(l, linc_array_push(&word->parts));
        } else {
            status = lex_noquote(l, linc_array_push(&word->parts));
        }
    }

    word->end = l->cur_ch;
    word->n = l->cur_ch - word->start;

    classify_word(word);

    if (!ent->redir)
        return status;

    /* delim is a redirect, so of the form N[redir], eg. 2> */

    int io_num = lex_io_num(word);

    if (io_num != LX_ERROR) {
        lx_free_tok(word);
        word->kind = LX_TOK_IO_NUM;
        word->io_num = io_num;
    }

    return status;
}

int lex_delim(lx_lex *l, lx_tok *delim, lx_kind kind) {
    ASSERT(l && delim && tok_ents[kind].delim);

    *delim = (lx_tok){
        .kind = kind,
        .start = l->cur_ch,
        .end = l->cur_ch + tok_ents[kind].len,
        .i = SRC_I(l),
        .n = tok_ents[kind].len,
    };

    return scan_advance(l, tok_ents[kind].len);
}

bool skip_comment(lx_lex *l) {
    ASSERT(l && *l->cur_ch == '#');

    while (scan_advance(l, 1) && *l->cur_ch != '\n')
        continue;

    return (!AT_EOF(l));
}

int lx_next(lx_lex *l, lx_tok *tok) {
    ASSERT(l && tok);

    l->status = LX_OK;
    *tok = (lx_tok){ .kind = LX_TOK_EOF };

    if (AT_EOF(l))
        return l->status;

    if (!skip_padding(l))
        return l->status;

    if (*l->cur_ch == '#')
        if (!skip_comment(l))
            return l->status;

    const tok_ent *ent = get_tok_ent(l);

    // TODO: Store status locally, doesn't need to be state
    if (ent->delim) {
        lex_delim(l, tok, ent->kind);
    } else {
        lex_word(l, tok);
    }

    return l->status;
}

int lx_peek(lx_lex *l, size_t n, lx_kind *kind) {
    ASSERT(l && kind && n <= 2 && n != 0);

    lx_tok tok;
    lx_lex l2 = *l;
    int status;

    for (size_t i = 0; i < n; ++i) {
        status = lx_next(&l2, &tok);
        if (status != LX_OK)
            break;
        lx_free_tok(&tok);
    }

    *kind = tok.kind;

    lx_free_tok(&tok);
    return status;
}

int lx_delim_pair(const char *src, size_t n) {
    ASSERT(src);
    ASSERT (n != 0 && src[0] == '(');

    lx_lex l;
    lx_init(&l, src, n);

    lx_tok tok;
    int depth = 0;
    int status;

    while ((status = lx_next(&l, &tok)) == LX_OK) {
        if (tok.kind == LX_TOK_EOF)
            goto fail;

        if (depth == 0 && tok.kind != LX_TOK_LPAREN)
            goto fail;

        if (tok.kind == LX_TOK_LPAREN)
            ++depth;
        if (tok.kind == LX_TOK_RPAREN)
            --depth;
        if (depth == 0)
            break;

        lx_free_tok(&tok);
    }

    if (status != LX_OK)
        goto fail;

    int out = tok.i;

    lx_free_tok(&tok);
    return out;

fail:
    lx_free_tok(&tok);
    return -1;
}
