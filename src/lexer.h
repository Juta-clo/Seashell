#ifndef LEXER_H
#define LEXER_H

#include <stdint.h>

#include "linc/array.h"

#define SPANLEN(_span) \
    (size_t)((_span)->end - (_span)->start)

#define LXSET(...) \
    (int[]){ __VA_ARGS__, LX_SP_END }

#define TOKIN(_kind, ...) \
    tok_kind_in((_kind), \
        (lx_kind[]){ __VA_ARGS__ }, \
        sizeof((lx_kind[]){ __VA_ARGS__ }) / sizeof(lx_kind) \
    )

typedef enum {
    LX_TOK_BEGIN,
    /* redirs */
    LX_TOK_RDR_IN = LX_TOK_BEGIN,
    LX_TOK_RDR_OUT,
    LX_TOK_FD_IN,
    LX_TOK_FD_OUT,
    LX_TOK_APPEND,
    LX_TOK_RDR_EXCL,
    LX_TOK_RDR_IO,
    /* shell */
    LX_TOK_PIPE,
    LX_TOK_AMPER,
    LX_TOK_AND_IF,
    LX_TOK_OR_IF,
    LX_TOK_LPAREN,
    LX_TOK_RPAREN,
    LX_TOK_SEMI,
    LX_TOK_LBRACE,
    LX_TOK_RBRACE,
    LX_TOK_NL,
    /* parts of words */
    LX_TOK_CMD_SUB,
    LX_TOK_PROC_SUB,
    LX_TOK_SINGLEQ,
    LX_TOK_DOUBLEQ,
    LX_TOK_BACKSL,
    LX_TOK_WORD,
    /* no source trigger */
    LX_TOK_IO_NUM,
    LX_TOK_SPACE,
    LX_TOK_EOF,
    LX_TOK_END,
} lx_kind;

typedef enum {
    LX_SP_BEGIN = LX_TOK_END,
    LX_SP_NONE = LX_SP_BEGIN,
    LX_SP_SIMPLE,
    LX_SP_IF,
    LX_SP_ELSE,
    LX_SP_WHILE,
    LX_SP_NEGATE,
    LX_SP_FOR,
    LX_SP_SWITCH,
    LX_SP_CASE,
    LX_SP_IN,
    LX_SP_END,
} lx_special;

typedef enum {
    LX_Q_NONE,
    LX_Q_SINGLE,
    LX_Q_DOUBLE,
} lx_quote;

typedef enum {
    LX_FAIL = -1,
    LX_OK,
    LX_ERRNOENDQUOTE,
    LX_ERREMPTYESC,
    LX_ERRMISSINGDLIM
} lx_status;

struct lx_part {
    char *raw;
    lx_quote quote;
    bool no_term;
    const char *start, *end;

    int i, n;
};

typedef struct lx_part lx_part;
LINC_ARRAY_TYPE(da_part, lx_part);

struct lx_tok {
    lx_kind kind;
    const char *start, *end;

    int i, n;

    union {
        struct {
            lx_special spec;
            da_part parts;
        };

        int io_num;
    };
};

typedef struct lx_tok lx_tok;
LINC_ARRAY_TYPE(da_tok, lx_tok);

typedef struct {
    size_t src_n;
    const char *src;
    const char *cur_ch;
    bool tok_started;
    int status;
    lx_quote quote;

    const char *part_start;
    lx_tok *cur_tok;
    int paren_count;
    bool word_active;
} lx_lex;

bool tok_kind_in(lx_kind kind, lx_kind *vals, size_t n);
int lx_get_rparen(const char *src, size_t n);
int lx_next(lx_lex *l, da_tok *tokens);
void lx_init(lx_lex *l, const char *src, size_t n);

void lx_free_tok(lx_tok *tok);
void lx_free(da_tok *tokens);
void lx_tok_copy(lx_tok *dest, lx_tok *src, linc_allo *allo);

char *lx_word_str(lx_tok *tok);
bool lx_is_redir(lx_kind kind);
char *lx_tok_str(lx_kind kind);
int lx_rdr_def_io(lx_kind kind);

void lx_shift_toks(int shift, size_t shift_n, lx_tok *toks);
char *lx_errstr(lx_status stat);
void log_toks(da_tok *toks);

#endif
