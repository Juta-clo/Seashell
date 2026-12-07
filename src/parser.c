#include "linc/array.h"
#include "linc/xsys.h"
#include "map.h"
#include "parser.h"
#include "arena.h"
#include "state.h"
#include "utils.h"

#define PARSE_CASE    1
#define PARSE_SINGLE  2
#define PARSE_ALL     3
#define PARSE_LBRACE  4
#define PARSE_RBRACE  5
#define PARSE_RPAREN  6

#define ERR_MSG(...) \
    do { \
        if (p->opts.print_err) \
            err_msg("parse error " __VA_ARGS__); \
    } while (false)

#define ERR_TOK_EXP(_tok, _exp) \
    do { \
        if (p->opts.print_err) { \
            if ((_tok)->kind == LX_TOK_WORD) { \
                err_msg("expected '%s', found '%s'", lx_tok_str(_exp), \
                        lx_word_str(_tok)); \
            } else { \
                err_msg("expected '%s', found '%s'", lx_tok_str(_exp), \
                        lx_tok_str((_tok)->kind)); \
            } \
        } \
        lx_tkcpy(linc_array_push(&p->err_toks), _tok, &p->allo); \
    } while (false)

#define ERR_TOK(_tok) \
    do { \
        if (p->opts.print_err) { \
            if ((_tok)->kind == LX_TOK_WORD) { \
                err_msg("parse error near '%s'", lx_word_str(_tok)); \
            } else { \
                err_msg("parse error near '%s'", lx_tok_str((_tok)->kind)); \
            } \
        } \
        lx_tkcpy(linc_array_push(&p->err_toks), _tok, &p->allo); \
    } while (false)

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

    linc_allo allo = (linc_allo){
        .alloc = arena_alloc,
        .free = arena_free,
        .ctx = arena_create()
    };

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

static int parse_ast(ps_ast *ast, int term, ps_parse *p);
static int parse_chain(ps_chain *chain, ps_parse *p);

static void tok_advance(ps_parse *p) {
    if (p->tok->kind == LX_TOK_EOF)
        return;

    ++p->tok_i;
    p->tok = &p->toks.data[p->tok_i];
}

static int tok_expect(lx_kind kind, ps_parse *p) {
    if (p->tok->kind != kind) {
        ERR_TOK_EXP(p->tok, kind);
        return -1;
    }

    tok_advance(p);
    return 0;
}

static lx_kind tok_peek(int n, ps_parse *p) {
    int i = 0;

    for (; i < n; ++i) {
        if (p->tok[i].kind == LX_TOK_EOF)
            return LX_TOK_EOF;
    }

    return p->tok[i].kind;
}

static int get_cur_i(ps_parse *p) {
    if (p->tok_i == 0)
        return 0;

    return p->tok[-1].i +p->tok[-1].n;
}

static bool try_get_alias(char **alias, char **value, ps_parse *p) {
    if (p->tok->kind != LX_TOK_WORD)
        return false;

    if (p->tok->parts.size != 1 || p->tok->parts.data[0].quote != LX_Q_NONE)
        return false;

    void *out;

    *alias = p->tok->parts.data[0].raw;
    int rv = mp_str_lookup(&env.aliases, *alias, &out);
    *value = out;

    return (rv != -1);
}

static int expand_alias(const char *alias, const char *value, ps_parse *p) {
    da_tok alias_toks = { .allo = p->ast->allo };

    int rv = lx_tokenize((char *)value, strlen(value), &alias_toks);
    if (rv != LX_OK) {
        ERR_MSG("%s", lx_errstr(rv));
        return -1;
    }

    if (mp_str_lookup(&env.aliases, value, nullptr) != -1) {
        ERR_MSG("on recursive alias expansion");
        lx_free(&alias_toks);
        return -1;
    }

    if (strncmp(alias, value, strlen(value)) == 0) {
        linc_array_delete(&p->toks, p->tok_i, 1);
        lx_free(&alias_toks);
        p->tok = &p->toks.data[p->tok_i];
        return 0;
    }

    if (alias_toks.size == 0)
        return 0;

    lx_shift_toks(p->tok->i, alias_toks.size, alias_toks.data);
    int len = strlen(value) - strlen(alias);

    if (p->tok->kind != LX_TOK_EOF)
        lx_shift_toks(len, p->toks.size - (p->tok_i + 1), &p->tok[1]);

    linc_array_delete(&p->toks, p->tok_i, 1);

    lx_tok *start = linc_array_insert(&p->toks, p->tok_i, alias_toks.size);
    for (size_t i = 0; i < alias_toks.size; ++i)
        lx_tkcpy(&start[i], &alias_toks.data[i], &p->allo);

    lx_free(&alias_toks);
    p->tok = &p->toks.data[p->tok_i];

    return 0;
}

