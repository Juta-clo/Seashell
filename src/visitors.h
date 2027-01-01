#ifndef VISITORS_H
#define VISITORS_H

#include "ast.h"

typedef struct {
    const char *start;
    size_t n;
} vs_str_span;

typedef struct {
    size_t sstart, send;
    size_t tstart, tend;
} src_map;
LINC_ARRAY_TYPE(da_src_map, src_map);

char *try_expand_word(ps_word *word, da_src_map *map);
vs_str_span vs_str_builder(ast_node_type type, void *node);

#endif
