#include <assert.h>

#include "linc/string.h"
#include "linc/xsys.h"
#include "arena.h"
#include "ast.h"

static ps_ast ast_nd = {
    .next = &ast_nd,
    .prev = &ast_nd
};

void ast_ref(ps_ast *ast) {
    assert(ast && ast->refs > 0);
    assert(ast != &ast_nd);

    ++ast->refs;
}

ps_ast *ast_create(void) {
    ps_ast *ast = xcalloc(1, sizeof(ps_ast));

    linc_allo allo = ARENA_ALLO;

    ast->allo = allo;
    ast->chains.allo = allo;

    ast->refs = 1;
    ast->prev = ast_nd.prev;
    ast->next = &ast_nd;

    ast_nd.prev->next = ast;
    ast_nd.prev = ast;

    return ast;
}

void ast_release(ps_ast *ast) {
    assert(ast && ast->refs > 0);

    if (--ast->refs == 0) {
        ast->prev->next = ast->next;
        ast->next->prev = ast->prev;

        arena_destroy(ast->allo.ctx);
        free(ast);
    }
}

static bool in_chain(int ind, ps_ast *ast, ps_info *info) {
    for (size_t i = 0; i < ast->chains.size; ++i) {
        ps_chain *chain = &ast->chains.data[i];

        if (ind < chain->i || ind > chain->i + chain->n)
            continue;

        info->kinds |= PS_INFO_CHAIN;
        info->chain = chain;

        return true;
    }

    return false;
}

static bool in_andor(int ind, ps_chain *chain, ps_info *info) {
    for (size_t i = 0; i < chain->andors.size; ++i) {
        ps_andor *andor = &chain->andors.data[i];

        if (ind < andor->i || ind > andor->i + andor->n)
            continue;

        if (andor->op == PS_AND_IF) {
            info->kinds |= PS_INFO_AND_IF;
        } else if (andor->op == PS_OR_IF) {
            info->kinds |= PS_INFO_OR_IF;
        } else {
            info->kinds |= PS_INFO_NO_IF;
        }

        info->andor = andor;

        return true;
    }

    return false;
}

static bool in_cmd(int ind, ps_andor *andor, ps_info *info) {
    for (size_t i = 0; i < andor->pline.cmds.size; ++i) {
        ps_cmd *cmd = &andor->pline.cmds.data[i];

        if (ind < cmd->i || ind > cmd->i + cmd->n)
            continue;

        info->kinds |= PS_INFO_CMD;
        info->cmd = cmd;

        return true;
    }

    return false;
}

static bool in_segment(int ind, ps_word *word, ps_info *info);

static bool in_word(int ind, ps_word *word, ps_info *info) {
    if (ind < word->i || ind > word->i + word->n)
        return false;

    if (word->segments.size == 0)
        return false;

    info->word = word;

    in_segment(ind, word, info);

    return true;
}

static bool in_redir(int ind, ps_cmd *cmd, ps_info *info) {
    for (size_t i = 0; i < cmd->redirs.size; ++i) {
        ps_redir *redir = &cmd->redirs.data[i];
        ps_word *target = &cmd->redirs.data[i].target;

        if (target->segments.size == 0)
            continue;

        if (ind < target->i || ind > target->i + target->n)
            continue;

        info->kinds |= PS_INFO_REDIR;
        info->redir = redir;
        info->word = target;

        return true;
    }

    return false;
}

static bool in_segment(int ind, ps_word *word, ps_info *info) {
    for (size_t i = 0; i < word->segments.size; ++i) {
        ps_segment *seg = &word->segments.data[i];

        if (ind < seg->i || ind > seg->i + seg->n)
            continue;

        info->kinds |= PS_INFO_SEG;
        info->seg = seg;

        return true;
    }

    return false;
}

static void in_for(int ind, ps_for *for_st, ps_info *info) {
    if (in_word(ind, &for_st->ind, info))
        return;

    for (size_t i = 0; i < for_st->vals.size; ++i)
        if (in_word(ind, &for_st->vals.data[i], info))
            return;

    ast_get_info(ind, &for_st->body, info);
}

