#ifndef AST_H
#define AST_H

#include "linc/array.h"
#include "lexer.h"

/* structure */
typedef struct ps_tok_info ps_tok_info;
typedef struct ps_source ps_source;
typedef struct ps_cmd ps_cmd;
typedef struct ps_pline ps_pline;
typedef struct ps_andor ps_andor;
typedef struct ps_ast ps_ast;
typedef struct ps_chain ps_chain;
/* command parts */
typedef struct ps_hdoc ps_hdoc;
typedef struct ps_redir ps_redir;
typedef struct ps_simple ps_simple;
typedef struct ps_if ps_if;
typedef struct ps_if_part ps_if_part;
typedef struct ps_while ps_while;
typedef struct ps_for ps_for;
typedef struct ps_func ps_func;
typedef struct ps_switch ps_switch;
typedef struct ps_case ps_case;
typedef struct ps_bgroup ps_bgroup;
typedef struct ps_subsh ps_subsh;
/* word parts */
typedef struct ps_word ps_word;
typedef struct ps_part ps_part;
typedef struct ps_atom ps_atom;
typedef struct ps_var ps_var;
typedef struct ps_text ps_text;
typedef struct ps_home ps_home;
typedef struct ps_esc ps_esc;
typedef struct ps_cmdsub ps_cmdsub;
typedef struct ps_procsub ps_procsub;

LINC_ARRAY_TYPE(da_tok_info, ps_tok_info);
LINC_ARRAY_TYPE(da_part, ps_part);
LINC_ARRAY_TYPE(da_word, ps_word);
LINC_ARRAY_TYPE(da_hdocp, ps_hdoc *);
LINC_ARRAY_TYPE(da_redir, ps_redir);
LINC_ARRAY_TYPE(da_cmd, ps_cmd);
LINC_ARRAY_TYPE(da_andor, ps_andor);
LINC_ARRAY_TYPE(da_ast, ps_ast);
LINC_ARRAY_TYPE(da_chain, ps_chain);
LINC_ARRAY_TYPE(da_if_part, ps_if_part);
LINC_ARRAY_TYPE(da_case, ps_case);
LINC_ARRAY_TYPE(da_atom, ps_atom);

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

struct ps_tok_info {
    lx_tok tok;
    lx_mode mode;
    bool err_tok;
};

struct ps_source {
    lx_lex l;
    char *data;
    size_t data_n;
    size_t nl_cnt;

    int refs;
    ps_source *next;
    ps_source *prev;
};

typedef struct {
    const char *start, *end;
    size_t i, n;
} ps_span;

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
    PS_ATOM_TEXT,
    PS_ATOM_CMDSUB,
    PS_ATOM_PROCSUB,
    PS_ATOM_ESCAPE,
    PS_ATOM_VAR,
    PS_ATOM_HOME,
} ps_atom_type;

struct ps_ast {
    linc_allo allo;
    da_chain chains;
    da_tok_info toks;
    const char *src;

    int refs;
    ps_ast *next;
    ps_ast *prev;
    ps_source *source;
};

struct ps_var {
    ps_span span;
};

struct ps_text {
    ps_span span;
};

struct ps_home {
    ps_span span;
};

struct ps_esc {
    ps_span span;
};

struct ps_cmdsub {
    ps_span span;
    ps_ast body;
};

struct ps_procsub {
    ps_span span;
    ps_ast body;
};

struct ps_atom {
    ps_atom_type type;

    union {
        ps_text text;
        ps_home home;
        ps_esc esc;
        ps_var var;
        ps_cmdsub cmdsub;
        ps_procsub procsub;
    };
};

struct ps_part {
    ps_span span;
    da_atom atoms;
    ps_quote quote;
};

struct ps_word {
    ps_span span;
    da_part parts;
};

struct ps_hdoc {
    ps_span span;
    ps_word delim;
    da_atom lines;
    bool delim_found;
};

struct ps_redir {
    ps_span span;
    int io_num;
    bool append;
    bool rdr_in;
    bool fd_dup;
    bool no_clob;
    bool in_out;
    bool is_hdoc;
    ps_word target;
    ps_hdoc *hdoc;
};

struct ps_simple {
    ps_span span;
    da_word words;
};

struct ps_if_part {
    ps_span span;
    bool has_cond;
    ps_ast cond;
    ps_ast body;
};

struct ps_if {
    ps_span span;
    da_if_part parts;
};

struct ps_while {
    ps_span span;
    ps_ast cond;
    ps_ast body;
};

struct ps_for {
    ps_span span;
    ps_atom ind;
    da_word vals;
    ps_ast body;
};

struct ps_func {
    ps_span span;
    ps_atom name;
    ps_ast body;
};

struct ps_case {
    ps_span span;
    da_word patterns;
    ps_ast body;
};

struct ps_switch {
    ps_span span;
    ps_word expr;
    da_case cases;
};

struct ps_bgroup {
    ps_span span;
    ps_ast body;
};

struct ps_subsh {
    ps_span span;
    ps_ast body;
};

struct ps_cmd {
    ps_span span;
    ps_cmd_kind kind;
    da_redir redirs;
    int i;

    union {
        ps_simple simple;
        ps_subsh subsh;
        ps_bgroup bgroup;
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
    ps_span span;
    da_cmd cmds;
    int i;
    bool negated;
};

struct ps_andor {
    ps_span span;
    ps_pline pline;
    ps_andor_op op;
    int i;
};

struct ps_chain {
    ps_span span;
    da_andor andors;
    int bg;
    int i;
};

typedef struct {
    lx_kind tok_kind;
    lx_special tok_spec;
    lx_mode mode;
    ps_word *word;
    ps_word_type word_type;
    bool err_tok;
    size_t i, n;
} ast_node_info;

typedef void (ast_node_cb)(ast_node_info, void *);

char *ast_word_str(ps_word *word);
char *ast_redir_str(ps_redir *redir);
char *ast_cmd_str(ps_cmd *cmd);
char *ast_pline_str(ps_pline *pline);
char *ast_chain_str(ps_chain *chain);
char *ast_ast_str(ps_ast *ast);

ps_source *ast_src_create(const char *s, size_t n);
void ast_src_ref(ps_source *src);
void ast_src_unref(ps_source *src);

void ast_ref(ps_ast *ast);
ps_ast *ast_create(ps_source *src);
void ast_unref(ps_ast *ast);

void ast_visitor(ps_ast *ast, ast_node_cb *cb, void *ctx);

#endif
