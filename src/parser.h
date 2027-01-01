#ifndef PARSER_H
#define PARSER_H

#include <stddef.h>

#include "ast.h"
#include "lexer.h"

#define PS_ERROR -1
#define PS_OK    0
#define PS_NONE  1

typedef enum {
    PS_STATUS_OK,
    PS_STATUS_ERROR,
    PS_STATUS_MORE,
    PS_STATUS_NONE,
} ps_status;

typedef struct {
    ps_status status;

    union {
        /* ERROR */
        struct {
            const char *exp;
            lx_tok prev_tok;
        };
    };
} ps_result;

LINC_ARRAY_TYPE(da_redirp, ps_redir *);

typedef enum {
    PS_NODE_ERROR,
    PS_NODE_ADVANCE,
    PS_NODE_RECOVER,
    PS_NODE_ENTER,
    PS_NODE_EXIT,
    PS_NODE_MODE,
} ps_node_action;

typedef enum {
    PS_NODE_START,
    PS_NODE_TEXT = PS_NODE_START,
    PS_NODE_ESC,
    PS_NODE_VAR,
    PS_NODE_TILDE,
    PS_NODE_ESCAPE,
    PS_NODE_CMDSUB,
    PS_NODE_PROCSUB,
    PS_NODE_DBLQ,
    PS_NODE_SGLQ,
    PS_NODE_NOQ,
    PS_NODE_WORD,
    PS_NODE_IO_NUM,
    PS_NODE_HDOC,
    PS_NODE_REDIR,
    PS_NODE_BGROUP,
    PS_NODE_SUBSH,
    PS_NODE_IF_PART,
    PS_NODE_IF,
    PS_NODE_FOR,
    PS_NODE_SWITCH,
    PS_NODE_CASE,
    PS_NODE_WHILE,
    PS_NODE_FUNC,
    PS_NODE_SIMPLE,
    PS_NODE_CMD,
    PS_NODE_PLINE,
    PS_NODE_ANDOR,
    PS_NODE_CHAIN,
    PS_NODE_AST,
    PS_NODE_END = PS_NODE_CHAIN,
    PS_NODE_COUNT,
} ps_node_type;

LINC_ARRAY_TYPE(da_node_type, ps_node_type);

typedef struct {
    ps_node_type node_type;
    const char *node_str;
    ps_result result;
    ps_span *span;
    int *recover;
} ps_instr_ctx;

typedef struct {
    ps_node_action action_type;
    ps_node_type node_type;
    lx_tok tok;
    lx_tok ntok;
    lx_mode mode;
    const char *node_str;
    int status;
    ps_span span;
} ps_node_ctx;

typedef struct {
    int line_n;
    int col_start;
    int col_end;
    lx_tok err_tok;
    lx_tok line_tok;
    void *user;
    ps_result *result;
} ps_err_ctx;

typedef char *(ps_input_cb)(const char *construct, size_t n);
typedef void (ps_err_cb)(ps_err_ctx *ctx, const void *user);
typedef void (ps_node_cb)(ps_node_ctx *ctx, void *user);

typedef struct {
    bool cont_on_err;
    bool parse_all;
    ps_node_cb *node_cb;
    void *node_user;
    ps_err_cb *err_cb;
    const void *err_user;
} ps_opt;

typedef struct {
    ps_opt opts;
    ps_ast *ast;
    da_hdocp pend_hdocs;
    da_node_type node_stack;
    ps_source *source;
    bool last_err;
    bool had_err;
    const char *last_end;
} ps_parse;

[[nodiscard]]
int ps_next(ps_parse *p, ps_ast **ast);
ps_parse ps_create(const char *src, size_t src_n, ps_opt opts);
void ps_destroy(ps_parse *p);

#endif
