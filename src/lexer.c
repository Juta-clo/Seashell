#include <assert.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

#include "linc/xsys.h"
#include "lexer.h"
#include "utils.h"

#define TR_MAX_DEPTH 3
#define TR_NEW_NODE xcalloc(1, sizeof(trie))

#define SRC_I(_l) \
    (size_t)((_l)->cur_ch - (_l)->src)

#define SRC_LEFT(_l) \
    (size_t)(_l->src_n - SRC_I(_l))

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

size_t lx_get_i(lx_lex *l) {
    return SRC_I(l);
}

const char *lx_tok_kind_str(lx_kind kind) {
    switch (kind) {
#define X(_kind, ...) case _kind: return #_kind;
        TOK_DATA
#undef X
        default: return "UNKNOWN";
    }
}

lx_special lx_get_spec(const char *s, size_t n) {
#define X(_kind, _str) \
    if (_kind != LX_SP_NONE && n == strlen(_str) \
            && strncmp(s, _str, n) == 0) \
        return _kind;
    SP_DATA
#undef X

    return LX_SP_NONE;
}

int lx_get_default_redir_fd(lx_kind kind) {
    assert(lx_is_redir(kind) && toks[kind].default_redir_fd != -1);
    return toks[kind].default_redir_fd;
}

bool lx_is_redir(lx_kind kind) {
    return kind >= LX_TOK_RDR_FIRST && kind <= LX_TOK_RDR_LAST;
}

bool lx_mode_in(lx_mode mode, int vals[]) {
    for (size_t i = 0; vals[i] != -1; ++i)
        if ((int)mode == vals[i])
            return true;

    return false;
}

bool lx_tok_kind_in(lx_kind kind, int vals[]) {
    for (size_t i = 0; vals[i] != -1; ++i)
        if ((int)kind == vals[i])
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

static bool scan_advance(lx_lex *l, size_t n) {
    assert(n <= SRC_LEFT(l));

    if (AT_EOF(l))
        return false;

    l->cur_ch += n;

    return !AT_EOF(l);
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

static bool skip_comment(lx_lex *l) {
    assert(l);

    if (AT_EOF(l))
        return false;

    if (*l->cur_ch != '#')
        return (!AT_EOF(l));

    while (scan_advance(l, 1) && *l->cur_ch != '\n')
        continue;

    return (!AT_EOF(l));
}

lx_tok lx_peek_tok(const lx_lex *l, size_t n) {
    assert(l && n <= 2);

    ++n;

    lx_tok tok = {0};
    lx_lex l2 = *l;

    for (size_t i = 0; i < n; ++i)
        tok = lx_next(&l2);

    return tok;
}

int lx_peek_char(lx_lex *l, size_t n) {
    if (SRC_LEFT(l) <= 1)
        return -1;

    return (unsigned char)l->cur_ch[n];
}

void lx_set_mode(lx_lex *l, lx_mode mode) {
    l->mode = mode;
}

lx_tok lx_next(lx_lex *l) {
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

        if (tok.kind == LX_TOK_VAR)
            if (*l->cur_ch == '/' || *l->cur_ch == ' ' ||
                *l->cur_ch == '.' || *l->cur_ch == '*')
                break;

        scan_advance(l, 1);
    }

    TOK_END(l, &tok, tok.kind);
    return tok;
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