static void copy_word(ps_word *dst, lx_tok *src, ps_parse *p) {
    *dst = (ps_word){
        .i = src->i, .n = src->n,
        .segments.allo = p->ast->allo,
    };

    for (size_t i = 0; i < src->parts.size; ++i) {
        lx_part *src_part = &src->parts.data[i];
        size_t n = strlen(src_part->raw) + 1;

        ps_segment *dst_segment = linc_array_push(&dst->segments);

        *dst_segment = (ps_segment){
            .i = src_part->i,
            .n = src_part->n,
            .raw = p->ast->allo.alloc(n, p->ast->allo.ctx),
        };

        memcpy(dst_segment->raw, src_part->raw, n);

        switch (src_part->quote) {
            case LX_Q_SINGLE: dst_segment->quote = PS_Q_SINGLE; break;
            case LX_Q_DOUBLE: dst_segment->quote = PS_Q_DOUBLE; break;
            case LX_Q_NONE:   dst_segment->quote = PS_Q_NONE;   break;
        }
    }
}

static int parse_word(ps_word *word, ps_parse *p) {
    *word = (ps_word){ .segments.allo = p->ast->allo };

    if (p->tok->kind != LX_TOK_WORD) {
        ERR_TOK_EXP(p->tok, LX_TOK_WORD);
        return -1;
    }

    copy_word(word, p->tok, p);
    tok_advance(p);

    return 0;
}

static int parse_redir(ps_redir *redir, ps_parse *p) {
    *redir = (ps_redir){0};

    if (p->tok->kind == LX_TOK_IO_NUM) {
        redir->io_num = p->tok->io_num;
        tok_advance(p);
    } else if (lx_is_redir(p->tok->kind)) {
        redir->io_num = lx_rdr_def_io(p->tok->kind);
    } else {
        ERR_TOK(p->tok);
        return -1;
    }

    if (p->tok->kind == LX_TOK_APPEND)
        redir->append = true;

    if (p->tok->kind == LX_TOK_FD_IN || p->tok->kind == LX_TOK_RDR_IN)
        redir->rdr_in = true;

    if (p->tok->kind == LX_TOK_FD_IN || p->tok->kind == LX_TOK_FD_OUT)
        redir->fd_dup = true;

    if (p->tok->kind == LX_TOK_RDR_EXCL)
        redir->no_clob = true;

    if (p->tok->kind == LX_TOK_RDR_IO)
        redir->in_out = true;

    tok_advance(p);

    if (parse_word(&redir->target, p) == -1)
        return -1;

    return 0;
}

static int parse_bgroup(ps_ast *ast, ps_parse *p) {
    if (tok_expect(LX_TOK_LBRACE, p) == -1)
        return -1;

    if (parse_ast(ast, PARSE_RBRACE, p) == -1)
        return -1;

    if (tok_expect(LX_TOK_RBRACE, p) == -1)
        return -1;

    return 0;
}

static int parse_subsh(ps_ast *ast, ps_parse *p) {
    if (tok_expect(LX_TOK_LPAREN, p) == -1)
        return -1;

    if (parse_ast(ast, PARSE_RPAREN, p) == -1)
        return -1;

    if (tok_expect(LX_TOK_RPAREN, p) == -1)
        return -1;

    return 0;
}

