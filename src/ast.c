#include <assert.h>

#include "ast.h"
#include "linc/string.h"
#include "linc/xsys.h"
#include "arena.h"
#include "lexer.h"

/*************** Reference counting ***************/

static ps_source src_nd = {
    .next = &src_nd,
    .prev = &src_nd
};

ps_source *ast_src_create(const char *s, size_t n) {
    ps_source *src = xcalloc(1, sizeof(ps_source));

    src->data = xstrndup(s, n);
    src->data_n = n;
    src->l = lx_create(src->data, src->data_n);

    for (size_t i = 0; i < n; ++i)
        if (s[i] == '\n')
            ++src->line_n;

    src->refs = 1;
    src->prev = src_nd.prev;
    src->next = &src_nd;

    src_nd.prev->next = src;
    src_nd.prev = src;

    return src;
}

void ast_src_ref(ps_source *source) {
    assert(source && source->refs > 0);
    assert(source != &src_nd);
    ++source->refs;
}

void ast_src_unref(ps_source *source) {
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

ps_ast *ast_create(ps_source *source) {
    ps_ast *ast = xcalloc(1, sizeof(ps_ast));
    linc_allo allo = ARENA_ALLO;

    ast->allo = allo;
    ast->chains.allo = allo;
    ast->sources.allo = allo;
    ast->lstack.allo = allo;
    ast->toks.allo = allo;

    ast->refs = 1;
    ast->prev = ast_nd.prev;
    ast->next = &ast_nd;

    ast_nd.prev->next = ast;
    ast_nd.prev = ast;

    ast_src_ref(source);
    *linc_array_push(&ast->sources) = source;

    return ast;
}

void ast_release(ps_ast *ast) {
    assert(ast && ast->refs > 0);

    if (--ast->refs == 0) {
        ast->prev->next = ast->next;
        ast->next->prev = ast->prev;

        for (size_t i = 0; i < ast->sources.size; ++i)
            ast_src_unref(ast->sources.data[i]);

        arena_destroy(ast->allo.ctx);
        free(ast);
    }
}

/*************** Cursor context ***************/

// static ps_chain *ind_chain(int curs, ps_ast *ast) {
//     for (size_t i = ast->chains.size; i > 0; --i) {
//         ps_chain *chain = &ast->chains.data[i - 1];
//         if (curs >= chain->i)
//             return chain;
//     }
//
//     return nullptr;
// }
//
// static ps_andor *ind_andor(int curs, ps_chain *chain) {
//     for (size_t i = chain->andors.size; i > 0; --i) {
//         ps_andor *andor = &chain->andors.data[i - 1];
//         if (curs >= andor->i)
//             return andor;
//     }
//
//     return nullptr;
// }
//
// static ps_cmd *ind_cmd(int curs, ps_andor *andor) {
//     for (size_t i = andor->pline.cmds.size; i > 0; --i) {
//         ps_cmd *cmd = &andor->pline.cmds.data[i - 1];
//         if (curs >= cmd->i)
//             return cmd;
//     }
//
//     return nullptr;
// }
//
// static bool in_word(int curs, ps_word *word) {
//     if (word->parts.size == 0)
//         return false;
//
//     return (curs >= word->i && curs <= word->i + word->n);
// }
//
// static int ind_redir(int curs, ps_cmd *cmd, ps_word **word) {
//     for (size_t i = 0; i < cmd->redirs.size; ++i) {
//         ps_word *target = &cmd->redirs.data[i].target;
//         if (in_word(curs, target)) {
//             *word = target;
//             return ps_word_redir;
//         }
//         if (curs < target->i)
//             break;
//     }
//
//     *word = nullptr;
//     return ps_word_none;
// }
//
// static int ind_simple(int curs, ps_cmd *cmd, ps_word **word) {
//     for (size_t i = 0; i < cmd->simple.words.size; ++i) {
//         ps_word *arg = &cmd->simple.words.data[i];
//         if (in_word(curs, arg)) {
//             *word = arg;
//             return (i == 0) ? ps_word_name : ps_word_arg;
//         }
//         if (curs < arg->i)
//             break;
//     }
//
//     *word = nullptr;
//     return ps_word_none;
// }
//
// static int ind_if(int curs, ps_cmd *cmd, ps_word **word) {
//     int type;
//
//     for (size_t i = 0; i < cmd->if_st.parts.size; ++i) {
//         ps_if_part *part = &cmd->if_st.parts.data[i];
//
//         if (part->has_cond) {
//             type = ast_ind_word(curs, &part->cond, word);
//             if (type != ps_word_none)
//                 return type;
//         }
//
//         type = ast_ind_word(curs, &part->body, word);
//         if (type != ps_word_none)
//             return type;
//     }
//
//     return ps_word_none;
// }
//
// static int ind_while(int curs, ps_cmd *cmd, ps_word **word) {
//     int type = ast_ind_word(curs, &cmd->while_st.cond, word);
//     if (type != PS_WORD_NONE)
//         return type;
//
//     return ast_ind_word(curs, &cmd->while_st.body, word);
// }
//
// static int ind_for(int curs, ps_cmd *cmd, ps_word **word) {
//     ps_for *for_st = &cmd->for_st;
//
//     if (in_word(curs, &for_st->ind)) {
//         *word = &for_st->ind;
//         return PS_WORD_FOR_IND;
//     }
//
//     for (size_t i = 0; i < for_st->vals.size; ++i) {
//         ps_word *val = &for_st->vals.data[i];
//
//         if (in_word(curs, val)) {
//             *word = val;
//             return PS_WORD_FOR_VAL;
//         }
//     }
//
//     return ast_ind_word(curs, &for_st->body, word);
// }
//
// static int ind_switch(int curs, ps_cmd *cmd, ps_word **word) {
//     if (in_word(curs, &cmd->switch_st.expr)) {
//         *word = &cmd->switch_st.expr;
//         return PS_WORD_SWITCH_EXPR;
//     }
//
//     for (size_t i = 0; i < cmd->switch_st.cases.size; ++i) {
//         ps_case *case_st = &cmd->switch_st.cases.data[i];
//
//         for (size_t i = 0; i < case_st->patterns.size; ++i) {
//             ps_word *pattern = &case_st->patterns.data[i];
//             if (in_word(curs, pattern)) {
//                 *word = pattern;
//                 return PS_WORD_SWITCH_PATTERN;
//             }
//         }
//
//         int type = ast_ind_word(curs, &case_st->body, word);
//         if (type != PS_WORD_NONE)
//             return type;
//     }
//
//     return PS_WORD_NONE;
// }
//
// int ast_ind_word(int curs, ps_ast *ast, ps_word **word) {
//     assert(ast && word);
//
//     *word = nullptr;
//
//     ps_chain *chain = ind_chain(curs, ast);
//     if (!chain)
//         return PS_WORD_NONE;
//
//     ps_andor *andor = ind_andor(curs, chain);
//     if (!andor)
//         return PS_WORD_NONE;
//
//     ps_cmd *cmd = ind_cmd(curs, andor);
//     if (!cmd)
//         return PS_WORD_NONE;
//
//     int type = ind_redir(curs, cmd, word);
//     if (type != PS_WORD_NONE)
//         return type;
//
//     switch (cmd->kind) {
//     case PS_CMD_SIMPLE:
//         return ind_simple(curs, cmd, word);
//     case PS_CMD_SUBSH:
//         return ast_ind_word(curs, &cmd->subsh, word);
//     case PS_CMD_BGROUP:
//         return ast_ind_word(curs, &cmd->bgroup, word);
//     case PS_CMD_IF:
//         return ind_if(curs, cmd, word);
//     case PS_CMD_WHILE:
//         return ind_while(curs, cmd, word);
//     case PS_CMD_FOR:
//         return ind_for(curs, cmd, word);
//     case PS_CMD_FUNC:
//         return ast_ind_word(curs, &cmd->func.body, word);
//     case PS_CMD_SWITCH:
//         return ind_switch(curs, cmd, word);
//     default:
//         assert(false && "unexpected command type");
//     }
// }

/*************** Text representation creation ***************/

static void str_append_free(char *s, linc_string *base) {
    linc_string_append(base, s);
    free(s);
}

char *ast_word_str(ps_word *word) {
    linc_string out = LINC_STRING_INIT;

    for (size_t i = 0; i < word->parts.size; ++i) {
        ps_part *part = &word->parts.data[i];
        linc_string_append_n(&out, part->start, SPANLEN(part));
    }

    char *word_str = xstrdup(out.cstr);
    linc_string_free(&out);
    return word_str;
}

char *ast_redir_str(ps_redir *redir) {
    linc_string out = LINC_STRING_INIT;
    char *rdr_op =
        (redir->is_hdoc) ? "<<" :
        (redir->rdr_in)  ? "<"  :
        (redir->append)  ? ">>" :
        (redir->no_clob) ? ">?" :
        (redir->in_out)  ? "<>" :
                           ">";

    if (redir->fd_dup) {
        linc_string_appendf(
            &out, "%d%s&",
            redir->io_num, rdr_op
        );
    } else {
        if ((redir->io_num != 0 && redir->rdr_in) ||
            (redir->io_num != 1 && !redir->rdr_in))
            linc_string_appendf(&out, "%d", redir->io_num);

        linc_string_appendf(&out, "%s ", rdr_op);
    }

    if (redir->is_hdoc) {
        str_append_free(xstrdup("..."), &out);
        str_append_free(ast_word_str(&redir->hdoc->delim), &out);
    } else {
        str_append_free(ast_word_str(&redir->target), &out);
    }

    char *redir_str = xstrdup(out.cstr);
    linc_string_free(&out);
    return redir_str;
}

char *make_case_str(ps_case *case_st) {
    linc_string out = LINC_STRING_INIT;

    linc_string_append(&out, "case ");

    for (size_t i = 0; i < case_st->patterns.size; ++i) {
        str_append_free(ast_word_str(&case_st->patterns.data[i]), &out);

        if (i != case_st->patterns.size - 1)
            linc_string_append(&out, " ");
    }

    linc_string_append(&out, "; ");
    str_append_free(ast_ast_str(&case_st->body), &out);
    linc_string_append(&out, ";");

    char *case_str = xstrdup(out.cstr);
    linc_string_free(&out);
    return case_str;
}

char *ast_cmd_str(ps_cmd *cmd) {
    linc_string out = LINC_STRING_INIT;

    if (cmd->kind == PS_CMD_SUBSH) {
        char *ast_str = ast_ast_str(&cmd->subsh);
        linc_string_appendf(&out, "(%s)", ast_str);
        free(ast_str);
    } else if (cmd->kind == PS_CMD_BGROUP) {
        char *ast_str = ast_ast_str(&cmd->bgroup);
        linc_string_appendf(&out, "{ %s }", ast_str);
        free(ast_str);
    } else if (cmd->kind == PS_CMD_IF) {
        for (size_t i = 0; i < cmd->if_st.parts.size; ++i) {
            ps_if_part *part = &cmd->if_st.parts.data[i];

            if (i != 0)
                linc_string_append(&out, "else ");

            if (part->has_cond) {
                char *cond_str = ast_ast_str(&part->cond);
                linc_string_appendf(&out, "if %s ", cond_str);
                free(cond_str);
            }

            char *body_str = ast_ast_str(&part->body);
            linc_string_appendf(&out, "{ %s }",  body_str);
            free(body_str);
        }
    } else if (cmd->kind == PS_CMD_WHILE) {
        char *cond_str = ast_ast_str(&cmd->while_st.cond);
        char *body_str = ast_ast_str(&cmd->while_st.body);
        linc_string_appendf(&out, "while %s { %s }", cond_str, body_str);
        free(cond_str);
        free(body_str);
    } else if (cmd->kind == PS_CMD_FOR) {
        char *ind_str = ast_word_str(&cmd->for_st.ind);
        linc_string_appendf(&out, "for %s in ", ind_str);
        free(ind_str);

        for (size_t i = 0; i < cmd->for_st.vals.size; ++i) {
            char *val_str = ast_word_str(&cmd->for_st.vals.data[i]);
            linc_string_appendf(&out, "%s ", val_str);
            free(val_str);
        }

        char *body_str = ast_ast_str(&cmd->for_st.body);
        linc_string_appendf(&out, "{ %s }", body_str);
        free(body_str);
    } else if (cmd->kind == PS_CMD_SIMPLE) {
        for (size_t word_i = 0; word_i < cmd->simple.words.size; ++word_i) {
            ps_word *word = &cmd->simple.words.data[word_i];

            str_append_free(ast_word_str(word), &out);

            if (word_i != cmd->simple.words.size - 1)
                linc_string_append(&out, " ");
        }
    } else if (cmd->kind == PS_CMD_FUNC) {
        char *ast_str = ast_ast_str(&cmd->func.body);
        linc_string_appendf(&out, "%s() { %s }", cmd->func.name, ast_str);
        free(ast_str);
    } else if (cmd->kind == PS_CMD_SWITCH) {
        char *word_str = ast_word_str(&cmd->switch_st.expr);
        linc_string_appendf(&out, "switch %s { ", word_str);
        free(word_str);

        for (size_t i = 0; i < cmd->switch_st.cases.size; ++i) {
            char *case_str = make_case_str(&cmd->switch_st.cases.data[i]);
            linc_string_appendf(&out, "%s", case_str);
            free(case_str);
        }

        linc_string_append(&out, " }");
    } else {
        assert(false && "unexpected command type");
    }

    for (size_t redir_i = 0; redir_i < cmd->redirs.size; ++redir_i) {
        ps_redir *redir = &cmd->redirs.data[redir_i];

        linc_string_append(&out, " ");
        str_append_free(ast_redir_str(redir), &out);
    }

    char *cmd_str = xstrdup(out.cstr);
    linc_string_free(&out);
    return cmd_str;
}

char *ast_pline_str(ps_pline *pline) {
    linc_string out = LINC_STRING_INIT;

    if (pline->negated)
        linc_string_append(&out, "! ");

    for (size_t cmd_i = 0; cmd_i < pline->cmds.size; ++cmd_i) {
        ps_cmd *cmd = &pline->cmds.data[cmd_i];

        str_append_free(ast_cmd_str(cmd), &out);

        if (cmd_i != pline->cmds.size - 1)
            linc_string_append(&out, " | ");
    }

    char *pline_str = xstrdup(out.cstr);
    linc_string_free(&out);
    return pline_str;
}

char *ast_chain_str(ps_chain *chain) {
    assert(chain && chain->andors.size > 0);

    linc_string out = LINC_STRING_INIT;

    for (size_t andor_i = 0; andor_i < chain->andors.size; ++andor_i) {
        ps_andor *andor = &chain->andors.data[andor_i];

        if (andor->op == PS_AND_IF) {
            linc_string_append(&out, " && ");
        } else if (andor->op == PS_OR_IF) {
            linc_string_append(&out, " || ");
        }

        str_append_free(ast_pline_str(&andor->pline), &out);
    }

    if (chain->bg)
        linc_string_append(&out, " &");

    char *ast_str = xstrdup(out.cstr);
    linc_string_free(&out);
    return ast_str;
}

char *ast_ast_str(ps_ast *ast) {
    linc_string out = LINC_STRING_INIT;

    for (size_t i = 0; i < ast->chains.size; ++i) {
        ps_chain *chain = &ast->chains.data[i];
        str_append_free(ast_chain_str(chain), &out);

        if (i != ast->chains.size - 1)
            linc_string_append(&out, "; ");
    }

    char *ast_str = xstrdup(out.cstr);
    linc_string_free(&out);
    return ast_str;
}

/*************** Node visitor ***************/

/*
REQUIREMENTS
- When parsing a part: how many parts in the enclosing word?
- Return a traversal directive. When highlighting a word, we just highlight
  the entire thing red when its not a command. So no need to highlight every
  sub construct.

*/

void ast_visitor(ps_ast *ast, ast_node_cb *cb, void *ctx) {
    for (size_t i = 0; i < ast->toks.size; ++i) {
        ps_tok_info *tok = &ast->toks.data[i];
        ast_node_info node = {
            .tok_kind = tok->tok.kind,
            .i = tok->tok.i,
            .n = tok->tok.n,
            .err_tok = tok->err_tok,
            .mode = tok->mode,
            .word_type = PS_WORD_NONE,
            .tok_spec = LX_SP_NONE,
        };

        if (TOKIN(tok->tok.kind, LX_TOK_DBLQ, LX_TOK_SGLQ, LX_TOK_TEXT))
            node.tok_spec = lx_get_spec(tok->tok.start, SPANLEN(&tok->tok));

        cb(node, ctx);
    }
}
