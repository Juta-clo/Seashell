#include <assert.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

#include "linc/array.h"
#include "linc/xsys.h"
#include "lexer.h"
#include "utils.h"

#define TR_MAX_DEPTH 3
#define TR_NEW_NODE xcalloc(1, sizeof(trie))

#define SRC_I(_l) \
    (size_t)((_l)->cur_ch - (_l)->src)

#define SRC_LEFT(_l) \
    (size_t)(l->src_n - SRC_I(l))

#define AT_EOF(_l) \
    (SRC_I(_l) == (_l)->src_n)

#define TOK_START(_l, _tok) \
    do { \
        *(_tok) = (lx_tok){ \
            .kind = LX_TOK_EOF, \
            .start = (_l)->cur_ch, \
            .end = (_l)->cur_ch, \
            .i = SRC_I(_l), \
        }; \
    } while (false)

#define TOK_END(_l, _tok, _kind) \
    do { \
        (_tok)->kind = (_kind); \
        (_tok)->end = (_l)->cur_ch; \
        (_tok)->n = (_l)->cur_ch - (_tok)->start; \
    } while (false)

typedef struct {
    lx_kind kind;
    bool delim;
    const char *str;
    size_t len;
    int default_redir_fd;
    uint64_t modes;
} tok_ent;

#define X(...) { __VA_ARGS__, },
tok_ent toks[LX_TOK_COUNT] = { TOK_DATA };
#undef X

bool lx_is_syn(lx_kind kind) {
    return (kind >= LX_TOK_SYN_FIRST && kind <= LX_TOK_SYN_LAST);
}

lx_special lx_get_spec(const char *s, size_t n) {
#define X(_kind, _str) \
    if (_kind != LX_SP_NONE && _kind != LX_SP_SIMPLE && \
            strncmp(s, _str, n) == 0) \
        return _kind;
    SP_DATA
#undef X

    return LX_SP_NONE;
}

bool lx_is_redir(lx_kind kind) {
    return kind >= LX_TOK_RDR_FIRST && kind <= LX_TOK_RDR_LAST;
}

int lx_default_redir_fd(lx_kind kind) {
    assert(lx_is_redir(kind) && toks[kind].default_redir_fd != -1);
    return toks[kind].default_redir_fd;
}

bool tok_kind_in(lx_kind kind, lx_kind *vals, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if (kind == vals[i])
            return true;

    return false;
}

uint64_t lx_tok_modes(lx_kind kind) {
    return toks[kind].modes;
}

const char *lx_tok_str(lx_kind kind) {
    return toks[kind].str;
}

bool lx_is_word(lx_kind kind) {
    if (kind == LX_TOK_TEXT)
        return true;

    if (kind >= LX_TOK_WORD_FIRST && kind <= LX_TOK_WORD_LAST)
        return true;

    return false;
}

typedef enum {
    TR_MATCH,
    TR_NONE,
} tr_status;

typedef struct trie trie;

struct trie {
    trie *children[256];
    bool term;
    lx_kind kind;
};

static trie *tries[LX_M_COUNT] = {0};

static void tr_add(trie *root, const char *s, int n, lx_kind kind) {
    assert(root && s);
    assert(n <= TR_MAX_DEPTH);
    assert(n != 0);

    trie *child = root;

    for (int i = 0; i < n; ++i) {
        const uint8_t ch = s[i];
        trie *next_child = child->children[ch];

        if (!next_child)
            next_child = (child->children[ch] = TR_NEW_NODE);

        if (i == n - 1) {
            next_child->term = true;
            next_child->kind = kind;
        }

        child = next_child;
    }
}

static tr_status tr_lookup(trie *root, const char *s, int n, lx_kind *kind) {
    assert(root && s && kind);
    assert(n <= TR_MAX_DEPTH);
    assert(n != 0);

    const trie *child = root;
    bool saved = false;

    for (int i = 0; i < n; ++i) {
        const uint8_t ch = s[i];
        child = child->children[ch];

        if (!child)
            break;

        if (child->term) {
            saved = true;
            *kind = child->kind;
        }
    }

    if (saved)
        return TR_MATCH;

    return TR_NONE;
}

