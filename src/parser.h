#ifndef PARSER_H
#define PARSER_H

#include <stddef.h>

#include "ast.h"
#include "lexer.h"
#include "map.h"

#define PS_ERROR -1
#define PS_OK    0
#define PS_NONE  1

LINC_ARRAY_TYPE(da_redirp, ps_redir *);

typedef enum {
    PS_TRACE_ERROR,
    PS_TRACE_ADVANCE,
    PS_TRACE_RECOVER,
    PS_TRACE_ENTER,
    PS_TRACE_EXIT,
} ps_trace_type;

typedef struct {
    ps_trace_type type;
    lx_tok tok;
    lx_mode mode;
    const char *enter;
} ps_trace_ctx;

typedef char *(ps_input_cb)(const char *construct, size_t n);
typedef void (ps_err_cb)(const char *msg, size_t src_n);
typedef void (ps_trace_cb)(ps_trace_ctx *ctx);

typedef struct {
    bool print_err;
    bool cont_on_err;
    bool parse_all;
    bool interactive;
    const char *file;
    map_t *aliases;
    ps_input_cb *input_cb;
    ps_err_cb *err_cb;
    ps_trace_cb *trace_cb;
} ps_opt;

typedef struct {
    ps_opt opts;
    ps_ast *ast;
    lx_lex l;
    lx_tok tok;
    lx_tok last_tok;
    da_hdocp pend_hdocs;
    bool in_nested_src;
    bool recovering;
} ps_parse;

ps_parse ps_create(const char *src, size_t n, ps_opt opts);
[[nodiscard]] int ps_next(ps_parse *scan, ps_ast **ast);

#endif
