#include <string.h> /* include before libgen.h! */
#include <libgen.h>

#undef basename

#include "complete.h" // IWYU pragma: keep
#include "state.h" // IWYU pragma: keep
#include "ast.h"
#include "glob.h"
#include "linc/xsys.h"
#include "utils.h"
#include "visitors.h"

typedef struct {
    size_t curs;
    ps_word *word;
} comp_visitor_ctx;

[[maybe_unused]]
static void escape_spaces(linc_string *str) {
    linc_string out = LINC_STRING_INIT;

    for (char *c = str->cstr; *c != '\0'; ++c) {
        if (*c == ' ') {
            if (c == str->cstr || c[-1] != '\\') {
                linc_string_append(&out, "\\ ");
            } else {
                linc_string_append(&out, " ");
            }
        } else
            linc_string_append_n(&out, c, 1);
    }

    linc_string_free(str);
    *str = out;
}

static ast_directive comp_find_word(ast_node_info *ninfo, ast_visitor *v) {
    comp_visitor_ctx *ctx = v->user;
    ast_span *span = &ninfo->span;

    if (ctx->curs < span->i || ctx->curs > span->i + span->n)
        return AST_SKIP;

    if (ninfo->type == AST_NODE_WORD)
        ctx->word = ninfo->node;

    return AST_DESCEND;
}

comp_result in_complete(size_t curs, const char *line, size_t n) {
    da_src_map mapping = {0};
    da_charp matches = {0};
    comp_result result = {0};
    char *expanded = nullptr;
    ps_ast *ast;

    ps_parse p = ps_create(line, n, (ps_opt){.cont_on_err=1,.parse_all=1});
    int rv = ps_next(&p, &ast);
    ps_destroy(&p);

    if (rv != PS_OK)
        return result;

    comp_visitor_ctx ctx = { .curs = curs };
    ast_visitor visitor = { .cb = comp_find_word, .user = &ctx };

    ast_visit(AST_NODE_AST, ast, &visitor);

    if (!ctx.word)
        goto cleanup;

    expanded = try_expand_word(ctx.word, &mapping);

    if (!expanded)
        goto cleanup;

    linc_string glob = LINC_STRING_INIT;
    linc_string_appendf(&glob, "%s*", expanded);
    glob_sys(glob.cstr, &matches);
    linc_string_free(&glob);

    if (matches.size == 0)
        goto cleanup;

    src_map *map = ARRLAST(&mapping);
    char *replace = xstrdup(&matches.data[0][map->tend - map->tstart]);

    result = (comp_result){
        .start = map->send,
        .text = replace,
    };

cleanup:
    free(expanded);
    argv_free_free(&matches);
    ast_unref(ast);

    return result;
}