static void in_switch(int ind, ps_switch *switch_st, ps_info *info) {
    if (in_word(ind, &switch_st->expr, info))
        return;

    ps_switch *switch_og = switch_st;

    for (size_t i = 0; i < switch_og->cases.size; ++i) {
        ps_case *case_st = &switch_og->cases.data[i];

        for (size_t i = 0; i < case_st->patterns.size; ++i) {
            ps_word *pattern = &case_st->patterns.data[i];

            if (in_word(ind, pattern, info))
                return;
        }

        ast_get_info(ind, &case_st->body, info);
        if (info->kinds != 0)
            return;
    }
}

static void in_simple(int ind, ps_simple *simple, ps_info *info) {
    for (size_t i = 0; i < simple->words.size; ++i) {
        if (in_word(ind, &simple->words.data[i], info)) {
            if (i == 0) {
                info->kinds |= PS_INFO_NAME;
            } else {
                info->kinds |= PS_INFO_ARG;
            }

            return;
        }
    }
}

void ast_get_info(int ind, ps_ast *ast, ps_info *info) {
    assert(ast && ind >= 0 && info);

    info->ast = ast;
    info->kinds = 0;

    if (ast->chains.size == 0) {
        info->kinds |= PS_INFO_EMPTY;
        return;
    }

    if (in_chain(ind, ast, info)) {
        if (in_andor(ind, info->chain, info)) {
            if (in_cmd(ind, info->andor, info)) {
                if (in_redir(ind, info->cmd, info)) {
                    in_segment(ind, &info->redir->target, info);
                } else if (info->cmd->kind == PS_CMD_SUBSH) {
                    ast_get_info(ind, &info->cmd->subsh, info);
                } else if (info->cmd->kind == PS_CMD_BGROUP) {
                    ast_get_info(ind, &info->cmd->bgroup, info);
                } else if (info->cmd->kind == PS_CMD_IF) {
                    ps_if *if_st = &info->cmd->if_st;

                    for (size_t i = 0; i < if_st->parts.size; ++i) {
                        ps_if_part *part = &if_st->parts.data[i];

                        if (part->has_cond) {
                            ast_get_info(ind, &part->cond, info);
                            if (info->kinds != 0)
                                break;
                        }

                        ast_get_info(ind, &part->body, info);
                        if (info->kinds != 0)
                            break;
                    }
                } else if (info->cmd->kind == PS_CMD_WHILE) {
                    ast_get_info(ind, &info->cmd->while_st.cond, info);

                    if (info->kinds == 0)
                        ast_get_info(ind, &info->cmd->while_st.body, info);
                } else if (info->cmd->kind == PS_CMD_FOR) {
                    in_for(ind, &info->cmd->for_st, info);
                } else if (info->cmd->kind == PS_CMD_FUNC) {
                    ast_get_info(ind, &info->cmd->func.body, info);
                } else if (info->cmd->kind == PS_CMD_SIMPLE) {
                    in_simple(ind, &info->cmd->simple, info);
                } else if (info->cmd->kind == PS_CMD_SWITCH) {
                    in_switch(ind, &info->cmd->switch_st, info);
                } else {
                    assert(false && "unexpected command type");
                }
            }
        }
    }
}

static void str_append_free(char *s, linc_string *base) {
    linc_string_append(base, s);
    free(s);
}

char *ast_word_str(ps_word *word) {
    linc_string out = LINC_STRING_INIT;

    for (size_t seg_i = 0; seg_i < word->segments.size; ++seg_i) {
        ps_segment *seg = &word->segments.data[seg_i];

        if (seg->quote == PS_Q_NONE) {
            linc_string_append(&out, seg->raw);
        } else if (seg->quote == PS_Q_DOUBLE) {
            linc_string_appendf(&out, "\"%s\"", seg->raw);
        } else if (seg->quote == PS_Q_SINGLE) {
            linc_string_appendf(&out, "'%s'", seg->raw);
        }
    }

    char *word_str = xstrdup(out.cstr);
    linc_string_free(&out);
    return word_str;
}

char *ast_redir_str(ps_redir *redir) {
    linc_string out = LINC_STRING_INIT;
    char *rdr_op =
        (redir->rdr_in)  ? "<" :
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

    str_append_free(ast_word_str(&redir->target), &out);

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
