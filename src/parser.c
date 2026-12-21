#include "linc/array.h"
#include "parser.h"
#include "utils.h"
#include "ast.h"

#define IN_NESTED_SRC(_p) \
    ((_p)->ast->srcs.size > 1)

#define CUR_SRC(_p) \
    ARRLAST(&(_p)->ast->srcs)

#define CUR_LEX(_p) \
    (&ARRLAST(&(_p)->ast->srcs)->l)

static int parse_ast(ps_ast *ast, int delims[], ps_parse *p);
static int parse_astd(ps_ast *ast, lx_kind a, lx_kind b, ps_parse *p);
static int parse_chain(ps_chain *chain, ps_parse *p);

static void err_tok(ps_parse *p) {
    if (p->opts.print_err) {
        linc_string err_msg = LINC_STRING_INIT;

        if (!p->opts.interactive && p->opts.file) {
            linc_string_appendf(&err_msg, "%s:%d ", p->opts.file, p->line_n);
        } else {
            linc_string_appendf(&err_msg, "sea: ");
        }

        linc_string_append(&err_msg, "parse error near ");

        if (p->tok.kind == LX_TOK_EOF) {
            linc_string_append(&err_msg, "'eof'");
        } else {
            linc_string_appendf(&err_msg, "'%.*s'",
                (int)SPANLEN(&p->tok), p->tok.start);
        }

        fprintf(stderr, "%s\n", err_msg.cstr);
        linc_string_free(&err_msg);
    }

    ARRLAST(&p->ast->toks)->err_tok = true;
}

static void err_lex(ps_parse *p, int lx_rv) {
    if (p->opts.print_err) {
        linc_string err_msg = LINC_STRING_INIT;

        if (!p->opts.interactive && p->opts.file) {
            linc_string_appendf(&err_msg, "%s:%d ", p->opts.file, p->line_n);
        } else {
            linc_string_appendf(&err_msg, "sea: ");
        }

        linc_string_appendf(&err_msg, "%s", lx_err_str(lx_rv));
        fprintf(stderr, "%s\n", err_msg.cstr);
        linc_string_free(&err_msg);
    }

    ARRLAST(&p->ast->toks)->err_tok = true;
}

static void copy_word(ps_word *dst, lx_tok *src, ps_parse *p) {
    *dst = (ps_word){
        .i = src->i, .n = src->n,
        .segments.allo = p->ast->allo,
    };

    for (size_t i = 0; i < src->parts.size; ++i) {
        lx_part *src_part = &src->parts.data[i];
        size_t n = SPANLEN(src_part) + 1;

        ps_segment *dst_segment = linc_array_push(&dst->segments);

        *dst_segment = (ps_segment){
            .i = src_part->i,
            .n = src_part->n,
            .raw = p->ast->allo.alloc(n, p->ast->allo.ctx),
            .no_term = src_part->no_end_quote,
        };

        memcpy(dst_segment->raw, src_part->start, n - 1);
        dst_segment->raw[n - 1] = '\0';

        switch (src_part->quote) {
            case LX_M_SGLQ: dst_segment->quote = PS_Q_SINGLE; break;
            case LX_M_DBLQ: dst_segment->quote = PS_Q_DOUBLE; break;
            case LX_M_NOQ:   dst_segment->quote = PS_Q_NONE;  break;
            default: assert(false);
        }
    }
}

[[nodiscard]]
static int tok_peek(ps_parse *p, lx_kind *kind, size_t n) {
    int status;

    if ((status = lx_peek_tok(CUR_LEX(p), n, kind)) != LX_OK) {
        if (!p->opts.cont_on_err) {
            err_lex(p, status);
            return -1;
        }
    }

    return 0;
}

[[nodiscard]]
static bool is_func(ps_parse *p) {
    lx_kind a, b;

    if (tok_peek(p, &a, 1) == -1)
        return false;
    if (tok_peek(p, &b, 2) == -1)
        return false;

    return (a == LX_TOK_LPAREN && b == LX_TOK_RPAREN);
}

