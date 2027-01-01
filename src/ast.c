#include <assert.h>

#include "ast.h"
#include "linc/xsys.h"
#include "arena.h"
#include "lexer.h"

/*************** Reference counting ***************/

static ast_source src_nd = {
    .next = &src_nd,
    .prev = &src_nd
};

ast_source *ast_src_create(const char *s, size_t n) {
    ast_source *src = xcalloc(1, sizeof(ast_source));

    src->data = xstrndup(s, n);
    src->data_n = n;
    src->l = lx_create(src->data, src->data_n);

    for (size_t i = 0; i < n; ++i)
        if (s[i] == '\n')
            ++src->nl_cnt;

    src->refs = 1;
    src->prev = src_nd.prev;
    src->next = &src_nd;

    src_nd.prev->next = src;
    src_nd.prev = src;

    return src;
}

void ast_src_ref(ast_source *source) {
    assert(source && source->refs > 0);
    assert(source != &src_nd);
    ++source->refs;
}

void ast_src_unref(ast_source *source) {
    assert(source && source->refs > 0);

    if (--source->refs == 0) {
        source->prev->next = source->next;
        source->next->prev = source->prev;

        free(source->data);
        free(source);
    }
}

static ps_ast ast_nd = {
    .next = &ast_nd,
    .prev = &ast_nd
};

void ast_ref(ps_ast *ast) {
    assert(ast && ast->refs > 0);
    assert(ast != &ast_nd);
    ++ast->refs;
}

ps_ast *ast_create(ast_source *source) {
    ps_ast *ast = xcalloc(1, sizeof(ps_ast));
    linc_allo allo = ARENA_ALLO;

    ast->allo = allo;
    ast->chains.allo = allo;

    ast->refs = 1;
    ast->prev = ast_nd.prev;
    ast->next = &ast_nd;

    ast_nd.prev->next = ast;
    ast_nd.prev = ast;

    ast_src_ref(source);
    ast->source = source;

    return ast;
}

void ast_unref(ps_ast *ast) {
    assert(ast && ast->refs > 0);

    if (--ast->refs == 0) {
        ast->prev->next = ast->next;
        ast->next->prev = ast->prev;

        ast_src_unref(ast->source);
        arena_destroy(ast->allo.ctx);
        free(ast);
    }
}

/*************** Node visitor ***************/

#define AST_DEC(_name) \
    static bool ast_accept_##_name(ps_##_name *_name, ast_visitor *v, \
            [[maybe_unused]] ast_node_ctx ctx);

#define AST_DEF(_name, _node) \
    static bool ast_accept_##_name##_impl(ps_##_name *_name, ast_visitor *v); \
    \
    static bool ast_accept_##_name(ps_##_name *_name, ast_visitor *v, \
            [[maybe_unused]] ast_node_ctx ctx) { \
        ast_node_info ninfo = { \
            .span = (_name)->span, \
            .type = AST_NODE_##_node, \
            .ctx = ctx, \
            .node = _name, \
        }; \
        \
        ast_directive direct = v->cb(&ninfo, v); \
        \
        switch (direct) { \
        case AST_SKIP:    return true; \
        case AST_STOP:    return false; \
        case AST_DESCEND: break; \
        } \
        \
        return ast_accept_##_name##_impl(_name, v); \
    } \
    \
    static bool ast_accept_##_name##_impl(ps_##_name *_name, ast_visitor *v)

#define ACCEPT(_name, _arg, ...) \
    ast_accept_##_name( \
        _arg, \
        v, \
        (ast_node_ctx){ \
            __VA_OPT__(__VA_ARGS__) \
        } \
    )

#define ACCEPT_EACH(_name, _arg, ...) \
    ({ \
        bool accept_result = true; \
        for (size_t i = 0; i < (_arg)->size; ++i) { \
            if (!ACCEPT(_name, &(_arg)->data[i] __VA_OPT__(,__VA_ARGS__))) { \
                accept_result = false; \
                break; \
            } \
        } \
        accept_result; \
    })

