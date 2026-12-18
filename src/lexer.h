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

/* _kind, _delim, _redir, _str, _rend_str, _str_len, _default_io */
#define TOK_DATA \
    X(LX_TOK_RDR_IN  ,true ,true ,false,"<" ,"<"  ,1,0 ) \
    X(LX_TOK_RDR_OUT ,true ,true ,false,">" ,">"  ,1,1 ) \
    X(LX_TOK_FD_IN   ,true ,true ,false,"<&","<&" ,2,0 ) \
    X(LX_TOK_FD_OUT  ,true ,true ,false,">&",">&" ,2,1 ) \
    X(LX_TOK_APPEND  ,true ,true ,false,">>",">>" ,2,1 ) \
    X(LX_TOK_RDR_EXCL,true ,true ,false,">?",">?" ,2,1 ) \
    X(LX_TOK_RDR_IO  ,true ,true ,false,"<>","<>" ,2,0 ) \
    X(LX_TOK_PIPE    ,true ,false,false,"|" ,"|"  ,1,-1) \
    X(LX_TOK_AMPER   ,true ,false,false,"&" ,"&"  ,1,-1) \
    X(LX_TOK_AND_IF  ,true ,false,false,"&&","&&" ,2,-1) \
    X(LX_TOK_OR_IF   ,true ,false,false,"||","||" ,2,-1) \
    X(LX_TOK_LPAREN  ,true ,false,false,"(" ,"("  ,1,-1) \
    X(LX_TOK_RPAREN  ,true ,false,false,")" ,")"  ,1,-1) \
    X(LX_TOK_LBRACE  ,true ,false,false,"{" ,"{"  ,1,-1) \
    X(LX_TOK_RBRACE  ,true ,false,false,"}" ,"}"  ,1,-1) \
    X(LX_TOK_SEMI    ,true ,false,false,";" ,";"  ,1,-1) \
    X(LX_TOK_NL      ,true ,false,false,"\n","\\n",1,-1) \
    X(LX_TOK_CMD_SUB ,false,false,true ,"$(","$(" ,2,-1) \
    X(LX_TOK_PROC_SUB,false,false,true ,"<(","<(" ,2,-1) \
    X(LX_TOK_DOUBLEQ ,false,false,true ,"\"","\"" ,1,-1) \
    X(LX_TOK_SINGLEQ ,false,false,true ,"'" ,"'"  ,1,-1) \
    X(LX_TOK_BACKSL  ,false,false,true ,"\\","\\" ,1,-1) \
    X(LX_TOK_EOF     ,false,false,false,""  ,"eof",0,-1) \
    X(LX_TOK_TEXT    ,false,false,true ,""  ,""   ,0,-1) \
    X(LX_TOK_IO_NUM  ,false,false,false,""  ,""   ,0,-1) \
    X(LX_TOK_SPACE   ,true ,false,false,""  ,""   ,0,-1)

/* _kind, _str */
#define SP_DATA \
    X(LX_SP_NONE  ,""      ) \
    X(LX_SP_SIMPLE,""      ) \
    X(LX_SP_IF    ,"if"    ) \
    X(LX_SP_ELSE  ,"else"  ) \
    X(LX_SP_WHILE ,"while" ) \
    X(LX_SP_NEGATE,"!"     ) \
    X(LX_SP_FOR   ,"for"   ) \
    X(LX_SP_SWITCH,"switch") \
    X(LX_SP_CASE  ,"case"  ) \
    X(LX_SP_IN    ,"in"    )

#define X(_kind, ...) _kind,
typedef enum {
    TOK_DATA
    LX_TOK_END,
    LX_TOK_BEGIN = 0,
} lx_kind;
#undef X

#define X(_kind, ...) _kind,
typedef enum {
    LX_SP_INTERNAL_START = LX_TOK_END - 1,
    SP_DATA
    LX_SP_END,
    LX_SP_BEGIN = LX_TOK_END,
} lx_special;
#undef X

typedef enum {
    LX_Q_NONE,
    LX_Q_SINGLE,
    LX_Q_DOUBLE,
} lx_quote;

typedef enum {
    LX_OK,
    LX_ERRNOENDQUOTE,
    LX_ERREMPTYESC,
    LX_ERRMISSINGDLIM
} lx_status;

struct lx_part {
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
    lx_quote quote;
} lx_lex;

LINC_ARRAY_TYPE(da_lex, lx_lex);

void lx_init(void);
lx_lex lx_create(const char *src, size_t n);

void lx_set_quote_mode(lx_lex *l, lx_quote quote);
int lx_next(lx_lex *l, lx_tok *tok);
int lx_peek(lx_lex *l, size_t n, lx_kind *kind);
int lx_delim_pair(const char *src, size_t n);
char *lx_err_str(lx_status stat);

void lx_tok_copy(lx_tok *dest, lx_tok *src, linc_allo *allo);
void lx_tok_free(lx_tok *tok);

bool lx_is_word(lx_kind kind);
bool lx_is_redir(lx_kind kind);
int lx_rdr_def_io(lx_kind kind);
bool tok_kind_in(lx_kind kind, lx_kind *vals, size_t n);

#endif
