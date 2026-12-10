#ifndef PARSER_H
#define PARSER_H

#include <stddef.h>

#include <linc/array.h>
#include "lexer.h"

#define PS_OK    0
#define PS_NONE  1
#define PS_ERROR -1

typedef enum {
    PS_NO_IF,
    PS_AND_IF,
    PS_OR_IF,
} ps_andor_op;

typedef enum {
    PS_Q_NONE,
    PS_Q_SINGLE,
    PS_Q_DOUBLE,
} ps_quote;

typedef enum {
    PS_CMD_SIMPLE,
    PS_CMD_SUBSH,
    PS_CMD_BGROUP,
    PS_CMD_IF,
    PS_CMD_WHILE,
    PS_CMD_FOR,
    PS_CMD_FUNC,
    PS_CMD_SWITCH,
} ps_cmd_kind;

typedef enum {
    PS_INFO_SUBSH  = 1,
    PS_INFO_CHAIN  = 2,
    PS_INFO_AND_IF = 4,
    PS_INFO_OR_IF  = 8,
    PS_INFO_NO_IF  = 16,
    PS_INFO_CMD    = 32,
    PS_INFO_REDIR  = 64,
    PS_INFO_NAME   = 128,
    PS_INFO_ARG    = 256,
    PS_INFO_SEG    = 512,
    PS_INFO_EMPTY  = 1024,
} ps_kind;

typedef struct ps_segment ps_segment;
typedef struct ps_word ps_word;
typedef struct ps_redir ps_redir;
typedef struct ps_cmd ps_cmd;
typedef struct ps_pline ps_pline;
typedef struct ps_andor ps_andor;
typedef struct ps_ast ps_ast;
typedef struct ps_chain ps_chain;
typedef struct ps_info ps_info;
typedef struct ps_simple ps_simple;
typedef struct ps_if ps_if;
typedef struct ps_if_part ps_if_part;
typedef struct ps_while ps_while;
typedef struct ps_for ps_for;
typedef struct ps_func ps_func;
typedef struct ps_switch ps_switch;
typedef struct ps_case ps_case;
typedef struct ps_opts ps_opts;

LINC_ARRAY_TYPE(da_segment, ps_segment);
LINC_ARRAY_TYPE(da_word, ps_word);
LINC_ARRAY_TYPE(da_redir, ps_redir);
LINC_ARRAY_TYPE(da_cmd, ps_cmd);
LINC_ARRAY_TYPE(da_andor, ps_andor);
LINC_ARRAY_TYPE(da_ast, ps_ast);
LINC_ARRAY_TYPE(da_chain, ps_chain);
LINC_ARRAY_TYPE(da_if_part, ps_if_part);
LINC_ARRAY_TYPE(da_case, ps_case);

struct ps_simple {
    da_word words;
};

struct ps_ast {
    da_chain chains;
    linc_allo allo;

    int refs;
    ps_ast *next;
    ps_ast *prev;
};

struct ps_chain {
    da_andor andors;
    int bg;
    int i, n;
};

struct ps_segment {
    char *raw;
    ps_quote quote;
    int i, n;
};

struct ps_word {
    char *arg;
    int i, n;
    da_segment segments;
};

struct ps_redir {
    int io_num;
    int append;
    bool rdr_in;
    bool fd_dup;
    bool no_clob;
    bool in_out;
    ps_word target;
};

struct ps_if_part {
    bool has_cond;
    ps_ast cond;
    ps_ast body;
};

struct ps_if {
    da_if_part parts;
};

struct ps_while {
    ps_ast cond;
    ps_ast body;
};

struct ps_for {
    ps_word ind;
    da_word vals;
    ps_ast body;
};

struct ps_func {
    char *name;
    ps_ast body;
};

struct ps_case {
    da_word patterns;
    ps_ast body;
};

struct ps_switch {
    ps_word expr;
    da_case cases;
};

struct ps_cmd {
    ps_cmd_kind kind;
    da_redir redirs;
    int i, n;

    union {
        ps_simple simple;
        ps_ast subsh;
        ps_ast bgroup;
        ps_if if_st;
        ps_while while_st;
        ps_for for_st;
        ps_switch switch_st;

        struct {
            ps_func func;
            ps_ast *ast; /* owning ast */
        };
    };
};

struct ps_pline {
    da_cmd cmds;
    int i, n;
    bool negated;
};

struct ps_andor {
    ps_pline pline;
    ps_andor_op op;
    int i, n;
};

struct ps_info {
    uint64_t kinds;
    ps_ast *ast;

    ps_ast *subsh;
    ps_ast *bgroup;
    ps_chain *chain;
    ps_andor *andor;
    ps_cmd *cmd;
    ps_redir *redir;
    ps_word *word;
    ps_segment *seg;
};

struct ps_opts {
    bool print_err;
    bool alias;
    bool cont_on_err;
    bool parse_all;
    bool interactive;
    const char *file;
};

typedef struct {
    linc_allo allo;
    ps_opts opts;
    da_tok toks;
    lx_tok *tok;
    size_t tok_i;
    da_tok err_toks;
    /* internal use */
    ps_ast *ast;
    int line_n;
} ps_parse;

void ast_ref(ps_ast *ast);
ps_ast *ast_create(void);
void ast_release(ps_ast *ast);

void ps_free(ps_parse *p);
void ps_init(ps_parse *p, da_tok *toks, ps_opts opts);
int ps_next(ps_parse *scan, ps_ast **ast);
void ps_get_info(int i, ps_ast *ast, ps_info *info);

#endif
