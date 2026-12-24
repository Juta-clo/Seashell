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
    const char *file;
    map_t *aliases;
} ps_opt;

typedef struct {
    ps_opt opts;
    int line_n;
    lx_tok tok;
    lx_tok last_tok;
    bool need_tok;
    bool in_nested_src;
    ps_ast *ast;
    lx_lex l;
} ps_parse;

ps_parse ps_create(const char *src, size_t n, ps_opt opts);
[[nodiscard]] int ps_next(ps_parse *scan, ps_ast **ast);

#endif