static const tok_ent *get_tok_ent(lx_lex *l) {
    assert(l);

    if (AT_EOF(l))
        return &toks[LX_TOK_EOF];

    if (ISSPACE(*l->cur_ch))
        if (toks[LX_TOK_SPACE].modes & BITFL(l->mode))
            return &toks[LX_TOK_SPACE];

    lx_kind kind;
    int n = MIN((int)SRC_LEFT(l), TR_MAX_DEPTH);

    tr_status status = tr_lookup(tries[l->mode], l->cur_ch, n, &kind);
    if (status == TR_MATCH)
        return &toks[kind];

    return &toks[LX_TOK_TEXT];
}

static void classify_word(lx_tok *word) {
    assert(word && word->kind == LX_TOK_TEXT);

    lx_part *part = &word->parts.data[0];

    if (word->parts.size > 1 || part->quote != LX_M_NOQ) {
        word->spec = LX_SP_NONE;
        return;
    }

#define X(_kind, _str) \
    if (_kind != LX_SP_NONE && _kind != LX_SP_SIMPLE) { \
        if (STREQN(_str, part->start, SPANLEN(part))) { \
            word->spec = _kind; \
            return; \
        } \
    }
    SP_DATA
#undef X

    word->spec = LX_SP_SIMPLE;
}

static int lex_io_num(lx_tok *tok) {
    if (tok->spec != LX_SP_SIMPLE)
        return -1;

    int io_num;
    lx_part *part = &tok->parts.data[0];

    for (size_t i = 0; i < SPANLEN(part); ++i) {
        const char *c = &part->start[i];
        if (*c < 48 || *c > 57)
            return -1;
    }

    char *raw = xstrndup(part->start, SPANLEN(part));
    int rv = get_int(raw, &io_num, GET_INT_NON_NEG);
    free(raw);

    if (rv == -1)
        return -1;

    return io_num;
}

static bool scan_advance(lx_lex *l, size_t n) {
    assert(n <= SRC_LEFT(l));

    if (AT_EOF(l))
        return false;

    l->cur_ch += n;

    return !AT_EOF(l);
}

static int lex_subst(lx_lex *l) {
    int rp = lx_delim_pair( &l->cur_ch[1], SRC_LEFT(l) - 1);

    if (rp == -1) {
        scan_advance(l, SRC_LEFT(l));
        return LX_ERRMISSINGDLIM;
    }

    scan_advance(l, rp + 2);
    return LX_OK;
}

static int lex_escape(lx_lex *l) {
    assert(l && *l->cur_ch == '\\');

    if (!scan_advance(l, 1))
        return LX_ERREMPTYESC;

    scan_advance(l, 1);

    return LX_OK;
}

static bool skip_whitespace(lx_lex *l) {
    assert(l);

    if (AT_EOF(l))
        return false;

    while (ISSPACE(*l->cur_ch)) {
        scan_advance(l, 1);

        if (AT_EOF(l))
            return false;
    }

    return true;
}

static int lex_singleq(lx_lex *l, lx_part *part) {
    assert(*l->cur_ch == '\'');

    int status = LX_OK;

    *part = (lx_part){
        .quote = LX_M_SGLQ,
        .start = &l->cur_ch[1],
        .i = &l->cur_ch[1] - l->src,
    };

    while (true) {
        if (!scan_advance(l, 1)) {
            status = LX_ERRNOENDQUOTE;
            part->no_end_quote = true;
            break;
        }

        if (get_tok_ent(l)->kind == LX_TOK_SGLQ)
            break;
    }

    part->end = l->cur_ch;
    part->n = SPANLEN(part);

    if (!part->no_end_quote)
        scan_advance(l, 1);

    return status;
}