[[nodiscard]]
static int tok_advance_ws(ps_parse *p) {
    p->tok.parts.allo = p->ast->allo;

    int status = lx_next(CUR_LEX(p), &p->tok);

    if (p->tok.kind != LX_TOK_SPACE) {
        *linc_array_push(&p->ast->toks) = (ps_tok_info){
            .tok = p->tok, .mode = CUR_LEX(p)->mode,
        };
    }

    if (status != LX_OK && !p->opts.cont_on_err) {
        err_lex(p, status);
        return -1;
    }

    if (!IN_NESTED_SRC(p) && p->tok.kind == LX_TOK_NL)
        ++p->line_n;

    if (IN_NESTED_SRC(p) && p->tok.kind == LX_TOK_EOF) {
        linc_array_delete(&p->ast->srcs, p->ast->srcs.size - 1, 1);

        if (tok_advance_ws(p) == -1)
            return -1;
    }

    return 0;
}

[[nodiscard]]
static int tok_advance(ps_parse *p) {
    if (tok_advance_ws(p) == -1)
        return -1;

    if (p->tok.kind == LX_TOK_SPACE)
        if (tok_advance_ws(p) == -1)
            return -1;

    return 0;
}

[[nodiscard]]
static int eat_newlines(ps_parse *p) {
    while (p->tok.kind == LX_TOK_NL)
        if (tok_advance(p) == -1)
            return -1;

    return 0;
}

