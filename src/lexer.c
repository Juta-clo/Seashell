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

char *lx_errstr(lx_status stat) {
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

static tok_ent *get_tok_ent(lx_lex *l) {
    ASSERT(l);

    if (AT_EOF(l))
        return &tok_ents[LX_TOK_EOF];

    if (isspace((unsigned char)*l->cur_ch) && *l->cur_ch != '\n')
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

static void ensure_tok(da_tok *toks, lx_kind kind, lx_lex *l) {
    if (kind == LX_TOK_WORD)
        l->word_active = true;

    if (!toks)
        return;

    if (!l->cur_tok) {
        *linc_array_push(toks) = (lx_tok){
            .kind = kind,
            .i = l->cur_ch - l->src,
            .start = l->cur_ch,
        };

        l->cur_tok = ARRLAST(toks);
    }
}

static void ensure_part(lx_lex *l) {
    if (!l->cur_tok)
        return;

    if (!l->part_start) {
        *linc_array_push(&l->cur_tok->parts) = (lx_part){
            .quote = l->quote,
            .i = l->cur_ch - l->src,
            .start = l->cur_ch,
        };

        l->part_start = l->cur_ch;
    }
}

static int lex_io_num(const lx_lex *l) {
    const lx_tok *tok = l->cur_tok;
    int io_num;

    if (l->cur_tok->spec != LX_SP_SIMPLE)
        return LX_FAIL;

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

static void try_end_part(lx_lex *l) {
    ASSERT(l);

    if (!l->cur_tok || !l->part_start)
        return;

    lx_part *part = ARRLAST(&l->cur_tok->parts);

    size_t len = 0;
    for (const char *c = l->part_start; c != l->cur_ch; ++c)
        ++len;

    part->raw = xmalloc(len + 1);

    memcpy(part->raw, l->part_start, len);
    part->raw[len] = '\0';

    part->end = l->cur_ch;
    part->n = strlen(part->raw);

    l->part_start = nullptr;
}

static void try_end_tok(lx_lex *l, lx_kind delim) {
    l->word_active = false;

    if (!l->cur_tok)
        return;

    if (l->cur_tok->kind != LX_TOK_WORD) {
        l->cur_tok->i = l->cur_ch - l->src;
        l->cur_tok->n = tok_ents[l->cur_tok->kind].len;
        l->cur_tok->start = l->cur_ch;
        l->cur_tok->end = l->cur_ch + tok_ents[l->cur_tok->kind].len;
        l->cur_tok = nullptr;

        return;
    }

    /* words continue... */

    try_end_part(l);
    classify_word(l->cur_tok);

    l->cur_tok->n = (l->cur_ch - l->src) - l->cur_tok->i;
    l->cur_tok->end = l->cur_ch;

    if (!tok_ents[delim].redir) {
        l->cur_tok = nullptr;
        return;
    }

    /* delim is redir, so of the form N[redir], eg. 2> */

    int io_num = lex_io_num(l);

    if (io_num != LX_FAIL) {
        lx_free_tok(l->cur_tok);
        l->cur_tok->kind = LX_TOK_IO_NUM;
        l->cur_tok->io_num = io_num;
    }

    l->cur_tok = nullptr;
}

static bool scan_advance(lx_lex *l, size_t n) {
    ASSERT_(LEQ, n, l->src_n - SRC_I(l));

    if (AT_EOF(l))
        return false;

    l->cur_ch += n;

    return !AT_EOF(l);
}

static void skip_subst(lx_lex *l) {
    int rp = lx_get_rparen(
        &l->cur_ch[1],
        l->src_n - (&l->cur_ch[1] - l->src)
    );

    if (rp == -1) {
        scan_advance(l, (l->src_n - 1) - SRC_I(l));
        l->status = LX_ERRMISSINGDLIM;
    } else {
        scan_advance(l, rp + 1);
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

    while (isspace((unsigned char)*l->cur_ch) && *l->cur_ch != '\n') {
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

static int tokenize(lx_lex *l, da_tok *toks, int *closing_i) {
    ASSERT(l);

    if (toks)
        *toks = (da_tok){0};

    if (AT_EOF(l))
        return LX_OK;

    do {
restart:
        const tok_ent *cur_ent = get_tok_ent(l);

        /* Handle comment */
        if (*l->cur_ch == '#' && !l->word_active) {
            do  {
                if (!scan_advance(l, 1))
                    goto done;
            } while (*l->cur_ch != '\n');

            goto restart;
        }

        /* Handle delim */
        if (tok_ents[cur_ent->kind].delim) {
            try_end_tok(l, cur_ent->kind);

            if (cur_ent->kind == LX_TOK_SPACE) {
                if (!skip_padding(l))
                    goto done;
                goto restart;
            }

            if (closing_i) {
                if (cur_ent->kind == LX_TOK_LPAREN) {
                    ++l->paren_count;
                } else if (cur_ent->kind == LX_TOK_RPAREN) {
                    if (--l->paren_count == 0) {
                        *closing_i = SRC_I(l);
                        return l->status;
                    }
                }
            }

            ensure_tok(toks, cur_ent->kind, l);
            try_end_tok(l, cur_ent->kind);

            scan_advance(l, tok_ents[cur_ent->kind].len - 1);
            continue;
        }

        /* Handle word */
        if (cur_ent->kind == LX_TOK_DOUBLEQ) {
            l->quote = LX_Q_DOUBLE;

            try_end_part(l);
            ensure_tok(toks, LX_TOK_WORD, l);

            scan_advance(l, 1);
            ensure_part(l);

            if (AT_EOF(l))
                goto done;

            while (*l->cur_ch != '"') {
                lx_kind kind = get_tok_ent(l)->kind;

                if (TOKIN(kind, LX_TOK_CMD_SUB, LX_TOK_PROC_SUB)) {
                    skip_subst(l);
                } else if (*l->cur_ch == '\\') {
                    if (!escape_advance(l))
                        goto done;
                } else {
                    scan_advance(l, 1);
                }

                if (AT_EOF(l))
                    goto done;
            }

            try_end_part(l);
            l->quote = LX_Q_NONE;
        } else if (cur_ent->kind == LX_TOK_SINGLEQ) {
            l->quote = LX_Q_SINGLE;

            try_end_part(l);
            ensure_tok(toks, LX_TOK_WORD, l);

            scan_advance(l, 1);
            ensure_part(l);

            if (AT_EOF(l))
                goto done;

            while (*l->cur_ch != '\'')
                if (!scan_advance(l, 1))
                    goto done;

            try_end_part(l);
            l->quote = LX_Q_NONE;
        } else if (cur_ent->kind == LX_TOK_BACKSL) {
            ensure_tok(toks, LX_TOK_WORD, l);
            ensure_part(l);

            if (!escape_advance(l))
                goto done;

            goto restart;
        } else if (TOKIN(cur_ent->kind, LX_TOK_CMD_SUB, LX_TOK_PROC_SUB)) {
            ensure_tok(toks, LX_TOK_WORD, l);
            ensure_part(l);
            skip_subst(l);
        } else if (cur_ent->kind == LX_TOK_WORD) {
            ensure_tok(toks, LX_TOK_WORD, l);
            ensure_part(l);
        }
    } while (scan_advance(l, 1));

done:
    if (l->quote == LX_Q_DOUBLE || l->quote == LX_Q_SINGLE) {
        if (l->cur_tok)
            l->cur_tok->parts.data[l->cur_tok->parts.size - 1].no_term = true;
        l->status = LX_ERRNOENDQUOTE;
    }

    try_end_tok(l, LX_TOK_EOF);

    if (false)
        log_toks(toks);

    return l->status;
}

int lx_get_rparen(const char *src, size_t n) {
    lx_lex l2;
    lx_init(&l2, src, n);

    ASSERT(src);

    if (n == 0 || src[0] != '(')
        return -1;

    int closing_i = -1;
    tokenize(&l2, nullptr, &closing_i);
    return closing_i;
}

int lx_next(lx_lex *l, da_tok *toks) {
    return tokenize(l, toks, nullptr);
}

// static void add_part(lx_lex *l) {
//     if (l->cur_tok->parts.size > 0)
//         ARRLAST(&l->cur_tok->parts)->end = l->cur_ch;
//
//     *linc_array_push(&l->cur_tok->parts) = (lx_part){
//         .quote = l->quote,
//         .start = l->cur_ch,
//         .i = l->cur_ch - l->src,
//     };
//
//     if (l->quote != LX_Q_NONE)
//         ARRLAST(&l->cur_tok->parts)->start += 1;
// }
//
// static bool skip_padding(lx_lex *l) {
//     ASSERT(l);
//
//     if (l->src_n == SRC_I(l))
//         return false;
//
//     while (isspace((unsigned char)*l->cur_ch) && *l->cur_ch != '\n') {
//         scan_advance(l, 1);
//
//         if (SRC_I(l) == l->src_n)
//             return false;
//     }
//
//     return true;
// }
//
// void lx_next_next(lx_lex *l, lx_tok *tok) {
//     ASSERT(l);
//
//     *tok = (lx_tok){0};
//     l->cur_tok = tok;
//
//     if (!skip_padding(l)) {
//         l->cur_tok->kind = LX_TOK_EOF;
//         return;
//     }
//
//     tok_ent *ent = lookup_tok_ent(l);
//
//     if (ent->delim) {
//         *tok = (lx_tok){
//             .kind = ent->kind,
//             .start = l->cur_ch,
//             .end = l->cur_ch + ent->len,
//
//             .i = SRC_I(l),
//             .n = ent->len,
//         };
//
//         l->cur_ch += ent->len;
//         return;
//     }
//
//     if (ent->kind == LX_TOK_COMMENT) {
//         tok->start = l->cur_ch;
//         skip_padding(l);
//         tok->end = l->cur_ch;
//         tok->kind = LX_TOK_COMMENT;
//
//         return;
//     }
//
//     /* words continue... */
//     *l->cur_tok = (lx_tok){
//         .kind = LX_TOK_WORD,
//         .start = l->cur_ch,
//         .i = SRC_I(l),
//     };
//
//     add_part(l);
//
//     for (; SRC_I(l) < l->src_n; scan_advance(l, 1)) {
//         ent = lookup_tok_ent(l);
//
//         switch (l->quote) {
//         case LX_Q_NONE:
//             if (l->esc_pending) {
//                 l->esc_pending = false;
//                 continue;
//             }
//
//             if (ent->delim)
//                 goto done;
//
//             if (*l->cur_ch == '"') {
//                 l->quote = LX_Q_DOUBLE;
//                 add_part(l);
//             } else if (*l->cur_ch == '\'') {
//                 l->quote = LX_Q_SINGLE;
//                 add_part(l);
//             } else if (isspace(*l->cur_ch) && *l->cur_ch != '\n') {
//                 try_end_tok(l, LX_TOK_SPACE);
//             } else if(*l->cur_ch == '\\') {
//                 l->esc_pending = true;
//                 add_part(l);
//             } else if (TOKIN(ent->kind, LX_TOK_CMD_SUB, LX_TOK_PROC_SUB)) {
//                 add_part(l);
//                 skip_subst(l);
//             }
//         case LX_Q_DOUBLE:
//             handle_double_quote(l, ent->kind);
//         case LX_Q_SINGLE:
//             handle_single_quote(l);
//         }
//     }
//
// done:
//     ARRLAST(&l->cur_tok->parts)->end = l->cur_ch;
//     classify_word(l->cur_tok);
//
//     l->cur_tok->n = (l->cur_ch - l->src) - l->cur_tok->i;
//     l->cur_tok->end = l->cur_ch;
//
//     if (!tok_ents[ent->delim].redir)
//         return;
//
//     /* delim is a redir, so of the form N[redir], eg. 2> */
//
//     int io_num = lex_io_num(l);
//
//     if (io_num != LX_FAIL) {
//         lx_free_tok(l->cur_tok);
//         l->cur_tok->kind = LX_TOK_IO_NUM;
//         l->cur_tok->io_num = io_num;
//     }
// }
//
// int get_closing_delim(const char *src, size_t n, lx_kind a, lx_kind b) {
//     ASSERT(src);
//     ASSERT(tok_ents[a].delim && tok_ents[b].delim && a != b);
//
//     if (!tok_ents[a].delim || !tok_ents[b].delim)
//         return -1;
//
//     if (a == b)
//         return -1;
//
//     lx_lex l;
//     lx_init(&l, src, n);
//
//     int delim_count = 0;
//     lx_tok tok;
//     bool first = true;
//
//     do {
//         lx_next_next(&l, &tok);
//
//         if (first && tok.kind != a)
//             return -1;
//
//         if (tok.kind == LX_TOK_EOF)
//             return -1;
//
//         if (a == tok.kind)
//             ++delim_count;
//         if (b == tok.kind)
//             --delim_count;
//
//         first = false;
//     } while (delim_count != 0);
//
//     return tok.i;
// }
//
// static void skip_substitution(lx_lex *l) {
//     int rp = get_closing_delim();
//
//     if (rp == -1) {
//         scan_advance(l, (l->src_n - 1) - SRC_I(l));
//         l->status = LX_ERRMISSINGDLIM;
//     } else {
//         scan_advance(l, rp + 1);
//     }
// }
//
//
// #define TOK(_kind, _n, _l) \
//     (lx_tok){ \
//         .kind = _kind, \
//         .start = (_l)->cur_ch, \
//         .end = (_l)->cur_ch + _n \
//     }
//
// #define WORD(_l) \
//     (lx_tok){ \
//         .kind = LX_TOK_WORD, \
//         .start = (_l)->cur_ch, \
//     }
//
// static void start_part(lx_tok *tok, lx_lex *l) {
//     l->tok_started = true;
//
//     if (tok->parts.size > 0)
//         ARRLAST(&tok->parts)->end = l->cur_ch;
//
//     *linc_array_push(&tok->parts) = (lx_part){
//         .start = l->cur_ch,
//         .quote = l->quote
//     };
// }
//