static int parse_if_part(ps_if_part *part, ps_parse *p) {
    *part = (ps_if_part){
        .cond.allo = p->ast->allo,
        .cond.chains.allo = p->ast->allo,
        .body.allo = p->ast->allo,
        .body.chains.allo = p->ast->allo
    };

    if (p->tok->kind != LX_TOK_WORD ||
            (p->tok->spec != LX_SP_IF && p->tok->spec != LX_SP_ELSE)) {
        ERR_TOK(p->tok);
        return -1;
    }

    if (p->tok->spec == LX_SP_IF) {
        tok_advance(p);

        part->has_cond = true;

        if (parse_ast(&part->cond, PARSE_LBRACE, p) == -1)
            return -1;

        if (tok_expect(LX_TOK_LBRACE, p) == -1)
            return -1;

        if (parse_ast(&part->body, PARSE_RBRACE, p) == -1)
            return -1;

        if (tok_expect(LX_TOK_RBRACE, p) == -1)
            return -1;
    } else {
        tok_advance(p);

        if (p->tok->kind == LX_TOK_WORD) {
            if (p->tok->spec != LX_SP_IF) {
                ERR_TOK(p->tok);
                return -1;
            }

            tok_advance(p);

            part->has_cond = true;

            if (parse_ast(&part->cond, PARSE_LBRACE, p) == -1)
                return -1;
        }

        if (tok_expect(LX_TOK_LBRACE, p) == -1)
            return -1;

        if (parse_ast(&part->body, PARSE_RBRACE, p) == -1)
            return -1;

        if (tok_expect(LX_TOK_RBRACE, p) == -1)
            return -1;
    }

    return 0;
}

static int parse_if(ps_cmd *cmd, ps_parse *p) {
    if (p->tok->kind != LX_TOK_WORD || p->tok->spec != LX_SP_IF) {
        ERR_TOK(p->tok);
        return -1;
    }

    cmd->kind = PS_CMD_IF;
    cmd->if_st = (ps_if){
        .parts = { .allo = p->ast->allo, },
    };

    bool on_first = true;
    bool found_final = false;

    while (p->tok->kind == LX_TOK_WORD && (p->tok->spec == LX_SP_IF ||
                p->tok->spec == LX_SP_ELSE)) {
        if (found_final) {
            ERR_TOK(p->tok);
            return -1;
        }

        if (!on_first && p->tok->spec == LX_SP_IF) {
            ERR_TOK(p->tok);
            return -1;
        }

        ps_if_part *part = linc_array_push(&cmd->if_st.parts);
        if (parse_if_part(part, p) == -1)
            return -1;

        on_first = false;
        found_final = !part->has_cond;
    }

    return 0;
}

static int parse_while(ps_cmd *cmd, ps_parse *p) {
    if (p->tok->kind != LX_TOK_WORD || p->tok->spec != LX_SP_WHILE) {
        ERR_TOK(p->tok);
        return -1;
    }

    cmd->kind = PS_CMD_WHILE;

    cmd->while_st = (ps_while){
        .cond = (ps_ast){
            .allo = p->ast->allo,
            .chains.allo = p->ast->allo
        },
        .body = (ps_ast){
            .allo = p->ast->allo,
            .chains.allo = p->ast->allo
        }
    };

    tok_advance(p);

    if (parse_ast(&cmd->while_st.cond, PARSE_LBRACE, p) == -1)
        return -1;

    if (tok_expect(LX_TOK_LBRACE, p) == -1)
        return -1;

    if (parse_ast(&cmd->while_st.body, PARSE_RBRACE, p) == -1)
        return -1;

    if (tok_expect(LX_TOK_RBRACE, p) == -1)
        return -1;

    return 0;
}

static int parse_for(ps_cmd *cmd, ps_parse *p) {
    if (p->tok->spec != LX_SP_FOR) {
        ERR_TOK(p->tok);
        return -1;
    }

    if (tok_expect(LX_TOK_WORD, p) == -1)
        return -1;

    cmd->kind = PS_CMD_FOR;
    cmd->for_st = (ps_for){
        .ind = { .segments.allo = p->ast->allo, },
        .vals = { .allo = p->ast->allo, },
        .body = { .allo = p->ast->allo, .chains.allo = p->ast->allo, },
    };

    if (parse_word(&cmd->for_st.ind, p) == -1)
        return -1;

    if (cmd->for_st.ind.segments.size != 1 ||
        cmd->for_st.ind.segments.data[0].quote != PS_Q_NONE) {
        ERR_TOK(&p->tok[-1]);
        return -1;
    }

    if (p->tok->spec != LX_SP_IN) {
        ERR_TOK(p->tok);
        return -1;
    }

    tok_advance(p);

    while (p->tok->kind == LX_TOK_WORD) {
        ps_word *word = linc_array_push(&cmd->for_st.vals);
        if (parse_word(word, p) == -1)
            return -1;
    }

    if (tok_expect(LX_TOK_LBRACE, p) == -1)
        return -1;

    if (parse_ast(&cmd->for_st.body, PARSE_RBRACE, p) == -1)
        return -1;

    if (tok_expect(LX_TOK_RBRACE, p) == -1)
        return -1;

    return 0;
}