[[nodiscard]]
static int end_cmd(ps_parse *p) {
    if (!TOKIN(p->tok.kind, LX_TOK_SEMI, LX_TOK_NL)) {
        err_tok(p);
        return -1;
    }

    if (p->tok.kind == LX_TOK_SEMI)
        if (tok_advance(p) == -1)
            return -1;

    if (eat_newlines(p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
static int tok_expect(lx_kind kind, ps_parse *p) {
    if (kind == LX_TOK_TEXT) {
        if (!lx_is_word(p->tok.kind)) {
            err_tok(p);
            return -1;
        }
    } else if (p->tok.kind != kind) {
        err_tok(p);
        return -1;
    }

    if (tok_advance(p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
static int try_get_alias(char **value, ps_parse *p) {
    *value = nullptr;

    if (!lx_is_word(p->tok.kind))
        return 0;

    if (p->tok.parts.size != 1 || p->tok.parts.data[0].quote != LX_M_NOQ)
        return 0;

    lx_part *part = &p->tok.parts.data[0];
    char *alias = strndup(part->start, SPANLEN(part));

    void *tmp;
    int found = mp_lookup(p->opts.aliases, alias, SPANLEN(part), &tmp);
    *value = tmp;

    if (found && STREQ(alias, *value)) {
        err_tok(p);
        free(alias);
        return -1;
    }

    free(alias);

    return 0;
}

[[nodiscard]]
static int push_source(const char *src, ps_parse *p) {
    ps_src *source = linc_array_push(&p->ast->srcs);
    *source = (ps_src){0};

    source->l = lx_create(src, strlen(src));

    if (tok_advance(p) == -1)
        return -1;

    return 0;
}

[[nodiscard, maybe_unused]]
static int parse_text(ps_atom *atom, ps_parse *p) {
    *atom = (ps_atom){
        .type = PS_ATOM_TEXT,
    };

    if (p->tok.kind != LX_TOK_TEXT)
        return -1;

    atom->text = strndup_alloc(
        p->tok.start,
        SPANLEN(&p->tok),
        &p->ast->allo
    );

    if (tok_advance_ws(p) == -1)
        return -1;

    return 0;
}

[[nodiscard, maybe_unused]]
static int parse_escape(ps_atom *atom, ps_parse *p) {
    *atom = (ps_atom){
        .type = PS_ATOM_ESCAPE,
    };

    if (p->tok.kind != LX_TOK_BACKSL)
        return -1;

    atom->text = strndup_alloc(
        &p->tok.start[1],
        SPANLEN(&p->tok) - 1,
        &p->ast->allo
    );

    if (tok_advance(p) == -1)
        return -1;

    return 0;
}

[[nodiscard, maybe_unused]]
static int parse_var(ps_atom *atom, ps_parse *p) {
    *atom = (ps_atom){
        .type = PS_ATOM_VAR,
    };

    if (p->tok.kind != LX_TOK_VAR) {
        err_tok(p);
        return -1;
    }

    atom->var.name = strndup_alloc(
        &p->tok.start[1],
        SPANLEN(&p->tok) - 1,
        &p->ast->allo
    );

    if (tok_advance(p) == -1)
        return -1;

    return 0;
}

[[nodiscard, maybe_unused]]
static int parse_cmdsub(ps_atom *atom, ps_parse *p) {
    *atom = (ps_atom){
        .cmdsub.allo = p->ast->allo,
        .cmdsub.chains.allo = p->ast->allo,
        .type = PS_ATOM_CMDSUB,
    };

    if (parse_astd(&atom->cmdsub, LX_TOK_CMDSUB, LX_TOK_RPAREN, p) == -1)
        return -1;

    return 0;
}

[[nodiscard, maybe_unused]]
static int parse_procsub(ps_atom *atom, ps_parse *p) {
    *atom = (ps_atom){
        .procsub.allo = p->ast->allo,
        .procsub.chains.allo = p->ast->allo,
        .type = PS_ATOM_PROCSUB,
    };

    if (parse_astd(&atom->cmdsub, LX_TOK_PROCSUB, LX_TOK_RPAREN, p) == -1)
        return -1;

    return 0;
}

[[nodiscard, maybe_unused]]
static int parse_dblq(ps_segment *seg, ps_parse *p) {
    assert(seg && p);
    assert(CUR_LEX(p)->mode == LX_M_DBLQ);

    *seg = (ps_segment){
        .atoms.allo = p->ast->allo,
        .quote = PS_Q_DOUBLE,
    };

    if (tok_expect(LX_TOK_DBLQ, p) == -1)
        return -1;

    lx_set_mode(CUR_LEX(p), LX_M_DBLQ);

    bool done = false;

    while (!done && lx_is_word(p->tok.kind)) {
        switch (p->tok.kind) {
        case LX_TOK_CMDSUB:
            lx_set_mode(CUR_LEX(p), LX_M_NOQ);
            if (parse_cmdsub(linc_array_push(&seg->atoms), p) == -1)
                return -1;
            lx_set_mode(CUR_LEX(p), LX_M_DBLQ);
            break;
        case LX_TOK_PROCSUB:
            lx_set_mode(CUR_LEX(p), LX_M_NOQ);
            if (parse_procsub(linc_array_push(&seg->atoms), p) == -1)
                return -1;
            lx_set_mode(CUR_LEX(p), LX_M_DBLQ);
            break;
        case LX_TOK_TEXT:
            if (parse_text(linc_array_push(&seg->atoms), p) == -1)
                return -1;
            break;
        case LX_TOK_BACKSL:
            if (parse_escape(linc_array_push(&seg->atoms), p) == -1)
                return -1;
            break;
        case LX_TOK_VAR:
            if (parse_var(linc_array_push(&seg->atoms), p) == -1)
                return -1;
            break;
        default:
            done = true;
            break;
        }
    }

    if (tok_expect(LX_TOK_DBLQ, p) == -1)
        return -1;

    lx_set_mode(CUR_LEX(p), LX_M_NOQ);

    return 0;
}

[[nodiscard, maybe_unused]]
static int parse_sglq(ps_segment *seg, ps_parse *p) {
    assert(seg && p);
    assert(CUR_LEX(p)->mode == LX_M_SGLQ);

    *seg = (ps_segment){
        .atoms.allo = p->ast->allo,
        .quote = PS_Q_SINGLE,
    };

    if (tok_expect(LX_TOK_SGLQ, p) == -1)
        return -1;

    lx_set_mode(CUR_LEX(p), LX_M_SGLQ);

    if (lx_peek_char(CUR_LEX(p)) != '\'')
        if (parse_text(linc_array_push(&seg->atoms), p) == -1)
            return -1;

    if (tok_expect(LX_TOK_SGLQ, p) == -1)
        return -1;

    lx_set_mode(CUR_LEX(p), LX_M_NOQ);

    return 0;
}

[[nodiscard, maybe_unused]]
static int parse_noq(ps_segment *seg, ps_parse *p) {
    assert(seg && p);
    assert(CUR_LEX(p)->mode == LX_M_NOQ);

    *seg = (ps_segment){
        .atoms.allo = p->ast->allo,
        .quote = PS_Q_NONE,
    };

    bool done = false;

    while (!done && lx_is_word(p->tok.kind)) {
        switch (p->tok.kind) {
        case LX_TOK_CMDSUB:
            if (parse_cmdsub(linc_array_push(&seg->atoms), p) == -1)
                return -1;
            break;
        case LX_TOK_PROCSUB:
            if (parse_procsub(linc_array_push(&seg->atoms), p) == -1)
                return -1;
            break;
        case LX_TOK_TEXT:
            if (parse_text(linc_array_push(&seg->atoms), p) == -1)
                return -1;
            break;
        case LX_TOK_BACKSL:
            if (parse_escape(linc_array_push(&seg->atoms), p) == -1)
                return -1;
            break;
        case LX_TOK_VAR:
            if (parse_var(linc_array_push(&seg->atoms), p) == -1)
                return -1;
            break;
        default:
            done = true;
            break;
        }
    }

    /* Word needs to end with delim */
    if (lx_is_word(p->tok.kind)) {
        err_tok(p);
        return -1;
    }

    /* If it was a space, skip it */
    if (p->tok.kind == LX_TOK_SPACE)
        if (tok_advance(p) == -1)
            return -1;

    return 0;
}

[[nodiscard, maybe_unused]]
static int parse_full_word(ps_word *word, ps_parse *p) {
    *word = (ps_word){
        .segments.allo = p->ast->allo
    };

    if (!lx_is_word(p->tok.kind)) {
        err_tok(p);
        return -1;
    }

    while (lx_is_word(p->tok.kind)) {
        switch (p->tok.kind) {
        case LX_TOK_DBLQ:
            if (parse_dblq(linc_array_push(&word->segments), p) == -1)
                return -1;
            break;
        case LX_TOK_SGLQ:
            if (parse_sglq(linc_array_push(&word->segments), p) == -1)
                return -1;
            break;
        default:
            if (parse_noq(linc_array_push(&word->segments), p) == -1)
                return -1;
            break;
        }
    }

    return 0;
}

[[nodiscard]]
static int parse_word(ps_word *word, ps_parse *p) {
    *word = (ps_word){ .segments.allo = p->ast->allo };

    if (!lx_is_word(p->tok.kind)) {
        err_tok(p);
        return -1;
    }

    copy_word(word, &p->tok, p);

    if (tok_advance(p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
static int parse_redir(ps_redir *redir, ps_parse *p) {
    *redir = (ps_redir){0};

    if (p->tok.kind == LX_TOK_IO_NUM) {
        redir->io_num = p->tok.io_num;
        if (tok_advance(p) == -1)
            return -1;
    } else if (lx_is_redir(p->tok.kind)) {
        redir->io_num = lx_default_redir_fd(p->tok.kind);
    } else {
        err_tok(p);
        return -1;
    }

    if (p->tok.kind == LX_TOK_APPEND)
        redir->append = true;

    if (p->tok.kind == LX_TOK_FD_IN || p->tok.kind == LX_TOK_RDR_IN)
        redir->rdr_in = true;

    if (p->tok.kind == LX_TOK_FD_IN || p->tok.kind == LX_TOK_FD_OUT)
        redir->fd_dup = true;

    if (p->tok.kind == LX_TOK_RDR_EXCL)
        redir->no_clob = true;

    if (p->tok.kind == LX_TOK_RDR_IO)
        redir->in_out = true;

    if (tok_advance(p) == -1)
        return -1;

    if (parse_word(&redir->target, p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
static int parse_bgroup(ps_cmd *cmd, ps_parse *p) {
    cmd->kind = PS_CMD_BGROUP;
    cmd->bgroup = (ps_ast){
        .allo = p->ast->allo,
        .chains.allo = p->ast->allo,
    };

    if (parse_astd(&cmd->bgroup, LX_TOK_LBRACE, LX_TOK_RBRACE, p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
static int parse_subsh(ps_cmd *cmd, ps_parse *p) {
    cmd->kind = PS_CMD_SUBSH;
    cmd->subsh = (ps_ast){
        .allo = p->ast->allo,
        .chains.allo = p->ast->allo,
    };

    if (parse_astd(&cmd->subsh, LX_TOK_LPAREN, LX_TOK_RPAREN, p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
static int parse_if_part(ps_if_part *part, ps_parse *p) {
    *part = (ps_if_part){
        .cond.allo = p->ast->allo,
        .cond.chains.allo = p->ast->allo,
        .body.allo = p->ast->allo,
        .body.chains.allo = p->ast->allo
    };

    if (!lx_is_word(p->tok.kind) || (p->tok.spec != LX_SP_IF &&
            p->tok.spec != LX_SP_ELSE)) {
        err_tok(p);
        return -1;
    }

    if (p->tok.spec == LX_SP_ELSE)
        if (tok_advance(p) == -1)
            return -1;

    if (lx_is_word(p->tok.kind) && p->tok.spec == LX_SP_IF) {
        if (tok_advance(p) == -1)
            return -1;
        part->has_cond = true;

        if (parse_ast(&part->cond, LXSET(LX_TOK_LBRACE), p) == -1)
            return -1;
    }

    if (parse_astd(&part->body, LX_TOK_LBRACE, LX_TOK_RBRACE, p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
static int parse_if(ps_cmd *cmd, ps_parse *p) {
    if (!lx_is_word(p->tok.kind) || p->tok.spec != LX_SP_IF) {
        err_tok(p);
        return -1;
    }

    cmd->kind = PS_CMD_IF;
    cmd->if_st = (ps_if){
        .parts = { .allo = p->ast->allo, },
    };

    bool on_first = true;
    bool found_final = false;

    while (lx_is_word(p->tok.kind) && (p->tok.spec == LX_SP_IF ||
                p->tok.spec == LX_SP_ELSE)) {
        if (found_final) {
            err_tok(p);
            return -1;
        }

        if (!on_first && p->tok.spec == LX_SP_IF) {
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

[[nodiscard]]
static int parse_while(ps_cmd *cmd, ps_parse *p) {
    if (!lx_is_word(p->tok.kind) || p->tok.spec != LX_SP_WHILE) {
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

    if (tok_advance(p) == -1)
        return -1;

    if (parse_ast(&cmd->while_st.cond, LXSET(LX_TOK_LBRACE), p) == -1)
        return -1;

    if (parse_astd(&cmd->while_st.body, LX_TOK_LBRACE, LX_TOK_RBRACE, p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
static int parse_for(ps_cmd *cmd, ps_parse *p) {
    if (p->tok.spec != LX_SP_FOR) {
        err_tok(p);
        return -1;
    }

    if (tok_expect(LX_TOK_TEXT, p) == -1)
        return -1;

    cmd->kind = PS_CMD_FOR;
    cmd->for_st = (ps_for){
        .ind = { .segments.allo = p->ast->allo, },
        .vals = { .allo = p->ast->allo, },
        .body = { .allo = p->ast->allo, .chains.allo = p->ast->allo, },
    };

    bool invalid_ind = (
        lx_is_word(p->tok.kind) && (p->tok.parts.size != 1 ||
        p->tok.parts.data[0].quote != LX_M_NOQ)
    );

    if (invalid_ind)
        err_tok(p);

    if (parse_word(&cmd->for_st.ind, p) == -1)
        return -1;

    if (invalid_ind)
        return -1;

    if (p->tok.spec != LX_SP_IN) {
        err_tok(p);
        return -1;
    }

    if (tok_advance(p) == -1)
        return -1;

    while (lx_is_word(p->tok.kind)) {
        ps_word *word = linc_array_push(&cmd->for_st.vals);
        if (parse_word(word, p) == -1)
            return -1;
    }

    if (eat_newlines(p) == -1)
        return -1;

    if (parse_astd(&cmd->for_st.body, LX_TOK_LBRACE, LX_TOK_RBRACE, p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
static int parse_func(ps_cmd *cmd, ps_parse *p) {
    if (p->tok.spec != LX_SP_SIMPLE) {
        err_tok(p);
        return -1;
    }

    lx_part *part = &p->tok.parts.data[0];

    cmd->kind = PS_CMD_FUNC;
    cmd->ast = p->ast;
    cmd->func = (ps_func){
        .name = strndup_alloc(part->start, SPANLEN(part), &p->ast->allo),
        .body = { .allo = p->ast->allo, .chains.allo = p->ast->allo },
    };

    if (tok_expect(LX_TOK_TEXT, p) == -1)
        return -1;

    if (tok_expect(LX_TOK_LPAREN, p) == -1)
        return -1;

    if (tok_expect(LX_TOK_RPAREN, p) == -1)
        return -1;

    if (eat_newlines(p) == -1)
        return -1;

    if (parse_astd(&cmd->func.body, LX_TOK_LBRACE, LX_TOK_RBRACE, p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
static int parse_case(ps_switch *switch_st, ps_parse *p) {
    ps_case *case_st = linc_array_push(&switch_st->cases);
    *case_st = (ps_case){
        .body.allo = p->ast->allo,
        .body.chains.allo = p->ast->allo,
        .patterns.allo = p->ast->allo,
    };

    if (p->tok.spec != LX_SP_CASE) {
        err_tok(p);
        return -1;
    }

    if (tok_advance(p) == -1)
        return -1;

    while (lx_is_word(p->tok.kind)) {
        ps_word *pattern = linc_array_push(&case_st->patterns);
        *pattern = (ps_word){
            .segments.allo = p->ast->allo,
        };

        if (parse_word(pattern, p) == -1)
            return -1;
    }

    if (end_cmd(p) == -1)
        return -1;

    if (parse_ast(&case_st->body, LXSET(LX_TOK_RBRACE, LX_SP_CASE), p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
static int parse_switch(ps_cmd *cmd, ps_parse *p) {
    if (p->tok.spec != LX_SP_SWITCH) {
        err_tok(p);
        return -1;
    }

    cmd->kind = PS_CMD_SWITCH;
    cmd->switch_st = (ps_switch){
        .cases.allo = p->ast->allo,
    };

    if (tok_expect(LX_TOK_TEXT, p) == -1)
        return -1;

    if (parse_word(&cmd->switch_st.expr, p) == -1)
        return -1;

    if (tok_expect(LX_TOK_LBRACE, p) == -1)
        return -1;

    if (eat_newlines(p) == -1)
        return -1;

    while (p->tok.spec == LX_SP_CASE)
        if (parse_case(&cmd->switch_st, p) == -1)
            return -1;

    if (tok_expect(LX_TOK_RBRACE, p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
static bool is_simple(ps_parse *p) {
    return lx_is_word(p->tok.kind) || lx_is_redir(p->tok.kind)
                                   || p->tok.kind == LX_TOK_IO_NUM;
}

[[nodiscard]]
static int parse_simple(ps_cmd *cmd, ps_parse *p) {
    if (!is_simple(p)) {
        err_tok(p);
        return -1;
    }

    while (is_simple(p)) {
        if (lx_is_redir(p->tok.kind) || p->tok.kind == LX_TOK_IO_NUM) {
            if (parse_redir(linc_array_push(&cmd->redirs), p) == -1)
                return -1;
        } else if (lx_is_word(p->tok.kind)) {
            if (parse_word(linc_array_push(&cmd->simple.words), p) == -1)
                return -1;
        }
    }

    return 0;
}

[[nodiscard]]
static bool is_special(ps_parse *p) {
    return (lx_is_word(p->tok.kind) && p->tok.spec != LX_SP_NONE
                                    && p->tok.spec != LX_SP_SIMPLE);

    // return (p->tok.kind == LX_TOK_TEXT &&
    //         lx_get_spec(p->tok.start, SPANLEN(&p->tok)) != LX_SP_NONE);
}

[[nodiscard]]
static int parse_special(ps_cmd *cmd, ps_parse *p) {
    if (!is_special(p)) {
        err_tok(p);
        return -1;
    }

    switch (p->tok.spec) {
    case LX_SP_IF:     return parse_if(cmd, p);
    case LX_SP_WHILE:  return parse_while(cmd, p);
    case LX_SP_FOR:    return parse_for(cmd, p);
    case LX_SP_SWITCH: return parse_switch(cmd, p);
    case LX_SP_CASE:
    case LX_SP_NEGATE:
    case LX_SP_IN:
    case LX_SP_ELSE:
        err_tok(p);
        return -1;
    default:
        assert(false && "unexpected command type");
    }
}

[[nodiscard]]
static int parse_cmd(ps_cmd *cmd, ps_parse *p) {
    *cmd = (ps_cmd){
        .simple.words.allo = p->ast->allo,
        .redirs.allo = p->ast->allo,
        .i = p->tok.i
    };

    if (p->opts.aliases) {
        char *value;
        if (try_get_alias(&value, p) == -1)
            return -1;
        if (value && push_source(value, p) == -1)
            return -1;
    }

    if (p->tok.kind == LX_TOK_LPAREN) {
        if (parse_subsh(cmd, p) == -1)
            return -1;
    } else if (p->tok.kind == LX_TOK_LBRACE) {
        if (parse_bgroup(cmd, p) == -1)
            return -1;
    } else if (is_func(p)) {
        if (parse_func(cmd, p) == -1)
            return -1;
    } else if (is_special(p)) {
        if (parse_special(cmd, p) == -1)
            return -1;
    } else if (is_simple(p)) {
        if (parse_simple(cmd, p) == -1)
            return -1;
    } else {
        err_tok(p);
        return -1;
    }

    /* For any trailing redirects on non simple commands */
    while (lx_is_redir(p->tok.kind) || p->tok.kind == LX_TOK_IO_NUM)
        if (parse_redir(linc_array_push(&cmd->redirs), p) == -1)
            return -1;

    return 0;
}

[[nodiscard]]
static int parse_pline(ps_andor *andor, ps_parse *p) {
    bool negate_index = false;

    andor->pline = (ps_pline){ .cmds.allo = p->ast->allo };
    andor->i = p->tok.i;
    andor->pline.i = p->tok.i;

    while (p->tok.kind == LX_TOK_TEXT && p->tok.spec == LX_SP_NEGATE) {
        negate_index = true;
        andor->pline.negated = !andor->pline.negated;
        if (tok_advance(p) == -1)
            return -1;
    }

    ps_cmd *cmd = linc_array_push(&andor->pline.cmds);
    if (parse_cmd(cmd, p) == -1)
        return -1;

    if (!negate_index) {
        /* we might have expanded an alias with leading white space */
        andor->i = cmd->i;
        andor->pline.i = cmd->i;
    }

    while (p->tok.kind == LX_TOK_PIPE) {
        if (tok_advance(p) == -1)
            return -1;
        if (eat_newlines(p) == -1)
            return -1;

        cmd = linc_array_push(&andor->pline.cmds);
        if (parse_cmd(cmd, p) == -1)
            return -1;
    }

    return 0;
}

[[nodiscard]]
static int parse_chain(ps_chain *chain, ps_parse *p) {
    *chain = (ps_chain){
        .andors.allo = p->ast->allo,
        .i = p->tok.i,
    };

    ps_andor *andor = linc_array_push(&chain->andors);
    *andor = (ps_andor){ .op = PS_NO_IF };
    if (parse_pline(andor, p) == -1)
        return -1;

    chain->i = andor->i;

    while (true) {
        if (p->tok.kind == LX_TOK_AND_IF) {
            if (tok_advance(p) == -1)
                return -1;
            andor = linc_array_push(&chain->andors);
            *andor = (ps_andor){ .op = PS_AND_IF, };
        } else if (p->tok.kind == LX_TOK_OR_IF) {
            if (tok_advance(p) == -1)
                return -1;
            andor = linc_array_push(&chain->andors);
            *andor = (ps_andor){ .op = PS_OR_IF };
        } else {
            break;
        }

        if (eat_newlines(p) == -1)
            return -1;

        if (parse_pline(andor, p) == -1)
            return -1;
    }

    if (p->tok.kind == LX_TOK_AMPER) {
        chain->bg = true;
        if (tok_advance(p) == -1)
            return -1;
    }

    return 0;
}

[[nodiscard]]
static bool found_delim(int delims[], ps_parse *p) {
    for (int *delim = delims; *delim != -1; ++delim) {
        if (*delim >= LX_SP_FIRST && *delim <= LX_SP_LAST) {
            if (*delim == (int)p->tok.spec)
                return true;
        } else {
            if (*delim == (int)p->tok.kind)
                return true;
        }
    }

    return false;
}

[[nodiscard]]
static int parse_ast(ps_ast *ast, int delims[], ps_parse *p) {
    if (eat_newlines(p) == -1)
        return -1;

    while (true) {
        ps_chain *chain = linc_array_push(&ast->chains);
        if (parse_chain(chain, p) == -1)
            return -1;

        bool found_sep = false;

        if (p->tok.kind == LX_TOK_SEMI) {
            if (tok_advance(p) == -1)
                return -1;
            found_sep = true;
        }

        while (p->tok.kind == LX_TOK_NL) {
            if (tok_advance(p) == -1)
                return -1;
            found_sep = true;
        }

        if (found_delim(delims, p))
            break;

        if (!found_sep) {
            err_tok(p);
            return -1;
        }
    }

    return 0;
}

[[nodiscard]]
static int parse_astd(ps_ast *ast, lx_kind a, lx_kind b, ps_parse *p) {
    if (tok_expect(a, p) == -1)
        return -1;

    if (parse_ast(ast, LXSET(b), p) == -1)
        return -1;

    if (tok_expect(b, p) == -1)
        return -1;

    return 0;
}

ps_parse ps_create(const char *src, size_t n, ps_opt popts) {
    assert(src);

    return (ps_parse){
        .opts = popts,
        .line_n = 1,
        .need_tok = true,
        .l = lx_create(src, n),
    };
}

[[nodiscard]]
static int parse_single(ps_parse *p) {
    ps_chain *chain = linc_array_push(&p->ast->chains);

    if (parse_chain(chain, p) == PS_ERROR)
        if (!p->opts.cont_on_err)
            return PS_ERROR;

    if (p->tok.kind == LX_TOK_EOF)
        return PS_OK;

    if (end_cmd(p) == -1 && !p->opts.cont_on_err)
        return PS_ERROR;

    return PS_OK;
}

[[nodiscard]]
static int parse_all(ps_parse *p) {
    while (p->opts.parse_all && p->tok.kind != LX_TOK_EOF) {
        if (parse_ast(p->ast, LXSET(LX_TOK_EOF), p) == -1) {
            if (!p->opts.cont_on_err)
                return PS_ERROR;

            if (p->tok.kind != LX_TOK_EOF)
                if (tok_advance(p) == -1)
                    return -1;

            continue;
        }

        if (p->tok.kind != LX_TOK_EOF) {
            err_tok(p);

            if (!p->opts.cont_on_err)
                return PS_ERROR;

            if (tok_advance(p) == -1)
                return PS_ERROR;
        }
    }

    return PS_OK;
}

int ps_next(ps_parse *p, ps_ast **ast) {
    assert(p && ast);

    p->ast = ast_create();

    *linc_array_push(&p->ast->srcs) = (ps_src){
        .l = p->l,
    };

    if (tok_advance(p) == -1)
        goto fail;

    if (eat_newlines(p) == -1)
        goto fail;

    if (p->tok.kind == LX_TOK_EOF) {
        ast_release(p->ast);
        return PS_NONE;
    }

    if (p->opts.parse_all) {
        if (parse_all(p) == -1)
            goto fail;
    } else {
        if (parse_single(p) == -1)
            goto fail;
    }

    p->l = *CUR_LEX(p);
    p->l.cur_ch = p->tok.start;
    *ast = p->ast;
    return PS_OK;

fail:
    if (!p->opts.cont_on_err) {
        ast_release(p->ast);
        return PS_ERROR;
    } else {
        p->l = *CUR_LEX(p);
        p->l.cur_ch = p->tok.start;
        *ast = p->ast;
        return PS_OK;
    }
}
