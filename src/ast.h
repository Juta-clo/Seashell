#ifndef AST_H
#define AST_H

#include "linc/array.h"
#include "lexer.h"

/* ast */
typedef struct ast_tinfo ast_tinfo;
typedef struct ast_source ast_source;
/* structure */
typedef struct ps_ast ps_ast;
typedef struct ps_chain ps_chain;
typedef struct ps_andor ps_andor;
typedef struct ps_pline ps_pline;
typedef struct ps_cmd ps_cmd;
/* command parts */
typedef struct ps_hdoc ps_hdoc;
typedef struct ps_redir ps_redir;
typedef struct ps_simple ps_simple;
typedef struct ps_if_st ps_if_st;
typedef struct ps_if_part ps_if_part;
typedef struct ps_while_st ps_while_st;
typedef struct ps_for_st ps_for_st;
typedef struct ps_func ps_func;
typedef struct ps_switch_st ps_switch_st;
typedef struct ps_case_st ps_case_st;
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

LINC_ARRAY_TYPE(da_part, ps_part);
LINC_ARRAY_TYPE(da_word, ps_word);
LINC_ARRAY_TYPE(da_hdocp, ps_hdoc *);
LINC_ARRAY_TYPE(da_redir, ps_redir);
LINC_ARRAY_TYPE(da_cmd, ps_cmd);
LINC_ARRAY_TYPE(da_andor, ps_andor);
LINC_ARRAY_TYPE(da_ast, ps_ast);
LINC_ARRAY_TYPE(da_chain, ps_chain);
LINC_ARRAY_TYPE(da_if_part, ps_if_part);
LINC_ARRAY_TYPE(da_case_st, ps_case_st);
LINC_ARRAY_TYPE(da_atom, ps_atom);
LINC_ARRAY_TYPE(da_ast_tinfo, ast_tinfo);

typedef enum {
    AST_CTX_NONE = 0, /* Must stay 0! */
    AST_CTX_NAME,
    AST_CTX_ARG,
    AST_CTX_TARGET,
    AST_CTX_CASE_PATTERN,
    AST_CTX_HDOC_DELIM,
    AST_CTX_SWITCH_EXPR,
    AST_CTX_FOR_VAL,
    AST_CTX_DBLQ,
    AST_CTX_SGLQ,
} ast_node_ctx;

typedef enum {
    AST_NODE_START,
    AST_NODE_TEXT = AST_NODE_START,
    AST_NODE_ESC,
    AST_NODE_VAR,
    AST_NODE_HOME,
    AST_NODE_ESCAPE,
    AST_NODE_CMDSUB,
    AST_NODE_PROCSUB,
    AST_NODE_PART,
    AST_NODE_WORD,
    AST_NODE_HDOC,
    AST_NODE_REDIR,
    AST_NODE_BGROUP,
    AST_NODE_SUBSH,
    AST_NODE_IF_PART,
    AST_NODE_IF,
    AST_NODE_FOR,
    AST_NODE_SWITCH,
    AST_NODE_CASE,
    AST_NODE_WHILE,
    AST_NODE_FUNC,
    AST_NODE_SIMPLE,
    AST_NODE_CMD,
    AST_NODE_PLINE,
    AST_NODE_ANDOR,
    AST_NODE_CHAIN,
    AST_NODE_AST,
    AST_NODE_END = AST_NODE_CHAIN,
    AST_NODE_COUNT,
} ast_node_type;
LINC_ARRAY_TYPE(da_node_type, ast_node_type);

typedef enum {
    AST_NODE_ERROR,
    AST_NODE_ADVANCE,
    AST_NODE_RECOVER,
    AST_NODE_ENTER,
    AST_NODE_EXIT,
    AST_NODE_MODE,
} ast_node_action;

