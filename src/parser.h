#ifndef PARSER_H
#define PARSER_H

#include <stddef.h>

#include "ast.h"
#include "lexer.h"

#define PS_ERROR -1
#define PS_OK    0
#define PS_NONE  1

LINC_ARRAY_TYPE(da_redirp, ps_redir *);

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

typedef struct {
    ast_node_type node_type;
    const char *node_str;
    ps_result result;
    ast_span *span;
    int *recover;
} ps_instr_ctx;

typedef struct {
    ast_node_action action_type;
    ast_node_type node_type;
    lx_tok tok;
    lx_tok ntok;
    lx_mode mode;
    const char *node_str;
    int status;
    ast_span span;
} ps_trace_ctx;
typedef void (ps_trace_cb)(ps_trace_ctx *ctx, void *user);

typedef struct {
    int line_n;
    int col_start;
    int col_end;
    lx_tok err_tok;
    lx_tok line_tok;
    void *user;
    ps_result *result;
} ps_err_ctx;
typedef void (ps_err_cb)(ps_err_ctx *ctx, const void *user);

typedef struct {
    bool cont_on_err;
    bool parse_all;
    ps_trace_cb *node_cb;
    void *node_user;
    ps_err_cb *err_cb;
    const void *err_user;
} ps_opt;

typedef struct {
    ast_node_type type;
    da_ast_tinfo toks;
} ps_frame;
LINC_ARRAY_TYPE(da_ps_frame, ps_frame);

typedef struct {
    ps_opt opts;
    ps_ast *ast;
    da_hdocp pend_hdocs;
    ast_source *source;
    bool last_err;
    bool had_err;
    const char *last_end;
    da_ps_frame frames;
} ps_parse;

[[nodiscard]]
int ps_next(ps_parse *p, ps_ast **ast);
ps_parse ps_create(const char *src, size_t src_n, ps_opt opts);
void ps_destroy(ps_parse *p);

#endif