static int lex_doubleq(lx_lex *l, lx_part *part) {
    assert(*l->cur_ch == '"');

    int status = LX_OK;

    *part = (lx_part){
        .quote = LX_M_DBLQ,
        .start = &l->cur_ch[1],
        .i = &l->cur_ch[1] - l->src,
    };

    scan_advance(l, 1);

    while (true) {
        if (AT_EOF(l)) {
            status = LX_ERRNOENDQUOTE;
            part->no_end_quote = true;
            break;
        }

        const tok_ent *ent = get_tok_ent(l);

        if (ent->kind == LX_TOK_DBLQ)
            break;

        if (TOKIN(ent->kind, LX_TOK_CMDSUB, LX_TOK_PROCSUB)) {
            status = lex_subst(l);
        } else if (ent->kind == LX_TOK_BACKSL) {
            if ((status = lex_escape(l)) == LX_ERREMPTYESC)
                part->no_end_quote = true;
        } else if (ent->kind == LX_TOK_VAR) {
            scan_advance(l, ent->len);
        } else {
            scan_advance(l, 1);
        }

        if (status != LX_OK)
            break;
    }

    part->end = l->cur_ch;
    part->n = SPANLEN(part);

    if (!part->no_end_quote && !AT_EOF(l))
        scan_advance(l, 1);

    return status;
}

static int lex_noquote(lx_lex *l, lx_part *part) {
    assert(l && part && !AT_EOF(l));

    int status = LX_OK;

    *part = (lx_part){
        .quote = LX_M_NOQ,
        .start = l->cur_ch,
        .i = SRC_I(l),
    };

    while (true) {
        if (AT_EOF(l))
            break;

        const tok_ent *ent = get_tok_ent(l);

        if (ent->delim || TOKIN(ent->kind, LX_TOK_DBLQ, LX_TOK_SGLQ))
            break;

        if (TOKIN(ent->kind, LX_TOK_CMDSUB, LX_TOK_PROCSUB)) {
            status = lex_subst(l);
        } else if (ent->kind == LX_TOK_BACKSL) {
            if ((status = lex_escape(l)) == LX_ERREMPTYESC)
                part->empty_escape = true;
        } else if (ent->kind == LX_TOK_VAR) {
            scan_advance(l, ent->len);
        } else {
            scan_advance(l, 1);
        }

        if (status != LX_OK)
            break;
    }

    part->end = l->cur_ch;
    part->n = SPANLEN(part);

    return status;
}

static int lex_word(lx_lex *l, lx_tok *word) {
    assert(l && word && !AT_EOF(l));

    int status = LX_OK;

    word->kind = LX_TOK_TEXT;
    word->start = l->cur_ch;
    word->i = SRC_I(l);

    const tok_ent *ent;

    while (!AT_EOF(l)) {
        ent = get_tok_ent(l);

        if (ent->delim)
            break;

        if (ent->kind == LX_TOK_DBLQ) {
            status = lex_doubleq(l, linc_array_push(&word->parts));
        } else if (ent->kind == LX_TOK_SGLQ) {
            status = lex_singleq(l, linc_array_push(&word->parts));
        } else {
            status = lex_noquote(l, linc_array_push(&word->parts));
        }

        if (status != LX_OK)
            break;
    }

    word->end = l->cur_ch;
    word->n = l->cur_ch - word->start;

    classify_word(word);

    if (!lx_is_redir(ent->kind) || status != LX_OK)
        return status;

    /* delim is a redirect, so of the form N[redir], eg. 2> */

    int io_num = lex_io_num(word);

    if (io_num != -1) {
        lx_tok_free(word);
        word->kind = LX_TOK_IO_NUM;
        word->io_num = io_num;
    }

    return status;
}

static int lex_delim(lx_lex *l, lx_tok *tok, lx_kind kind) {
    assert(l && tok && toks[kind].delim);

    *tok = (lx_tok){
        .kind = kind,
        .start = l->cur_ch,
        .end = l->cur_ch + toks[kind].len,
        .i = SRC_I(l),
        .n = toks[kind].len,
    };

    scan_advance(l, toks[kind].len);
    return LX_OK;
}

static bool skip_comment(lx_lex *l) {
    assert(l);

    if (*l->cur_ch != '#')
        return (!AT_EOF(l));

    while (scan_advance(l, 1) && *l->cur_ch != '\n')
        continue;

    return (!AT_EOF(l));
}

int lx_delim_pair(const char *src, size_t n) {
    assert(src);
    assert (n != 0 && src[0] == '(');

    lx_lex l = lx_create(src, n);
    lx_tok tok = {0};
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

        lx_tok_free(&tok);
    }

    if (status != LX_OK)
        goto fail;

    int out = tok.i;

    lx_tok_free(&tok);
    return out;