typedef enum {
    AST_WORD_NAME,
    AST_WORD_ARG,
    AST_WORD_REDIR,
    AST_WORD_FOR_IND,
    AST_WORD_FOR_VAL,
    AST_WORD_SWITCH_EXPR,
    AST_WORD_SWITCH_PATTERN,
    AST_WORD_NONE,
} ast_word_type;

struct ast_source {
    lx_lex l;
    char *data;
    size_t data_n;
    size_t nl_cnt;

    int refs;
    ast_source *next;
    ast_source *prev;
};

struct ast_tinfo {
    lx_tok tok;
    lx_mode mode;
    bool err_tok;
    bool keyword;
};

typedef struct {
    const char *start, *end;
    size_t i, n;
    da_ast_tinfo toks;
} ast_span;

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
    ast_span span;
    linc_allo allo;
    da_chain chains;

    int refs;
    ps_ast *next;
    ps_ast *prev;
    ast_source *source;
};

struct ps_var {
    ast_span span;
};

struct ps_text {
    ast_span span;
};

struct ps_home {
    ast_span span;
};

struct ps_esc {
    ast_span span;
};

struct ps_cmdsub {
    ast_span span;
    ps_ast body;
};

struct ps_procsub {
    ast_span span;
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
    ast_span span;
    da_atom atoms;
    ps_quote quote;
};

struct ps_word {
    ast_span span;
    da_part parts;
};

struct ps_hdoc {
    ast_span span;
    ps_word delim;
    da_atom lines;
    bool delim_found;
};

struct ps_redir {
    ast_span span;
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
    ast_span span;
    da_word words;
};

struct ps_if_part {
    ast_span span;
    bool has_cond;
    ps_ast cond;
    ps_ast body;
};

struct ps_if_st {
    ast_span span;
    da_if_part parts;
};

struct ps_while_st {
    ast_span span;
    ps_ast cond;
    ps_ast body;
};

struct ps_for_st {
    ast_span span;
    ps_text ind;
    da_word vals;
    ps_ast body;
};

struct ps_func {
    ast_span span;
    ps_text name;
    ps_ast body;
};

struct ps_case_st {
    ast_span span;
    da_word patterns;
    ps_ast body;
};

struct ps_switch_st {
    ast_span span;
    ps_word expr;
    da_case_st cases;
};

struct ps_bgroup {
    ast_span span;
    ps_ast body;
};

struct ps_subsh {
    ast_span span;
    ps_ast body;
};

struct ps_cmd {
    ast_span span;
    ps_cmd_kind kind;
    da_redir redirs;

    union {
        ps_simple simple;
        ps_subsh subsh;
        ps_bgroup bgroup;
        ps_if_st if_st;
        ps_while_st while_st;
        ps_for_st for_st;
        ps_switch_st switch_st;

        struct {
            ps_func func;
            ps_ast *ast; /* owning ast ref */
        };
    };
};

struct ps_pline {
    ast_span span;
    da_cmd cmds;
    bool negated;
};

struct ps_andor {
    ast_span span;
    ps_pline pline;
    ps_andor_op op;
};

struct ps_chain {
    ast_span span;
    da_andor andors;
    int bg;
};

typedef struct {
    ast_node_type type;
    ast_node_ctx ctx;
    ast_span span;
    void *node;
} ast_node_info;

typedef void (ast_node_cb)(ast_node_info, void *);

typedef enum {
    AST_DESCEND,
    AST_SKIP,
    AST_STOP,
} ast_directive;

typedef struct ast_visitor ast_visitor;
typedef ast_directive (ast_visitor_cb)(ast_node_info *, ast_visitor *);

struct ast_visitor {
    ast_visitor_cb *cb;
    void *user;
};

ast_source *ast_src_create(const char *s, size_t n);
void ast_src_ref(ast_source *src);
void ast_src_unref(ast_source *src);

void ast_ref(ps_ast *ast);
ps_ast *ast_create(ast_source *src);
void ast_unref(ps_ast *ast);

void ast_visit(ast_node_type type, void *node, ast_visitor *v);

#endif
