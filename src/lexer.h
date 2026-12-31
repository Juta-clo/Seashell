#ifndef LEXER_H
#define LEXER_H

#include <stdint.h>
#include <ctype.h>

#include "linc/array.h"
#include "utils.h"

#define ISSPACE(_c) \
    (isspace((unsigned char)(_c)) && (_c) != '\n')

#define TOKLEN(_span) \
    (size_t)((_span).end - (_span).start)

#define T(_name) \
    LX_TOK_##_name
#define M(_name) \
    LX_M_##_name
#define LXSET(...) \
    (int[]){ __VA_ARGS__, -1 }

#define MODEIN(_kind, ...) \
    lx_mode_in((_kind), LXSET(__VA_ARGS__))
#define TOKIN(_kind, ...) \
    lx_tok_kind_in((_kind), LXSET(__VA_ARGS__))

   /* kind, delim, str, len, default_redir_fd, modes */
#define TOK_DATA \
    X(LX_TOK_RDR_IN  ,true ,"<" ,1,0 ,BITFL(LX_M_NOQ))                    \
    X(LX_TOK_RDR_OUT ,true ,">" ,1,1 ,BITFL(LX_M_NOQ))                    \
    X(LX_TOK_FD_IN   ,true ,"<&",2,0 ,BITFL(LX_M_NOQ))                    \
    X(LX_TOK_FD_OUT  ,true ,">&",2,1 ,BITFL(LX_M_NOQ))                    \
    X(LX_TOK_HDOC    ,true ,"<<",2,0 ,BITFL(LX_M_NOQ))                    \
    X(LX_TOK_APPEND  ,true ,">>",2,1 ,BITFL(LX_M_NOQ))                    \
    X(LX_TOK_RDR_EXCL,true ,">?",2,1 ,BITFL(LX_M_NOQ))                    \
    X(LX_TOK_RDR_IO  ,true ,"<>",2,0 ,BITFL(LX_M_NOQ))                    \
    X(LX_TOK_PIPE    ,true ,"|" ,1,-1,BITFL(LX_M_NOQ))                    \
    X(LX_TOK_AMPER   ,true ,"&" ,1,-1,BITFL(LX_M_NOQ))                    \
    X(LX_TOK_AND_IF  ,true ,"&&",2,-1,BITFL(LX_M_NOQ))                    \
    X(LX_TOK_OR_IF   ,true ,"||",2,-1,BITFL(LX_M_NOQ))                    \
    X(LX_TOK_LPAREN  ,true ,"(" ,1,-1,BITFL(LX_M_NOQ))                    \
    X(LX_TOK_RPAREN  ,true ,")" ,1,-1,BITFL(LX_M_NOQ))                    \
    X(LX_TOK_LBRACE  ,true ,"{" ,1,-1,BITFL(LX_M_NOQ))                    \
    X(LX_TOK_RBRACE  ,true ,"}" ,1,-1,BITFL(LX_M_NOQ))                    \
    X(LX_TOK_SEMI    ,true ,";" ,1,-1,BITFL(LX_M_NOQ))                    \
    X(LX_TOK_NL      ,true ,"\n",1,-1,BITFL(LX_M_NOQ)|BITFL(LX_M_LINES)|  \
                                      BITFL(LX_M_HDOC))                   \
    X(LX_TOK_CMDSUB  ,false,"$(",2,-1,BITFL(LX_M_NOQ)|BITFL(LX_M_DBLQ))   \
    X(LX_TOK_PROCSUB ,false,"<(",2,-1,BITFL(LX_M_NOQ)|BITFL(LX_M_DBLQ))   \
    X(LX_TOK_DBLQ    ,false,"\"",1,-1,BITFL(LX_M_NOQ)|BITFL(LX_M_DBLQ))   \
    X(LX_TOK_SGLQ    ,false,"'" ,1,-1,BITFL(LX_M_NOQ)|BITFL(LX_M_SGLQ))   \
    X(LX_TOK_BACKSL  ,false,"\\",1,-1,BITFL(LX_M_NOQ)|BITFL(LX_M_DBLQ))   \
    X(LX_TOK_VAR     ,false,"$" ,1,-1,BITFL(LX_M_NOQ)|BITFL(LX_M_DBLQ))   \
    X(LX_TOK_TILDE   ,false,"~" ,1,-1,BITFL(LX_M_NOQ))                    \
    X(LX_TOK_EOF     ,true ,NULL,0,-1,0)                                  \
    X(LX_TOK_TEXT    ,false,NULL,0,-1,0)                                  \
    X(LX_TOK_SPACE   ,true ,NULL,0,-1,BITFL(LX_M_NOQ))

