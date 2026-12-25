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
typedef char *(ps_hdoc_cb)(const char *delim, size_t delim_n);
typedef void (ps_err_cb)(const char *msg, size_t src_n);

typedef struct {
    bool print_err;
    bool cont_on_err;
    bool parse_all;
    bool interactive;
    const char *file;
    map_t *aliases;
    ps_hdoc_cb *hdoc_cb;
    ps_err_cb *err_cb;
} ps_opt;

typedef struct {
    ps_opt opts;
    lx_tok tok;
    lx_tok last_tok;
    bool in_nested_src;
    da_hdocp pend_hdocs;
    ps_ast *ast;
    lx_lex l;
} ps_parse;

ps_parse ps_create(const char *src, size_t n, ps_opt opts);
[[nodiscard]] int ps_next(ps_parse *scan, ps_ast **ast);

#endif