fail:
    lx_tok_free(&tok);
    return -1;
}

int lx_peek_tok(lx_lex *l, size_t n, lx_kind *kind) {
    assert(l && kind && n <= 2 && n != 0);

    lx_tok tok = {0};
    lx_lex l2 = *l;
    int status;

    for (size_t i = 0; i < n; ++i) {
        status = lx_next(&l2, &tok);
        if (status != LX_OK)
            break;
        lx_tok_free(&tok);
    }

    *kind = tok.kind;

    lx_tok_free(&tok);
    return status;
}

int lx_peek_char(lx_lex *l) {
    if (SRC_LEFT(l) <= 1)
        return -1;

    return (unsigned char)l->cur_ch[1];
}

void lx_set_mode(lx_lex *l, lx_mode quote) {
    l->mode = quote;
}

lx_tok lx_lex_next(lx_lex *l) {
    assert(l);

    if (l->mode == LX_M_NOQ)
        skip_comment(l);

    lx_tok tok = {0};
    TOK_START(l, &tok);

    const tok_ent *ent = get_tok_ent(l);

    if (ent->kind == LX_TOK_VAR || ent->kind == LX_TOK_TEXT) {
        tok.kind = ent->kind;
    } else if (ent->kind == LX_TOK_SPACE) {
        skip_whitespace(l);
        TOK_END(l, &tok, LX_TOK_SPACE);
        return tok;
    } else {
        if (ent->kind != LX_TOK_EOF)
            scan_advance(l, ent->len);
        if (!AT_EOF(l) && ent->kind == LX_TOK_BACKSL)
            scan_advance(l, ent->len);

        TOK_END(l, &tok, ent->kind);
        return tok;
    }

    scan_advance(l, 1);

    while (true) {
        ent = get_tok_ent(l);

        if (ent->kind != LX_TOK_TEXT)
            break;

        scan_advance(l, 1);
    }

    TOK_END(l, &tok, tok.kind);
    return tok;
}

int lx_next(lx_lex *l, lx_tok *tok) {
    assert(l && tok);

    linc_allo allo = tok->parts.allo;

    skip_whitespace(l);
    skip_comment(l);

    int status = LX_OK;
    TOK_START(l, tok);
    tok->parts.allo = allo;

    if (AT_EOF(l))
        return status;

    const tok_ent *ent = get_tok_ent(l);

    if (ent->delim) {
        status = lex_delim(l, tok, ent->kind);
    } else {
        status = lex_word(l, tok);
    }

    return status;
}

void lx_tok_free(lx_tok *tok) {
    if (tok->kind == LX_TOK_TEXT)
        linc_array_free(&tok->parts);

    tok->parts = (da_part){0};
}

void lx_tok_copy(lx_tok *dest, lx_tok *src, linc_allo *allo) {
    *dest = *src;

    if (src->kind == LX_TOK_TEXT) {
        dest->parts = (da_part){0};

        if (allo)
            dest->parts.allo = *allo;

        for (size_t i = 0; i < src->parts.size; ++i) {
            lx_part *src_part = &src->parts.data[i];
            lx_part *dest_part = linc_array_push(&dest->parts);

            *dest_part = *src_part;
        }
    }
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

lx_lex lx_create(const char *src, size_t n) {
    assert(src);

    return (lx_lex){
        .src = src,
        .cur_ch = src,
        .src_n = n,
        .mode = LX_M_NOQ,
    };
}

void lx_init(void) {
    for (int mode = LX_M_FIRST; mode <= LX_M_LAST; ++mode)
        tries[mode] = TR_NEW_NODE;

    for (int i = LX_TOK_FIRST; i < LX_TOK_LAST; ++i) {
        if (i >= LX_TOK_SYN_FIRST && i <= LX_TOK_SYN_LAST)
            continue;

        for (int mode = LX_M_FIRST; mode <= LX_M_LAST; ++mode) {
            if (toks[i].modes & BITFL(mode))
                tr_add(tries[mode], toks[i].str, toks[i].len, toks[i].kind);
        }
    }
}
