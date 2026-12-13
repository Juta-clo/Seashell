#ifndef PARSER_H
#define PARSER_H

#include <stddef.h>

#include "ast.h"
#include "lexer.h"

#define PS_OK    0
#define PS_NONE  1
#define PS_ERROR -1

typedef struct {
    bool print_err;
    bool alias;
    bool cont_on_err;
    bool parse_all;
    bool interactive;
    const char *file;
} ps_opt;

typedef struct {
    ps_opt opts;
    linc_allo allo;
    da_tok err_toks;
    ps_ast *ast;
    int line_n;
    lx_lex l;
    lx_tok tok;
    size_t last_tok_i;
    bool need_tok;
} ps_parse;

void ps_free(ps_parse *p);
int ps_init(ps_parse *p, const char *src, size_t n, ps_opt opts);
int ps_next(ps_parse *scan, ps_ast **ast);

#endif