AST_DEC(ast);

AST_DEF(home, HOME) {
    (void)home, (void)v;
    return true;
}
AST_DEF(var, VAR) {
    (void)var, (void)v;
    return true;
}
AST_DEF(esc, ESCAPE) {
    (void)esc, (void)v;
    return true;
}
AST_DEF(procsub, PROCSUB) {
    return ACCEPT(ast, &procsub->body);
}
AST_DEF(cmdsub, CMDSUB) {
    return ACCEPT(ast, &cmdsub->body);
}
AST_DEF(text, TEXT) {
    (void)text, (void)v;
    return true;
}

AST_DEF(part, PART) {
    ast_node_ctx ctx =
        (part->quote == PS_Q_SINGLE) ? AST_CTX_SGLQ :
        (part->quote == PS_Q_DOUBLE) ? AST_CTX_DBLQ  : AST_CTX_NONE;

    for (size_t i = 0; i < part->atoms.size; ++i) {
        ps_atom *atom = &part->atoms.data[i];

        switch (atom->type) {
        case PS_ATOM_TEXT:
            if (!ACCEPT(text, &atom->text, ctx))
                return false;
            break;
        case PS_ATOM_CMDSUB:
            if (!ACCEPT(cmdsub, &atom->cmdsub, ctx))
                return false;
            break;
        case PS_ATOM_PROCSUB:
            if (!ACCEPT(procsub, &atom->procsub, ctx))
                return false;
            break;
        case PS_ATOM_ESCAPE:
            if (!ACCEPT(esc, &atom->esc, ctx))
                return false;
            break;
        case PS_ATOM_VAR:
            if (!ACCEPT(var, &atom->var, ctx))
                return false;
            break;
        case PS_ATOM_HOME:
            if (!ACCEPT(home, &atom->home, ctx))
                return false;
            break;
        default:
            assert(false && "unexpected atom type");
        }
    }

    return true;
}

AST_DEF(word, WORD) {
    return ACCEPT_EACH(part, &word->parts);
}

/* CMDS */
AST_DEF(case_st, CASE) {
    if (!ACCEPT_EACH(word, &case_st->patterns, AST_CTX_CASE_PATTERN))
        return false;

    return ACCEPT(ast, &case_st->body);
}

AST_DEF(switch_st, SWITCH) {
    if (!ACCEPT(word, &switch_st->expr, AST_CTX_SWITCH_EXPR))
        return false;

    return ACCEPT_EACH(case_st, &switch_st->cases);
}

AST_DEF(func, FUNC) {
    if (!ACCEPT(text, &func->name))
        return false;

    return ACCEPT(ast, &func->body);
}

AST_DEF(for_st, FOR) {
    if (!ACCEPT(text, &for_st->ind))
        return false;
    if (!ACCEPT_EACH(word, &for_st->vals, AST_CTX_FOR_VAL))
        return false;

    return ACCEPT(ast, &for_st->body);
}

AST_DEF(while_st, WHILE) {
    if (!ACCEPT(ast, &while_st->cond))
        return false;
    if (!ACCEPT(ast, &while_st->body))
        return false;

    return true;
}

AST_DEF(if_part, IF_PART) {
    if (if_part->has_cond && !ACCEPT(ast, &if_part->cond))
        return false;
    if (!ACCEPT(ast, &if_part->body))
        return false;

    return true;
}

AST_DEF(if_st, IF) {
    return ACCEPT_EACH(if_part, &if_st->parts);
}

AST_DEF(bgroup, BGROUP) {
    return ACCEPT(ast, &bgroup->body);
}

AST_DEF(subsh, SUBSH) {
    return ACCEPT(ast, &subsh->body);
}

AST_DEF(simple, SIMPLE) {
    for (size_t i = 0; i < simple->words.size; ++i) {
        if (i == 0) {
            if (!ACCEPT(word, &simple->words.data[i], AST_CTX_NAME))
                return false;
        } else {
            if (!ACCEPT(word, &simple->words.data[i], AST_CTX_ARG))
                return false;
        }
    }

    return true;
}