static int parse_func(ps_cmd *cmd, ps_parse *p) {
    if (p->tok->spec != LX_SP_SIMPLE) {
        ERR_TOK(p->tok);
        return -1;
    }

    cmd->kind = PS_CMD_FUNC;
    cmd->ast = p->ast;
    cmd->func = (ps_func){
        .name = strdup_alloc(p->tok->parts.data[0].raw, &p->ast->allo),
        .body = { .allo = p->ast->allo, .chains.allo = p->ast->allo },
    };

    if (tok_expect(LX_TOK_WORD, p) == -1)
        return -1;

    if (tok_expect(LX_TOK_LPAREN, p) == -1)
        return -1;

    if (tok_expect(LX_TOK_RPAREN, p) == -1)
        return -1;

    if (tok_expect(LX_TOK_LBRACE, p) == -1)
        return -1;

    if (parse_ast(&cmd->func.body, PARSE_RBRACE, p) == -1)
        return -1;

    if (tok_expect(LX_TOK_RBRACE, p) == -1)
        return -1;

    return 0;
}

static int parse_case(ps_switch *switch_st, ps_parse *p) {
    ps_case *case_st = linc_array_push(&switch_st->cases);
    *case_st = (ps_case){
        .body.allo = p->ast->allo,
        .body.chains.allo = p->ast->allo,
        .patterns.allo = p->ast->allo,
    };

    if (p->tok->spec != LX_SP_CASE) {
        ERR_TOK(p->tok);
        return -1;
    }

    tok_advance(p);

    while (p->tok->kind == LX_TOK_WORD) {
        ps_word *pattern = linc_array_push(&case_st->patterns);
        *pattern = (ps_word){
            .segments.allo = p->ast->allo,
        };

        if (parse_word(pattern, p) == -1)
            return -1;
    }

    if (tok_expect(LX_TOK_SEMI, p) == -1)
        return -1;

    if (parse_ast(&case_st->body, PARSE_CASE, p) == -1)
        return -1;

    return 0;
}

static int parse_switch(ps_cmd *cmd, ps_parse *p) {
    if (p->tok->spec != LX_SP_SWITCH) {
        ERR_TOK(p->tok);
        return -1;
    }

    cmd->kind = PS_CMD_SWITCH;
    cmd->switch_st = (ps_switch){
        .cases.allo = p->ast->allo,
    };

    if (tok_expect(LX_TOK_WORD, p) == -1)
        return -1;

    if (parse_word(&cmd->switch_st.expr, p) == -1)
        return -1;

    if (tok_expect(LX_TOK_LBRACE, p) == -1)
        return -1;

    while (p->tok->spec == LX_SP_CASE)
        if (parse_case(&cmd->switch_st, p) == -1)
            return -1;

    if (tok_expect(LX_TOK_RBRACE, p) == -1)
        return -1;

    return 0;
}

