#include "linc/xsys.h"

#include "state.h" // IWYU pragma: keep
#include "utils.h"
#include "arena.h"
#include "ast.h"

static ps_ast ast_nd = {
    .next = &ast_nd,
    .prev = &ast_nd
};

void ast_ref(ps_ast *ast) {
    ASSERT(ast && ast->refs > 0);
    ASSERT(ast != &ast_nd);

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
    ASSERT(ast && ast->refs > 0);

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

    ps_get_info(ind, &for_st->body, info);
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

        ps_get_info(ind, &case_st->body, info);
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

void ps_get_info(int ind, ps_ast *ast, ps_info *info) {
    ASSERT(ast && ind >= 0 && info);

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
                    ps_get_info(ind, &info->cmd->subsh, info);
                } else if (info->cmd->kind == PS_CMD_BGROUP) {
                    ps_get_info(ind, &info->cmd->bgroup, info);
                } else if (info->cmd->kind == PS_CMD_IF) {
                    ps_if *if_st = &info->cmd->if_st;

                    for (size_t i = 0; i < if_st->parts.size; ++i) {
                        ps_if_part *part = &if_st->parts.data[i];

                        if (part->has_cond) {
                            ps_get_info(ind, &part->cond, info);
                            if (info->kinds != 0)
                                break;
                        }

                        ps_get_info(ind, &part->body, info);
                        if (info->kinds != 0)
                            break;
                    }
                } else if (info->cmd->kind == PS_CMD_WHILE) {
                    ps_get_info(ind, &info->cmd->while_st.cond, info);

                    if (info->kinds == 0)
                        ps_get_info(ind, &info->cmd->while_st.body, info);
                } else if (info->cmd->kind == PS_CMD_FOR) {
                    in_for(ind, &info->cmd->for_st, info);
                } else if (info->cmd->kind == PS_CMD_FUNC) {
                    ps_get_info(ind, &info->cmd->func.body, info);
                } else if (info->cmd->kind == PS_CMD_SIMPLE) {
                    in_simple(ind, &info->cmd->simple, info);
                } else if (info->cmd->kind == PS_CMD_SWITCH) {
                    in_switch(ind, &info->cmd->switch_st, info);
                } else {
                    fatal("unexpected command type");
                }
            }
        }
    }
}

