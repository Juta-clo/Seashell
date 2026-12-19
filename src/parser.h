#ifndef PARSER_H
#define PARSER_H

#include <stddef.h>

#include "ast.h"
#include "lexer.h"
#include "map.h"

#define PS_OK    0
#define PS_NONE  1
#define PS_ERROR -1

typedef struct {
    bool print_err;
    bool cont_on_err;
    bool parse_all;
    bool interactive;
    bool save_toks;
    const char *file;
    map_t *aliases;
} ps_opt;

typedef struct {
    lx_lex l;
    size_t last_tok_end;
} ps_src;

LINC_ARRAY_TYPE(da_src, ps_src);

typedef struct {
    ps_opt opts;
    linc_allo allo;
    da_tok err_toks;
    ps_ast *ast;
    int line_n;
    da_src srcs;
    lx_tok tok;
    bool need_tok;
    bool in_nested_src;
    da_tok toks;
} ps_parse;

void ps_free(ps_parse *p);
void ps_init(ps_parse *p, const char *src, size_t n, ps_opt opts);
[[nodiscard]] int ps_next(ps_parse *scan, ps_ast **ast);

#endif