static int parse_cmd_element(ps_cmd *cmd, bool first, ps_parse *p) {
    if (p->tok->kind == LX_TOK_WORD) {
        if (!first || p->tok->spec == LX_SP_NONE) {
            ps_word *word = linc_array_push(&cmd->simple.words);
            if (parse_word(word, p) == -1)
                return -1;
        } else if (p->tok->spec == LX_SP_SIMPLE) {
            if (tok_peek(1, p) == LX_TOK_LPAREN &&
                    tok_peek(2, p) == LX_TOK_RPAREN) {
                if (parse_func(cmd, p) == -1)
                    return -1;
            } else {
                ps_word *word = linc_array_push(&cmd->simple.words);
                if (parse_word(word, p) == -1)
                    return -1;
            }
        } else {
            if (p->tok->spec == LX_SP_IF) {
                if (parse_if(cmd, p) == -1)
                    return -1;
            } else if (p->tok->spec == LX_SP_ELSE) {
                ERR_TOK(p->tok);
                return -1;
            } else if (p->tok->spec == LX_SP_WHILE) {
                if (parse_while(cmd, p) == -1)
                    return -1;
            } else if (p->tok->spec == LX_SP_FOR) {
                if (parse_for(cmd, p) == -1)
                    return -1;
            } else if (p->tok->spec == LX_SP_SWITCH) {
                if (parse_switch(cmd, p) == -1)
                    return -1;
            } else if (p->tok->spec == LX_SP_CASE) {
                ERR_TOK(p->tok);
                return -1;
            } else if (p->tok->spec == LX_SP_NEGATE) {
                ERR_TOK(p->tok);
                return -1;
            } else if (p->tok->spec == LX_SP_IN) {
                ERR_TOK(p->tok);
                return -1;
            } else {
                fatal("unexpected command type");
            }
        }
    } else if (lx_is_redir(p->tok->kind) || p->tok->kind == LX_TOK_IO_NUM) {
        ps_redir *redir = linc_array_push(&cmd->redirs);
        if (parse_redir(redir, p) == -1)
            return -1;
    } else if (p->tok->kind == LX_TOK_LPAREN) {
        cmd->kind = PS_CMD_SUBSH;

        if (parse_subsh(&cmd->subsh, p) == -1)
            return -1;
    } else if (p->tok->kind == LX_TOK_LBRACE) {
        cmd->kind = PS_CMD_BGROUP;

        if (parse_bgroup(&cmd->bgroup, p) == -1)
            return -1;
    } else {
        ERR_TOK(p->tok);
        return -1;
    }

    return 0;
}

static int parse_cmd(ps_cmd *cmd, ps_parse *p) {
    int status = -1;

    *cmd = (ps_cmd){ .i = p->tok->i };

    char *alias, *value;
    if (p->opts.alias && try_get_alias(&alias, &value, p)) {
        if (expand_alias(alias, value, p) == -1)
            goto done;
    }

    *cmd = (ps_cmd){
        .simple.words.allo = p->ast->allo,
        .redirs.allo = p->ast->allo,
        .i = p->tok->i
    };

    if (parse_cmd_element(cmd, true, p) == -1)
        goto done;

    while (TOK_IN(p->tok->kind, LX_TOK_WORD, LX_TOK_IO_NUM) ||
           lx_is_redir(p->tok->kind)) {

        if (cmd->kind != PS_CMD_SIMPLE && p->tok->kind == LX_TOK_WORD) {
            ERR_TOK(p->tok);
            goto done;
        }

        if (parse_cmd_element(cmd, false, p) == -1)
            goto done;
    }

    status = 0;

done:
    cmd->n = get_cur_i(p) - cmd->i;
    return status;
}

static int parse_pline(ps_andor *andor, ps_parse *p) {
    int status = -1;
    bool negate_index = false;

    andor->pline = (ps_pline){ .cmds.allo = p->ast->allo };

    andor->i = p->tok->i;
    andor->pline.i = p->tok->i;

    while (p->tok->spec == LX_SP_NEGATE) {
        negate_index = true;
        andor->pline.negated = !andor->pline.negated;
        tok_advance(p);
    }

    ps_cmd *cmd = linc_array_push(&andor->pline.cmds);
    if (parse_cmd(cmd, p) == -1)
        goto done;

    if (!negate_index) {
        /* we might have expanded an alias with leading white space */
        andor->i = cmd->i;
        andor->pline.i = cmd->i;
    }

    while (p->tok->kind == LX_TOK_PIPE) {
        tok_advance(p);

        cmd = linc_array_push(&andor->pline.cmds);
        if (parse_cmd(cmd, p) == -1)
            goto done;
    }

    status = 0;

done:
    andor->n = get_cur_i(p) - andor->i;
    andor->pline.n = get_cur_i(p) - andor->pline.i;
    return status;
}