AST_DEF(hdoc, HDOC) {
    return ACCEPT(word, &hdoc->delim, AST_CTX_HDOC_DELIM);
}

AST_DEF(redir, REDIR) {
    return (redir->is_hdoc && redir->hdoc)
        ? ACCEPT(hdoc, redir->hdoc)
        : ACCEPT(word, &redir->target, AST_CTX_TARGET);
}

AST_DEF(cmd, CMD) {
    if (!ACCEPT_EACH(redir, &cmd->redirs))
        return false;

    switch (cmd->kind) {
    case PS_CMD_SIMPLE:
        return ACCEPT(simple, &cmd->simple);
    case PS_CMD_SUBSH:
        return ACCEPT(subsh, &cmd->subsh);
    case PS_CMD_BGROUP:
        return ACCEPT(bgroup, &cmd->bgroup);
    case PS_CMD_IF:
        return ACCEPT(if_st, &cmd->if_st);
    case PS_CMD_WHILE:
        return ACCEPT(while_st, &cmd->while_st);
    case PS_CMD_FOR:
        return ACCEPT(for_st, &cmd->for_st);
    case PS_CMD_FUNC:
        return ACCEPT(func, &cmd->func);
    case PS_CMD_SWITCH:
        return ACCEPT(switch_st, &cmd->switch_st);
    default:
        assert(false && "unexpected command type");
    }
}

AST_DEF(pline, PLINE) {
    return ACCEPT_EACH(cmd, &pline->cmds);
}

AST_DEF(andor, ANDOR) {
    return ACCEPT(pline, &andor->pline);
}

AST_DEF(chain, CHAIN) {
    return ACCEPT_EACH(andor, &chain->andors);
}

AST_DEF(ast, AST) {
    return ACCEPT_EACH(chain, &ast->chains);
}

void ast_visit(ast_node_type type, void *node, ast_visitor *v) {
    switch (type) {
    case AST_NODE_TEXT:    ACCEPT(text, node);      return;
    case AST_NODE_VAR:     ACCEPT(var, node);       return;
    case AST_NODE_HOME:    ACCEPT(home, node);      return;
    case AST_NODE_ESCAPE:  ACCEPT(esc, node);       return;
    case AST_NODE_CMDSUB:  ACCEPT(cmdsub, node);    return;
    case AST_NODE_PROCSUB: ACCEPT(procsub, node);   return;
    case AST_NODE_PART:    ACCEPT(part, node);      return;
    case AST_NODE_WORD:    ACCEPT(word, node);      return;
    case AST_NODE_HDOC:    ACCEPT(hdoc, node);      return;
    case AST_NODE_REDIR:   ACCEPT(redir, node);     return;
    case AST_NODE_BGROUP:  ACCEPT(bgroup, node);    return;
    case AST_NODE_SUBSH:   ACCEPT(subsh, node);     return;
    case AST_NODE_IF_PART: ACCEPT(if_part, node);   return;
    case AST_NODE_IF:      ACCEPT(if_st, node);     return;
    case AST_NODE_FOR:     ACCEPT(for_st, node);    return;
    case AST_NODE_SWITCH:  ACCEPT(switch_st, node); return;
    case AST_NODE_CASE:    ACCEPT(case_st, node);   return;
    case AST_NODE_WHILE:   ACCEPT(while_st, node);  return;
    case AST_NODE_FUNC:    ACCEPT(func, node);      return;
    case AST_NODE_SIMPLE:  ACCEPT(simple, node);    return;
    case AST_NODE_CMD:     ACCEPT(cmd, node);       return;
    case AST_NODE_PLINE:   ACCEPT(pline, node);     return;
    case AST_NODE_ANDOR:   ACCEPT(andor, node);     return;
    case AST_NODE_CHAIN:   ACCEPT(chain, node);     return;
    case AST_NODE_AST:     ACCEPT(ast, node);       return;
    default:
        assert(false && "bad node type");
    }
}
