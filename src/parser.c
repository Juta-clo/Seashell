#include "linc/array.h"
#include "map.h"
#include "parser.h"
#include "arena.h"
#include "state.h"
#include "utils.h"

static int parse_ast(ps_ast *ast, int delims[], ps_parse *p);
static int parse_astd(ps_ast *ast, lx_kind a, lx_kind b, ps_parse *p);
static int parse_chain(ps_chain *chain, ps_parse *p);

void err_tok(ps_parse *p) {
    if (p->opts.print_err) {
        linc_string err_msg = LINC_STRING_INIT;

        if (!p->opts.interactive && p->opts.file) {
            linc_string_appendf(&err_msg, "%s:%d ", p->opts.file, p->line_n);
        } else {
            linc_string_appendf(&err_msg, "sea: ");
        }

        linc_string_appendf(&err_msg, "parse error near '%s'",
            (p->tok->kind == LX_TOK_WORD)
            ? lx_word_str(p->tok)
            : lx_tok_str(p->tok->kind));

        fprintf(stderr, "%s\n", err_msg.cstr);
        linc_string_free(&err_msg);
    }

    lx_tok_copy(linc_array_push(&p->err_toks), p->tok, &p->allo);
}

static void tok_advance(ps_parse *p) {
    if (p->tok->kind == LX_TOK_EOF)
        return;

    if (p->tok->kind == LX_TOK_NL)
        ++p->line_n;

    ++p->tok_i;
    p->tok = &p->toks.data[p->tok_i];
}

static void eat_newlines(ps_parse *p) {
    while (p->tok->kind == LX_TOK_NL)
        tok_advance(p);
}

static int end_cmd(ps_parse *p) {
    if (!TOKIN(p->tok->kind, LX_TOK_SEMI, LX_TOK_NL)) {
        err_tok(p);
        return -1;
    }

    if (p->tok->kind == LX_TOK_SEMI)
        tok_advance(p);

    eat_newlines(p);

    return 0;
}

