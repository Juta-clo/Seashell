#include "visitors.h"
#include "ast.h"
#include "state.h"
#include "variable.h"

/**************** HELPERS *****************/

#define APPEND(_str, _n) \
    do { \
        m->sstart = span->i; \
        m->send = span->i + span->n; \
        \
        m->tstart = out.len; \
        linc_string_append_n(&out, _str, _n); \
        m->tend = out.len; \
    } while (false)

char *try_expand_word(ps_word *word, da_src_map *map) {
    linc_string out = LINC_STRING_INIT;
    linc_string_reserve(&out, 1);

    da_src_map mapping = {0};
    ast_span *span;

    for (size_t i = 0; i < word->parts.size; ++i) {
        ps_part *part = &word->parts.data[i];

        for (size_t i = 0; i < part->atoms.size; ++i) {
            ps_atom *atom = &part->atoms.data[i];

            src_map *m = linc_array_push(&mapping);
            *m = (src_map){0};

            switch (atom->type) {
            case PS_ATOM_TEXT:
                span = &atom->text.span;
                APPEND(span->start, span->n);
                break;
            case PS_ATOM_ESCAPE:
                span = &atom->esc.span;
                APPEND(&span->start[1], span->n - 1);
                break;
            case PS_ATOM_VAR:
            case PS_ATOM_HOME:
                span = (atom->type == PS_ATOM_VAR)
                    ? &atom->var.span
                    : &atom->home.span;

                sh_var *var = var_lookup_n(&env.vars,
                    (atom->type == PS_ATOM_HOME) ? "HOME" : &atom->var.span.start[1],
                    (atom->type == PS_ATOM_HOME) ? 4      : span->n - 1);

                if (var) {
                    APPEND(var->value, strlen(var->value));
                } else {
                    APPEND("", 0);
                }
                break;
            case PS_ATOM_CMDSUB:
            case PS_ATOM_PROCSUB:
                linc_string_free(&out);
                linc_array_free(&mapping);
                return nullptr;
            }
        }
    }

    if (map)
        *map = mapping;
    else
        linc_array_free(&mapping);

    return out.cstr;
}

static ast_directive str_builder(ast_node_info *ninfo, ast_visitor *v) {
    vs_str_span *ctx = v->user;

    *ctx = (vs_str_span){
        .start = ninfo->span.start,
        .n = ninfo->span.n,
    };

    return AST_STOP;
}

vs_str_span vs_str_builder(ast_node_type type, void *node) {
    vs_str_span out = {0};

    ast_visit(type, node, &(ast_visitor){
        .cb = str_builder,
        .user = &out,
    });

    return out;
}

/*********** AST RUNTIME VALIDATION ****************/

/*
static ast_directive rt_val(ast_node_info *ninfo, ast_visitor *v) {
    bool *status = v->user;

    switch (ninfo->type) {
    case AST_NODE_WORD:
        if (ninfo->ctx == AST_CTX_NAME) {
            char *text = try_expand_word(ninfo->node);

            if (text && !is_name(text)) {
                var_status_update(EXIT_FAILURE);
                err_msg("command not found: %s", text);
                *status = false;
                free(text);
                return AST_STOP;
            }

            free(text);
        }
        break;
    default:
        break;
    }

    return AST_DESCEND;
}

bool vs_rt_val(ast_node_type type, void *node) {
    bool status = true;

    ast_visit(type, node, &(ast_visitor){
        .cb = rt_val,
        .user = &status,
    });

    return status;
}
*/
