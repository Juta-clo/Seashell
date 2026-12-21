#ifndef AST_H
#define AST_H

#include "linc/array.h"

typedef struct ps_segment ps_segment;
typedef struct ps_word ps_word;
typedef struct ps_redir ps_redir;
typedef struct ps_cmd ps_cmd;
typedef struct ps_pline ps_pline;
typedef struct ps_andor ps_andor;
typedef struct ps_ast ps_ast;
typedef struct ps_chain ps_chain;
typedef struct ps_simple ps_simple;
typedef struct ps_if ps_if;
typedef struct ps_if_part ps_if_part;
typedef struct ps_while ps_while;
typedef struct ps_for ps_for;
typedef struct ps_func ps_func;
typedef struct ps_switch ps_switch;
typedef struct ps_case ps_case;

LINC_ARRAY_TYPE(da_segment, ps_segment);
LINC_ARRAY_TYPE(da_word, ps_word);
LINC_ARRAY_TYPE(da_redir, ps_redir);
LINC_ARRAY_TYPE(da_cmd, ps_cmd);
LINC_ARRAY_TYPE(da_andor, ps_andor);
LINC_ARRAY_TYPE(da_ast, ps_ast);
LINC_ARRAY_TYPE(da_chain, ps_chain);
LINC_ARRAY_TYPE(da_if_part, ps_if_part);
LINC_ARRAY_TYPE(da_case, ps_case);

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
    PS_WORD_NAME,
    PS_WORD_ARG,
    PS_WORD_REDIR,
    PS_WORD_FOR_IND,
    PS_WORD_FOR_VAL,
    PS_WORD_SWITCH_EXPR,
    PS_WORD_SWITCH_PATTERN,
    PS_WORD_NONE,
} ps_word_type;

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
    int i;
};

struct ps_segment {
    const char *start, *end;
    int i, n;
    ps_quote quote;
    bool no_term;
    char *raw;
};

struct ps_word {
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
    int i;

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
            ps_ast *ast; /* owning ast ref */
        };
    };
};

struct ps_pline {
    da_cmd cmds;
    int i;
    bool negated;
};

struct ps_andor {
    ps_pline pline;
    ps_andor_op op;
    int i;
};

char *ast_word_str(ps_word *word);
char *ast_redir_str(ps_redir *redir);
char *ast_cmd_str(ps_cmd *cmd);
char *ast_pline_str(ps_pline *pline);
char *ast_chain_str(ps_chain *chain);
char *ast_ast_str(ps_ast *ast);

void ast_ref(ps_ast *ast);
ps_ast *ast_create(void);
void ast_release(ps_ast *ast);

int ast_ind_word(int curs, ps_ast *ast, ps_word **word);

#endif