static int tok_expect(lx_kind kind, ps_parse *p) {
    if (p->tok->kind != kind) {
        err_tok(p);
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

    return p->tok[-1].i + p->tok[-1].n;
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

    lx_lex l;
    lx_init(&l, value, strlen(value));

    // int rv = lx_next(&l, &alias_toks);
    // if (rv != LX_OK) {
    //     err_tok(p);
    //     return -1;
    // }

    if (mp_str_lookup(&env.aliases, value, nullptr) != -1) {
        err_tok(p);
        lx_free(&alias_toks);
        return -1;
    }

    if (strncmp(alias, value, strlen(value)) == 0) {
        lx_free_tok(&p->toks.data[p->tok_i]);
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

    lx_free_tok(&p->toks.data[p->tok_i]);
    linc_array_delete(&p->toks, p->tok_i, 1);

    lx_tok *start = linc_array_insert(&p->toks, p->tok_i, alias_toks.size);
    for (size_t i = 0; i < alias_toks.size; ++i)
        lx_tok_copy(&start[i], &alias_toks.data[i], nullptr);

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
            .no_term = src_part->no_term,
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
        err_tok(p);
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
        err_tok(p);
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
    if (parse_astd(ast, LX_TOK_LBRACE, LX_TOK_RBRACE, p) == -1)
        return -1;

    return 0;
}

static int parse_subsh(ps_ast *ast, ps_parse *p) {
    if (parse_astd(ast, LX_TOK_LPAREN, LX_TOK_RPAREN, p) == -1)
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
        err_tok(p);
        return -1;
    }

    if (p->tok->spec == LX_SP_ELSE)
        tok_advance(p);

    if (p->tok->kind == LX_TOK_WORD && p->tok->spec == LX_SP_IF) {
        tok_advance(p);
        part->has_cond = true;

        if (parse_ast(&part->cond, LXSET(LX_TOK_LBRACE), p) == -1)
            return -1;
    }

    if (parse_astd(&part->body, LX_TOK_LBRACE, LX_TOK_RBRACE, p) == -1)
        return -1;

    return 0;
}

static int parse_if(ps_cmd *cmd, ps_parse *p) {
    if (p->tok->kind != LX_TOK_WORD || p->tok->spec != LX_SP_IF) {
        err_tok(p);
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
            err_tok(p);
            return -1;
        }

        if (!on_first && p->tok->spec == LX_SP_IF) {
            err_tok(p);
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
        err_tok(p);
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

    if (parse_ast(&cmd->while_st.cond, LXSET(LX_TOK_LBRACE), p) == -1)
        return -1;

    if (parse_astd(&cmd->while_st.body, LX_TOK_LBRACE, LX_TOK_RBRACE, p) == -1)
        return -1;

    return 0;
}

static int parse_for(ps_cmd *cmd, ps_parse *p) {
    if (p->tok->spec != LX_SP_FOR) {
        err_tok(p);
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
        err_tok(p);
        return -1;
    }

    if (p->tok->spec != LX_SP_IN) {
        err_tok(p);
        return -1;
    }

    tok_advance(p);

    while (p->tok->kind == LX_TOK_WORD) {
        ps_word *word = linc_array_push(&cmd->for_st.vals);
        if (parse_word(word, p) == -1)
            return -1;
    }

    if (parse_astd(&cmd->for_st.body, LX_TOK_LBRACE, LX_TOK_RBRACE, p) == -1)
        return -1;

    return 0;
}

static int parse_func(ps_cmd *cmd, ps_parse *p) {
    if (p->tok->spec != LX_SP_SIMPLE) {
        err_tok(p);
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

    eat_newlines(p);

    if (parse_astd(&cmd->func.body, LX_TOK_LBRACE, LX_TOK_RBRACE, p) == -1)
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
        err_tok(p);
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

    end_cmd(p);

    if (parse_ast(&case_st->body, LXSET(LX_TOK_RBRACE, LX_SP_CASE), p) == -1)
        return -1;

    return 0;
}

static int parse_switch(ps_cmd *cmd, ps_parse *p) {
    if (p->tok->spec != LX_SP_SWITCH) {
        err_tok(p);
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

    eat_newlines(p);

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
                err_tok(p);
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
                err_tok(p);
                return -1;
            } else if (p->tok->spec == LX_SP_NEGATE) {
                err_tok(p);
                return -1;
            } else if (p->tok->spec == LX_SP_IN) {
                err_tok(p);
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
        err_tok(p);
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

    while (TOKIN(p->tok->kind, LX_TOK_WORD, LX_TOK_IO_NUM) ||
           lx_is_redir(p->tok->kind)) {

        if (cmd->kind != PS_CMD_SIMPLE && p->tok->kind == LX_TOK_WORD) {
            err_tok(p);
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
        eat_newlines(p);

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

        eat_newlines(p);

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

static bool validate_delim(int delims[], ps_parse *p) {
    for (int *delim = delims; *delim != LX_SP_END; ++delim) {
        if (*delim >= LX_SP_BEGIN) {
            if (*delim == (int)p->tok->spec)
                return true;
        } else {
            if (*delim == (int)p->tok->kind)
                return true;
        }
    }

    return false;
}

static int parse_ast(ps_ast *ast, int delims[], ps_parse *p) {
    eat_newlines(p);

    while (true) {
        ps_chain *chain = linc_array_push(&ast->chains);
        if (parse_chain(chain, p) == -1)
            return -1;

        bool found_sep = false;

        if (p->tok->kind == LX_TOK_SEMI) {
            tok_advance(p);
            found_sep = true;
        }

        while (p->tok->kind == LX_TOK_NL) {
            tok_advance(p);
            found_sep = true;
        }

        if (validate_delim(delims, p))
            break;

        if (!found_sep) {
            err_tok(p);
            return -1;
        }
    }

    return 0;
}

static int parse_astd(ps_ast *ast, lx_kind a, lx_kind b, ps_parse *p) {
    if (tok_expect(a, p) == -1)
        return -1;

    if (parse_ast(ast, LXSET(b), p) == -1)
        return -1;

    if (tok_expect(b, p) == -1)
        return -1;

    return 0;
}

void ps_free(ps_parse *p) {
    ASSERT(p);

    if (p->allo.ctx)
        arena_destroy(p->allo.ctx);

    lx_free(&p->toks);

    *p = (ps_parse){0};
}

int ps_init(ps_parse *p, const char *src, size_t n, ps_opt popts) {
    ASSERT(p && src);

    linc_allo allo = ARENA_ALLO;

    *p = (ps_parse){
        .opts = popts,
        .allo = allo,
        .err_toks.allo = allo,
        .line_n = 1,
    };

    lx_lex l;
    lx_init(&l, src, n);

    // int lx_rv = lx_next(&l, &p->toks);

    // if (lx_rv != LX_OK) {
    //     if (popts.print_err)
    //         err_msg("%s", lx_errstr(lx_rv));
    //     if (!popts.cont_on_err) {
    //         lx_free(&p->toks);
    //         arena_destroy(p->allo.ctx);
    //         *p = (ps_parse){0};
    //         return PS_ERROR;
    //     }
    // }

    *linc_array_push(&p->toks) = (lx_tok){ .kind = LX_TOK_EOF };
    p->tok = p->toks.data;

    return PS_OK;
}

int parse_single(ps_parse *p) {
    ps_chain *chain = linc_array_push(&p->ast->chains);
    if (parse_chain(chain, p) == PS_ERROR)
        if (!p->opts.cont_on_err)
            goto fail;

    if (p->tok->kind == LX_TOK_EOF)
        return PS_OK;

    if (end_cmd(p) == -1 && !p->opts.cont_on_err)
        goto fail;

    return PS_OK;

fail:
    ast_release(p->ast);
    return PS_ERROR;
}

static int parse_all(ps_parse *p) {
    while (p->opts.parse_all && p->tok->kind != LX_TOK_EOF) {
        if (parse_ast(p->ast, LXSET(LX_TOK_EOF), p) == -1) {
            if (!p->opts.cont_on_err)
                goto fail;

            if (p->tok->kind != LX_TOK_EOF)
                tok_advance(p);

            continue;
        }

        if (p->tok->kind != LX_TOK_EOF) {
            err_tok(p);

            if (!p->opts.cont_on_err)
                goto fail;

            tok_advance(p);
        }
    }

    return PS_OK;

fail:
    ast_release(p->ast);
    return PS_ERROR;
}

int ps_next(ps_parse *p, ps_ast **ast) {
    ASSERT(p && ast);

    eat_newlines(p);

    if (p->tok->kind == LX_TOK_EOF)
        return PS_NONE;

    p->ast = ast_create();

    if (p->opts.parse_all) {
        if (parse_all(p) == -1)
            return PS_ERROR;
    } else {
        if (parse_single(p) == -1)
            return PS_ERROR;
    }

    *ast = p->ast;
    return PS_OK;
}