static int parse_chain(ps_chain *chain, ps_parse *p) {
    int status = -1;

    *chain = (ps_chain){ .andors.allo = p->ast->allo };

    ps_andor *andor = linc_array_push(&chain->andors);
    *andor = (ps_andor){ .op = PS_NO_IF };
    if (parse_pline(andor, p) == -1)
        goto done;

    chain->i = andor->i;

    while (true) {
        if (p->tok->kind == LX_TOK_AND_IF) {
            tok_advance(p);
            andor = linc_array_push(&chain->andors);
            *andor = (ps_andor){ .op = PS_AND_IF, };
        } else if (p->tok->kind == LX_TOK_OR_IF) {
            tok_advance(p);
            andor = linc_array_push(&chain->andors);
            *andor = (ps_andor){ .op = PS_OR_IF };
        } else {
            break;
        }

        if (parse_pline(andor, p) == -1)
            goto done;
    }

    if (p->tok->kind == LX_TOK_AMPER) {
        chain->bg = true;
        tok_advance(p);
    }

    status = 0;

done:
    chain->n = get_cur_i(p) - chain->i;
    return status;
}

static bool verify_delim(int until, ps_parse *p) {
    switch (until) {
    case PARSE_CASE:
        if (p->tok->spec == LX_SP_CASE || p->tok->kind == LX_TOK_RBRACE)
            return true;
        break;
    case PARSE_LBRACE:
        if (p->tok->kind == LX_TOK_LBRACE)
            return true;
        break;
    case PARSE_RBRACE:
        if (p->tok->kind == LX_TOK_RBRACE)
            return true;
        break;
    case PARSE_RPAREN:
        if (p->tok->kind == LX_TOK_RPAREN)
            return true;
        break;
    default:
        break;
    }

    return false;
}

static int parse_ast(ps_ast *ast, int until, ps_parse *p) {
    while (true) {
        ps_chain *chain = linc_array_push(&ast->chains);

        if (parse_chain(chain, p) == -1)
            return -1;

        if (p->tok->kind == LX_TOK_EOF)
            break;

        if (until == PARSE_SINGLE) {
            if (p->tok->kind != LX_TOK_SEMI) {
                ERR_TOK(p->tok);
                return -1;
            }

            tok_advance(p);
            return 0;
        }

        if (p->tok->kind == LX_TOK_SEMI) {
            tok_advance(p);

            if (verify_delim(until, p))
                break;

            continue;
        }

        if (!verify_delim(until, p)) {
            ERR_TOK(p->tok);
            return -1;
        } else {
            break;
        }
    }

    return 0;
}

void ps_free(ps_parse *p) {
    ASSERT(p);

    if (p->allo.ctx)
        arena_destroy(p->allo.ctx);

    *p = (ps_parse){0};
}

void ps_init(ps_parse *p, da_tok *toks, ps_opts popts) {
    ASSERT(p && toks);

    linc_allo allo = (linc_allo){
        .alloc = arena_alloc,
        .free = arena_free,
        .ctx = arena_create()
    };

    *p = (ps_parse){
        .opts = popts,
        .allo = allo,
        .toks.allo = allo,
        .err_toks.allo = allo,
    };

    for (size_t i = 0; i < toks->size; ++i) {
        lx_tok *dest = linc_array_push(&p->toks);
        lx_tkcpy(dest, &toks->data[i], &p->allo);
    }

    *linc_array_push(&p->toks) = (lx_tok){ .kind = LX_TOK_EOF };

    p->tok = p->toks.data;
}

int ps_next(ps_parse *p, ps_ast **ast) {
    ASSERT(p && ast);

    if (p->tok->kind == LX_TOK_EOF)
        return PS_NONE;

    int until = (p->opts.parse_all)
        ? PARSE_ALL
        : PARSE_SINGLE;

    p->ast = ast_create();

    while (true) {
        int rv = parse_ast(p->ast, until, p);
        if (rv == 0)
            break;

        if (!p->opts.cont_on_err) {
            ast_release(p->ast);
            return PS_ERROR;
        }

        if (p->tok->kind == LX_TOK_EOF)
            break;

        tok_advance(p);
    }

    *ast = p->ast;
    return PS_OK;
}