/* _kind, _str */
#define SP_DATA \
    X(LX_SP_NONE  ,""      ) \
    X(LX_SP_IF    ,"if"    ) \
    X(LX_SP_ELSE  ,"else"  ) \
    X(LX_SP_WHILE ,"while" ) \
    X(LX_SP_NEGATE,"!"     ) \
    X(LX_SP_FOR   ,"for"   ) \
    X(LX_SP_SWITCH,"switch") \
    X(LX_SP_CASE  ,"case"  ) \
    X(LX_SP_IN    ,"in"    )

typedef enum {
    LX_TOK_FIRST,

    /* Redirects */
    LX_TOK_RDR_FIRST = LX_TOK_FIRST,
    LX_TOK_RDR_IN = LX_TOK_RDR_FIRST,
    LX_TOK_RDR_OUT,
    LX_TOK_FD_IN,
    LX_TOK_FD_OUT,
    LX_TOK_HDOC,
    LX_TOK_APPEND,
    LX_TOK_RDR_EXCL,
    LX_TOK_RDR_IO,
    LX_TOK_RDR_LAST = LX_TOK_RDR_IO,

    /* Delimiters */
    LX_TOK_DELIM_FIRST,
    LX_TOK_PIPE = LX_TOK_DELIM_FIRST,
    LX_TOK_AMPER,
    LX_TOK_AND_IF,
    LX_TOK_OR_IF,
    LX_TOK_LPAREN,
    LX_TOK_RPAREN,
    LX_TOK_LBRACE,
    LX_TOK_RBRACE,
    LX_TOK_SEMI,
    LX_TOK_NL,
    LX_TOK_DELIM_LAST = LX_TOK_NL,

    /* Word parts */
    LX_TOK_WORD_FIRST,
    LX_TOK_CMDSUB = LX_TOK_WORD_FIRST,
    LX_TOK_PROCSUB,
    LX_TOK_DBLQ,
    LX_TOK_SGLQ,
    LX_TOK_BACKSL,
    LX_TOK_VAR,
    LX_TOK_TILDE,
    LX_TOK_WORD_LAST = LX_TOK_TILDE,

    /* Synthetic */
    LX_TOK_SYN_FIRST,
    LX_TOK_EOF = LX_TOK_SYN_FIRST,
    LX_TOK_TEXT,
    LX_TOK_SPACE,
    LX_TOK_SYN_LAST = LX_TOK_SPACE,

    LX_TOK_LAST = LX_TOK_SYN_LAST,
    LX_TOK_COUNT,
} lx_kind;

typedef enum {
    LX_SP_FIRST = LX_TOK_COUNT,
    LX_SP_NONE = LX_SP_FIRST,
    LX_SP_IF,
    LX_SP_ELSE,
    LX_SP_WHILE,
    LX_SP_NEGATE,
    LX_SP_FOR,
    LX_SP_SWITCH,
    LX_SP_CASE,
    LX_SP_IN,
    LX_SP_LAST = LX_SP_IN,

    LX_SP_COUNT = (LX_SP_LAST + 1) - LX_SP_FIRST,
} lx_special;

typedef enum {
    LX_M_FIRST,
    LX_M_NOQ = LX_M_FIRST,
    LX_M_SGLQ,
    LX_M_DBLQ,
    LX_M_HDOC,
    LX_M_LINES,
    LX_M_LAST = LX_M_LINES,

    LX_M_COUNT,
} lx_mode;

typedef struct {
    lx_kind kind;
    const char *start, *end;
    size_t i, n;
} lx_tok;
LINC_ARRAY_TYPE(da_tok, lx_tok);

typedef struct {
    size_t src_n;
    const char *src;
    const char *cur_ch;
    lx_mode mode;
} lx_lex;
LINC_ARRAY_TYPE(da_lex, lx_lex);

void lx_init(void);
lx_lex lx_create(const char *src, size_t n);

lx_tok lx_next(lx_lex *l);
void lx_set_mode(lx_lex *l, lx_mode quote);
lx_tok lx_peek_tok(const lx_lex *l, size_t n);
int lx_peek_char(lx_lex *l, size_t n);

uint64_t lx_tok_modes(lx_kind kind);
bool lx_mode_in(lx_mode mode, int vals[]);
bool lx_tok_kind_in(lx_kind kind, int vals[]);
const char *lx_tok_str(lx_kind kind);

bool lx_is_word(lx_kind kind);
bool lx_is_redir(lx_kind kind);
const char *lx_tok_kind_str(lx_kind kind);
size_t lx_get_i(lx_lex *l);
lx_special lx_get_spec(const char *s, size_t n);
int lx_get_default_redir_fd(lx_kind kind);

#endif
