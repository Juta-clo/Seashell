#include "parser.h"
#include "arena.h"
#include "linc/array.h"
#include "utils.h"
#include "ast.h"

#define TOK_ADV_WS   1

#define PS_RESULT(_status) \
    ((ps_result){ \
        .status = PS_STATUS_##_status, \
    })
#define ERR(_result) \
    (_result.status == PS_STATUS_ERROR)

#define SRC(_p) \
    (*((_p)->ast->source))
#define LEX(_p) \
    ((_p)->ast->source->l)

#define PUSH(_array) \
    linc_array_push((_array))

#define ATOM(_type, _part) \
    ({ \
        ps_atom *atom = PUSH(&(_part)->atoms); \
        *atom = (ps_atom){ \
            .type = PS_ATOM_##_type \
        }; \
        atom; \
    })

#define PEEK(_p, ...) \
    (lx_peek_tok(&LEX(_p), (int){__VA_OPT__(__VA_ARGS__)}))
#define AT(_p, ...) \
    (TOKIN(PEEK(_p).kind, __VA_ARGS__))
#define EAT_ALL(_p, ...) \
    do { while (AT(_p, __VA_ARGS__)) tok_advance(_p, 0); } while (false)
#define EAT(_p, ...) \
    do { if (AT(_p, __VA_ARGS__)) tok_advance(_p, 0); } while (false)

#define PS_DEF_CTX(_func, _node_type, _type, _arg, _ctx_type, _ctx_arg) \
    static ps_result _func##_impl( \
        _type *_arg, \
        _ctx_type _ctx_arg, \
        ps_parse *p \
    ); \
    \
    [[nodiscard]] \
    static ps_result _func(_type *_arg, _ctx_type _ctx_arg, ps_parse *p) { \
        assert(_arg && p); \
        \
        ps_instr_ctx ctx = { \
            .node_str = #_node_type, \
            .node_type = PS_NODE_##_node_type, \
            .span = &(_arg)->span, \
        }; \
        \
        parse_enter(&ctx, p); \
        ctx.result = _func##_impl(_arg, _ctx_arg, p); \
        parse_exit(&ctx, p); \
        return ctx.result; \
    } \
    \
    static ps_result _func##_impl( \
        _type *_arg, \
        _ctx_type _ctx_arg, \
        ps_parse *p \
    ) \

#define PS_DEF(_func, _node_type, _type, _arg) \
    static ps_result _func##_impl(_type *_arg, ps_parse *p); \
    \
    [[nodiscard]] \
    static ps_result _func(_type *_arg, ps_parse *p) { \
        assert(_arg && p); \
        \
        ps_instr_ctx ctx = { \
            .node_str = #_node_type, \
            .node_type = PS_NODE_##_node_type, \
            .span = &(_arg)->span, \
        }; \
        \
        parse_enter(&ctx, p); \
        ctx.result = _func##_impl(_arg, p); \
        parse_exit(&ctx, p); \
        return ctx.result; \
    } \
    \
    static ps_result _func##_impl(_type *_arg, ps_parse *p) \

static void read_hdoc(ps_parse *p);
static void err_tok(ps_parse *p);
static bool recover_to_delim(int delims[], ps_parse *p);
static void tok_advance(ps_parse *p, uint64_t flags);
static int tok_expect(lx_kind kind, uint64_t flags, ps_parse *p);

static ps_result parse_chain(ps_chain *chain, ps_parse *p);

static ps_result parse_ast(
    ps_ast *ast,
    int delims[],
    ps_parse *p
);

static ps_result parse_ast_delim(
    ps_ast *ast,
    int delims[],
    bool skip_ws,
    ps_parse *p
);

static ps_result parse_ast_pair(
    ps_ast *ast,
    lx_kind a,
    lx_kind b,
    bool skip_ws,
    ps_parse *p
);

static void start_span(ps_span *span, ps_parse *p) {
    span->start = PEEK(p).start;
    span->i = PEEK(p).i;
}

static void end_span(ps_span *span, ps_parse *p) {
    span->end = PEEK(p).end;
    span->n = span->end - span->start;
}

static ps_span make_tok_span(ps_parse *p) {
    lx_tok tok = PEEK(p);

    ps_span span = {
        .start = tok.start,
        .end = tok.end,
        .i = lx_get_i(&LEX(p)),
        .n = TOKLEN(tok),
    };

    return span;
}

static void parse_exit(ps_instr_ctx *ctx, ps_parse *p) {
    assert(p);

    linc_array_delete(&p->node_stack, p->node_stack.size - 1, 1);

    if (ctx->result.status == PS_STATUS_ERROR && !p->last_err)
        err_tok(p);

    if (p->opts.node_cb) {
        p->opts.node_cb(&(ps_node_ctx){
            .action_type = PS_NODE_EXIT,
            .node_type = ctx->node_type,
            .node_str = ctx->node_str,
            .status = ctx->result.status,
            .tok = PEEK(p),
            .mode = LEX(p).mode,
        }, p->opts.node_user);
    }
}

static void parse_enter(ps_instr_ctx *ctx, ps_parse *p) {
    assert(p);

    *PUSH(&p->node_stack) = ctx->node_type;

    if (p->opts.node_cb) {
        p->opts.node_cb(&(ps_node_ctx){
            .action_type = PS_NODE_ENTER,
            .node_type = ctx->node_type,
            .node_str = ctx->node_str,
            .tok = PEEK(p),
            .mode = LEX(p).mode,
        }, p->opts.node_user);
    }
}

static void try_trace_tok(ps_node_action type, ps_parse *p) {
    assert(type == PS_NODE_ERROR || type == PS_NODE_ADVANCE ||
           type == PS_NODE_MODE);

    if (p->opts.node_cb) {
        p->opts.node_cb(&(ps_node_ctx){
            .action_type = type,
            .node_type = *ARRLAST(&p->node_stack),
            .tok = PEEK(p),
            .ntok = PEEK(p, 1),
            .mode = LEX(p).mode,
            .recovering = p->recovering,
        }, p->opts.node_user);
    }
}

static void change_lex(lx_mode m, ps_parse *p) {
    lx_set_mode(&LEX(p), m);
    try_trace_tok(PS_NODE_MODE, p);
}

static void err_ctx(ps_err_ctx *ctx, ps_parse *p) {
    assert(p && ctx);

    lx_tok err_tok = PEEK(p);
    int lines = SRC(p).nl_cnt + 1;
    lx_lex l = lx_create(LEX(p).src, LEX(p).src_n);
    lx_tok tp = {0};

    lx_set_mode(&l, LX_M_LINES);
    *ctx = (ps_err_ctx){
        .err_tok = err_tok,
        .line_n = 1,
        .col_start = 1,
        .col_end = 1,
    };

    for (int line_n = 1; line_n <= lines;) {
        lx_tok t = lx_next(&l);

        if (t.kind == LX_TOK_EOF)
            break;

        if (t.kind == LX_TOK_NL)
            ++line_n;

        if (t.start <= err_tok.start && t.end >= err_tok.end) {
            bool eof_nl = err_tok.kind == LX_TOK_EOF && t.kind == LX_TOK_NL;

            if (t.kind == LX_TOK_NL && tp.kind == LX_TOK_TEXT)
                t = tp;

            ctx->line_tok = t;
            ctx->line_n = line_n;
            ctx->col_start = err_tok.i - t.i;
            ctx->col_end = (err_tok.i + err_tok.n) - t.i;

            if (eof_nl) {
                --ctx->col_start;
                --ctx->col_end;
            }

            break;
        }

        tp = t;
    }
}

static void err_tok(ps_parse *p) {
    if (!p->recovering)
        try_trace_tok(PS_NODE_ERROR, p);

    p->had_err = true;
    p->last_err = true;

    ps_err_ctx ctx = {0};
    err_ctx(&ctx, p);

    if (p->opts.err_cb)
        p->opts.err_cb(&ctx, p->opts.err_user);
}

[[nodiscard]]
static bool is_func(ps_parse *p) {
    if (!AT(p, LX_TOK_TEXT))
        return false;
    if (lx_peek_tok(&LEX(p), 1).kind != LX_TOK_LPAREN)
        return false;
    if (lx_peek_tok(&LEX(p), 2).kind != LX_TOK_RPAREN)
        return false;

    return true;
}

static void tok_advance(ps_parse *p, uint64_t flags) {
    if (AT(p, LX_TOK_NL) && LEX(p).mode != LX_M_HDOC) {
        while (p->pend_hdocs.size > 0) {
            read_hdoc(p);
            linc_array_delete(&p->pend_hdocs, 0, 1);
        }
    }

    p->last_end = PEEK(p).end;
    try_trace_tok(PS_NODE_ADVANCE, p);

    if (!AT(p, LX_TOK_SPACE)) {
        ps_tok_info *tinfo = PUSH(&p->ast->toks);

        *tinfo = (ps_tok_info){
            .tok = PEEK(p),
            .mode = LEX(p).mode,
            .err_tok = p->last_err,
        };

        p->last_err = false;
    }

    lx_next(&LEX(p));

    if (AT(p, LX_TOK_SPACE) && !(flags & TOK_ADV_WS))
        tok_advance(p, flags);
}

[[nodiscard]]
static int tok_expect(lx_kind kind, uint64_t flags, ps_parse *p) {
    if (!AT(p, kind))
        return -1;

    tok_advance(p, flags);

    return 0;
}

[[nodiscard]]
static lx_special get_special(ps_parse *p) {
    if (!AT(p, LX_TOK_TEXT))
        return LX_SP_NONE;

    return lx_get_spec(PEEK(p).start, TOKLEN(PEEK(p)));
}

PS_DEF(parse_text, TEXT, ps_text, text) {
    assert(AT(p, LX_TOK_TEXT, LX_TOK_TILDE));

    *text = (ps_text){
        .span = make_tok_span(p),
    };

    tok_advance(p, TOK_ADV_WS);
    return PS_RESULT(OK);
}

PS_DEF(parse_escape, ESCAPE, ps_esc, esc) {
    assert(AT(p, LX_TOK_BACKSL));

    *esc = (ps_esc){
        .span = make_tok_span(p),
    };

    tok_advance(p, TOK_ADV_WS);
    return PS_RESULT(OK);
}

PS_DEF(parse_var, VAR, ps_var, var) {
    assert(AT(p, LX_TOK_VAR));

    *var = (ps_var){
        .span =  make_tok_span(p),
    };

    tok_advance(p, TOK_ADV_WS);
    return PS_RESULT(OK);
}

PS_DEF(parse_tilde, TILDE, ps_home, home) {
    assert(AT(p, LX_TOK_TILDE));

    *home = (ps_home){
        .span = make_tok_span(p),
    };

    tok_advance(p, TOK_ADV_WS);
    return PS_RESULT(OK);
}

PS_DEF(parse_cmdsub, CMDSUB, ps_cmdsub, cmdsub) {
    assert(AT(p, LX_TOK_CMDSUB));

    *cmdsub = (ps_cmdsub){0};

    return (parse_ast_pair(
        &cmdsub->body,
        LX_TOK_CMDSUB,
        LX_TOK_RPAREN,
        false, p
    ));
}

PS_DEF(parse_procsub, PROCSUB, ps_procsub, procsub) {
    assert(AT(p, LX_TOK_PROCSUB));

    *procsub = (ps_procsub){0};

    return (parse_ast_pair(
        &procsub->body,
        LX_TOK_PROCSUB,
        LX_TOK_RPAREN,
        false, p
    ));
}

PS_DEF(parse_dblq, DBLQ, ps_part, part) {
    assert(AT(p, LX_TOK_DBLQ));

    *part = (ps_part){
        .atoms.allo = p->ast->allo,
        .quote = PS_Q_DOUBLE,
    };

    start_span(&part->span, p);
    change_lex(LX_M_DBLQ, p);
    tok_advance(p, TOK_ADV_WS);

    bool done = false;

    while (!done && lx_is_word(PEEK(p).kind)) {
        switch (PEEK(p).kind) {
        case LX_TOK_CMDSUB:
            if (ERR(parse_cmdsub(&ATOM(CMDSUB, part)->cmdsub, p)))
                goto fail;
            break;
        case LX_TOK_PROCSUB:
            if (ERR(parse_procsub(&ATOM(PROCSUB, part)->procsub, p)))
                goto fail;
            break;
        case LX_TOK_TEXT:
            if (ERR(parse_text(&ATOM(TEXT, part)->text, p)))
                goto fail;
            break;
        case LX_TOK_BACKSL:
            if (ERR(parse_escape(&ATOM(ESCAPE, part)->esc, p)))
                goto fail;
            break;
        case LX_TOK_VAR:
            if (ERR(parse_var(&ATOM(VAR, part)->var, p)))
                goto fail;
            break;
        default:
            done = true;
            break;
        }
    }

    if (!AT(p, LX_TOK_DBLQ))
        goto fail;

    end_span(&part->span, p);
    change_lex(LX_M_NOQ, p);
    tok_advance(p, TOK_ADV_WS);

    return PS_RESULT(OK);

fail:
    if (!p->opts.cont_on_err) {
        end_span(&part->span, p);
        change_lex(LX_M_NOQ, p);
        return PS_RESULT(ERROR);
    }

    bool found_delim = recover_to_delim(LXSET(LX_TOK_DBLQ), p);

    if (found_delim) {
        end_span(&part->span, p);
        change_lex(LX_M_NOQ, p);
        tok_advance(p, TOK_ADV_WS);
    } else {
        err_tok(p);
        end_span(&part->span, p);
        change_lex(LX_M_NOQ, p);
    }

    return PS_RESULT(OK);
}

PS_DEF(parse_sglq, SGLQ, ps_part, part) {
    assert(AT(p, LX_TOK_SGLQ));

    *part = (ps_part){
        .atoms.allo = p->ast->allo,
        .quote = PS_Q_SINGLE,
    };

    start_span(&part->span, p);
    change_lex(LX_M_SGLQ, p);
    tok_advance(p, 0);

    if (AT(p, LX_TOK_TEXT))
        if (ERR(parse_text(&ATOM(TEXT, part)->text, p)))
            goto fail;

    if (!AT(p, LX_TOK_SGLQ))
        goto fail;

    end_span(&part->span, p);
    change_lex(LX_M_NOQ, p);
    tok_advance(p, TOK_ADV_WS);

    return PS_RESULT(OK);

fail:
    if (!p->opts.cont_on_err) {
        end_span(&part->span, p);
        change_lex(LX_M_NOQ, p);
        return PS_RESULT(ERROR);
    }

    bool found_delim = recover_to_delim(LXSET(LX_TOK_SGLQ), p);

    if (found_delim) {
        end_span(&part->span, p);
        change_lex(LX_M_NOQ, p);
        tok_advance(p, TOK_ADV_WS);
    } else {
        err_tok(p);
        end_span(&part->span, p);
        change_lex(LX_M_NOQ, p);
    }

    return PS_RESULT(OK);
}

[[nodiscard]]
static bool can_expand_tilde(ps_part *part, bool has_parts, ps_parse *p) {
    if (has_parts || part->atoms.size != 0)
        return false;

    lx_tok t = lx_peek_tok(&LEX(p), 1);

    if (t.kind == LX_TOK_TEXT)
        return *t.start == '/';

    return (!lx_is_word(t.kind));
}

PS_DEF_CTX(parse_noq, NOQ, ps_part, part, bool, has_parts) {
    assert(lx_is_word(PEEK(p).kind));

    *part = (ps_part){
        .atoms.allo = p->ast->allo,
        .quote = PS_Q_NONE,
    };

    start_span(&part->span, p);

    ps_result result = PS_RESULT(ERROR);
    bool done = false;

    while (!done && lx_is_word(PEEK(p).kind)) {
        switch (PEEK(p).kind) {
        case LX_TOK_CMDSUB:
            if (ERR(parse_cmdsub(&ATOM(CMDSUB, part)->cmdsub, p)))
                goto done;
            break;
        case LX_TOK_PROCSUB:
            if (ERR(parse_procsub(&ATOM(PROCSUB, part)->procsub, p)))
                goto done;
            break;
        case LX_TOK_TEXT:
            if (ERR(parse_text(&ATOM(TEXT, part)->text, p)))
                goto done;
            break;
        case LX_TOK_BACKSL:
            if (ERR(parse_escape(&ATOM(ESCAPE, part)->esc, p)))
                goto done;
            break;
        case LX_TOK_VAR:
            if (ERR(parse_var(&ATOM(VAR, part)->var, p)))
                goto done;
            break;
        case LX_TOK_TILDE:
            if (can_expand_tilde(part, has_parts, p)) {
                if (ERR(parse_tilde(&ATOM(HOME, part)->home, p)))
                    goto done;
            } else {
                if (ERR(parse_text(&ATOM(TEXT, part)->text, p)))
                    goto done;
            }
            break;
        default:
            done = true;
            break;
        }
    }

    result.status = PS_STATUS_OK;

done:
    part->span.end = p->last_end;
    part->span.n = part->span.end - part->span.start;
    return result;
}

PS_DEF(parse_word, WORD, ps_word, word) {
    assert(lx_is_word(PEEK(p).kind));

    *word = (ps_word){
        .parts.allo = p->ast->allo,
    };

    start_span(&word->span, p);

    while (lx_is_word(PEEK(p).kind)) {
        switch (PEEK(p).kind) {
        case LX_TOK_DBLQ:
            if (ERR(parse_dblq(PUSH(&word->parts), p)))
                goto fail;
            break;
        case LX_TOK_SGLQ:
            if (ERR(parse_sglq(PUSH(&word->parts), p)))
                goto fail;
            break;
        default:
            bool has_parts = (word->parts.size != 0);
            if (ERR(parse_noq(PUSH(&word->parts), has_parts, p)))
                goto fail;
            break;
        }
    }

    assert(!lx_is_word(PEEK(p).kind));

    word->span.end = p->last_end;
    word->span.n = word->span.end - word->span.start;

    /* If it was a space, skip it */
    if (PEEK(p).kind == LX_TOK_SPACE)
        tok_advance(p, 0);

    return PS_RESULT(OK);

fail:
    if (!p->opts.cont_on_err)
        return PS_RESULT(ERROR);

    while (lx_is_word(PEEK(p).kind))
        tok_advance(p, TOK_ADV_WS);

    end_span(&word->span, p);
    return PS_RESULT(ERROR);
}

[[nodiscard]]
static bool is_io_num(ps_parse *p) {
    if (!AT(p, LX_TOK_TEXT))
        return false;

    if (!lx_is_redir(lx_peek_tok(&LEX(p), 1).kind))
        return false;

    for (const char *c = PEEK(p).start; c != PEEK(p).end; ++c)
        if (*c < 48 || *c > 57)
            return false;

    return true;
}

static bool hdoc_match(ps_word *delim, ps_parse *p) {
    return (
        PEEK(p).n == delim->span.n &&
        strncmp(PEEK(p).start, delim->span.start, delim->span.n) == 0
    );
}

static void read_hdoc(ps_parse *p) {
    ps_hdoc *hdoc = p->pend_hdocs.data[0];
    ps_word *delim = &hdoc->delim;

    change_lex(LX_M_HDOC, p);
    tok_advance(p, 0);

    while (!AT(p, LX_TOK_EOF)) {
        if (AT(p, LX_TOK_TEXT)) {
            *PUSH(&hdoc->lines) = (ps_atom){
                .type = PS_ATOM_TEXT,
                .text.span = make_tok_span(p),
            };

            if (hdoc_match(delim, p)) {
                hdoc->delim_found = true;
                break;
            }
        } else if (AT(p, LX_TOK_NL)) {
            *PUSH(&hdoc->lines) = (ps_atom){
                .type = PS_ATOM_TEXT,
                .text.span = make_tok_span(p),
            };
        }

        tok_advance(p, 0);
    }

    if (AT(p, LX_TOK_TEXT))
        tok_advance(p, 0);

    change_lex(LX_M_NOQ, p);
}

PS_DEF(parse_hdoc, HDOC, ps_hdoc, hdoc) {
    *hdoc = (ps_hdoc){
        .lines.allo = p->ast->allo,
    };

    if (ERR(parse_word(&hdoc->delim, p)))
        return PS_RESULT(ERROR);

    *PUSH(&p->pend_hdocs) = hdoc;

    return PS_RESULT(OK);
}

static int read_io_num(ps_parse *p) {
    assert(AT(p, LX_TOK_TEXT));

    int out = 0;

    for (const char *c = PEEK(p).start; c != PEEK(p).end; ++c) {
        if (c != PEEK(p).start)
            out *= 10;
        out += *c - 48;
    }

    return out;
}

PS_DEF(parse_redir, REDIR, ps_redir, redir) {
    assert(is_io_num(p) || lx_is_redir(PEEK(p).kind));

    *redir = (ps_redir){0};

    if (is_io_num(p)) {
        redir->io_num = read_io_num(p);
        tok_advance(p, 0);
        if (!lx_is_redir(PEEK(p).kind))
            return PS_RESULT(ERROR);
    } else {
        redir->io_num = lx_get_default_redir_fd(PEEK(p).kind);
    }

    if (PEEK(p).kind == LX_TOK_HDOC)
        redir->is_hdoc = true;

    if (PEEK(p).kind == LX_TOK_APPEND)
        redir->append = true;

    if (AT(p, LX_TOK_FD_IN, LX_TOK_RDR_IN, LX_TOK_HDOC))
        redir->rdr_in = true;

    if (AT(p, LX_TOK_FD_IN, LX_TOK_FD_OUT))
        redir->fd_dup = true;

    if (AT(p, LX_TOK_RDR_EXCL))
        redir->no_clob = true;

    if (AT(p, LX_TOK_RDR_IO))
        redir->in_out = true;

    tok_advance(p, 0);

    if (redir->is_hdoc) {
        if (!lx_is_word(PEEK(p).kind))
            return PS_RESULT(ERROR);
        redir->hdoc = arena_alloc(sizeof(ps_hdoc), p->ast->allo.ctx);
        if (ERR(parse_hdoc(redir->hdoc, p)))
            return PS_RESULT(ERROR);
    } else {
        if (!lx_is_word(PEEK(p).kind))
            return PS_RESULT(ERROR);
        if (ERR(parse_word(&redir->target, p)))
            return PS_RESULT(ERROR);
    }

    return PS_RESULT(OK);
}

PS_DEF(parse_bgroup, BGROUP, ps_bgroup, bgroup) {
    assert(AT(p, LX_TOK_LBRACE));

    *bgroup = (ps_bgroup){0};

    return (parse_ast_pair(
        &bgroup->body,
        LX_TOK_LBRACE,
        LX_TOK_RBRACE,
        true, p
    ));
}

PS_DEF(parse_subsh, SUBSH, ps_subsh, subsh) {
    assert(AT(p, LX_TOK_LPAREN));

    *subsh = (ps_subsh){0};

    return (parse_ast_pair(
        &subsh->body,
        LX_TOK_LPAREN,
        LX_TOK_RPAREN,
        true, p
    ));
}

PS_DEF(parse_if_part, IF_PART, ps_if_part, part) {
    assert(get_special(p) == LX_SP_IF || get_special(p) == LX_SP_ELSE);

    *part = (ps_if_part){0};

    if (get_special(p) == LX_SP_ELSE)
        tok_advance(p, 0);

    if (get_special(p) == LX_SP_IF) {
        part->has_cond = true;

        tok_advance(p, 0);

        if (ERR(parse_ast_delim(&part->cond, LXSET(LX_TOK_LBRACE), true, p)))
            return PS_RESULT(ERROR);
    }

    return (parse_ast_pair(
        &part->body,
        LX_TOK_LBRACE,
        LX_TOK_RBRACE,
        true, p
    ));
}

PS_DEF(parse_if, IF, ps_if, if_st) {
    assert(get_special(p) == LX_SP_IF);

    *if_st = (ps_if){
        .parts = {
            .allo = p->ast->allo,
        },
    };

    bool on_first = true;
    bool found_final = false;

    while (get_special(p) == LX_SP_IF || get_special(p) == LX_SP_ELSE) {
        if (found_final)
            return PS_RESULT(ERROR);
        if (!on_first && get_special(p) == LX_SP_IF)
            return PS_RESULT(ERROR);

        ps_if_part *part = PUSH(&if_st->parts);

        if (ERR(parse_if_part(part, p)))
            return PS_RESULT(ERROR);

        on_first = false;
        found_final = !part->has_cond;
    }

    return PS_RESULT(OK);
}

PS_DEF(parse_while, WHILE, ps_while, while_st) {
    assert(get_special(p) == LX_SP_WHILE);

    *while_st = (ps_while){0};

    tok_advance(p, 0);

    if (ERR(parse_ast(&while_st->cond, LXSET(LX_TOK_LBRACE), p)))
        return PS_RESULT(ERROR);

    return (parse_ast_pair(
        &while_st->body,
        LX_TOK_LBRACE,
        LX_TOK_RBRACE,
        true, p
    ));
}

PS_DEF(parse_for, FOR, ps_for, for_st) {
    assert(get_special(p) == LX_SP_FOR);

    tok_advance(p, 0);

    *for_st = (ps_for){
        .vals = {
            .allo = p->ast->allo,
        },
    };

    if (!AT(p, LX_TOK_TEXT))
        return PS_RESULT(ERROR);

    for_st->ind.type = PS_ATOM_TEXT;

    if (ERR(parse_text(&for_st->ind.text, p)))
        return PS_RESULT(ERROR);

    EAT(p, LX_TOK_SPACE);

    if (get_special(p) != LX_SP_IN)
        return PS_RESULT(ERROR);

    tok_advance(p, 0);

    while (lx_is_word(PEEK(p).kind)) {
        if (ERR(parse_word(PUSH(&for_st->vals), p)))
            return PS_RESULT(ERROR);
    }

    EAT_ALL(p, LX_TOK_NL);

    return (parse_ast_pair(
        &for_st->body,
        LX_TOK_LBRACE,
        LX_TOK_RBRACE,
        true, p
    ));
}

PS_DEF(parse_func, FUNC, ps_func, func) {
    assert(AT(p, LX_TOK_TEXT));

    *func = (ps_func){ .name.type = PS_ATOM_TEXT };

    if (ERR(parse_text(&func->name.text, p)))
        return PS_RESULT(ERROR);
    if (tok_expect(LX_TOK_LPAREN, 0, p) == -1)
        return PS_RESULT(ERROR);
    if (tok_expect(LX_TOK_RPAREN, 0, p) == -1)
        return PS_RESULT(ERROR);

    EAT_ALL(p, LX_TOK_NL);

    return (parse_ast_pair(
        &func->body,
        LX_TOK_LBRACE,
        LX_TOK_RBRACE,
        true, p
    ));
}

PS_DEF(parse_case, CASE, ps_case, case_st) {
    assert(get_special(p) == LX_SP_CASE);

    *case_st = (ps_case){
        .patterns.allo = p->ast->allo,
    };

    tok_advance(p, 0);

    while (lx_is_word(PEEK(p).kind)) {
        if (ERR(parse_word(PUSH(&case_st->patterns), p)))
            return PS_RESULT(ERROR);
    }

    if (!AT(p, LX_TOK_SEMI, LX_TOK_NL))
        return PS_RESULT(ERROR);

    EAT(p, LX_TOK_SEMI);
    EAT_ALL(p, LX_TOK_NL);

    return (parse_ast(
        &case_st->body,
        LXSET(LX_TOK_RBRACE, LX_SP_CASE),
        p
    ));
}

PS_DEF(parse_switch, SWITCH, ps_switch, switch_st) {
    assert(get_special(p) == LX_SP_SWITCH);

    *switch_st = (ps_switch){
        .cases.allo = p->ast->allo,
    };

    tok_advance(p, 0);

    if (!lx_is_word(PEEK(p).kind))
        return PS_RESULT(ERROR);

    if (ERR(parse_word(&switch_st->expr, p)))
        return PS_RESULT(ERROR);

    if (tok_expect(LX_TOK_LBRACE, 0, p) == -1)
        return PS_RESULT(ERROR);

    EAT_ALL(p, LX_TOK_NL);

    while (get_special(p) == LX_SP_CASE)
        if (ERR(parse_case(PUSH(&switch_st->cases), p)))
            return PS_RESULT(ERROR);

    if (tok_expect(LX_TOK_RBRACE, 0, p) == -1)
        return PS_RESULT(ERROR);

    return PS_RESULT(OK);
}

[[nodiscard]]
static bool is_simple(ps_parse *p) {
    return lx_is_word(PEEK(p).kind) || lx_is_redir(PEEK(p).kind)
                                    || is_io_num(p);
}

PS_DEF(parse_simple, SIMPLE, ps_cmd, cmd) {
    assert (is_simple(p));

    while (is_simple(p)) {
        if (lx_is_redir(PEEK(p).kind) || is_io_num(p)) {
            if (ERR(parse_redir(PUSH(&cmd->redirs), p)))
                return PS_RESULT(ERROR);
        } else if (lx_is_word(PEEK(p).kind)) {
            if (ERR(parse_word(PUSH(&cmd->simple.words), p)))
                return PS_RESULT(ERROR);
        }
    }

    return PS_RESULT(OK);
}

PS_DEF(parse_cmd, CMD, ps_cmd, cmd) {
    *cmd = (ps_cmd){
        .simple.words.allo = p->ast->allo,
        .redirs.allo = p->ast->allo,
        .i = PEEK(p).i
    };

    if (AT(p, LX_TOK_LPAREN)) {
        cmd->kind = PS_CMD_SUBSH;
        if (ERR(parse_subsh(&cmd->subsh, p)))
            return PS_RESULT(ERROR);
    } else if (AT(p, LX_TOK_LBRACE)) {
        cmd->kind = PS_CMD_BGROUP;
        if (ERR(parse_bgroup(&cmd->bgroup, p)))
            return PS_RESULT(ERROR);
    } else if (is_func(p)) {
        cmd->kind = PS_CMD_FUNC;
        cmd->ast = p->ast;
        if (ERR(parse_func(&cmd->func, p)))
            return PS_RESULT(ERROR);
    } else if (get_special(p) != LX_SP_NONE) {
        switch (get_special(p)) {
        case LX_SP_IF:
            cmd->kind = PS_CMD_IF;
            if (ERR(parse_if(&cmd->if_st, p)))
                return PS_RESULT(ERROR);
            break;
        case LX_SP_WHILE:
            cmd->kind = PS_CMD_WHILE;
            if (ERR(parse_while(&cmd->while_st, p)))
                return PS_RESULT(ERROR);
            break;
        case LX_SP_FOR:
            cmd->kind = PS_CMD_FOR;
            if (ERR(parse_for(&cmd->for_st, p)))
                return PS_RESULT(ERROR);
            break;
        case LX_SP_SWITCH:
            cmd->kind = PS_CMD_SWITCH;
            if (ERR(parse_switch(&cmd->switch_st, p)))
                return PS_RESULT(ERROR);
            break;
        case LX_SP_CASE:
        case LX_SP_NEGATE:
        case LX_SP_IN:
        case LX_SP_ELSE:
            err_tok(p);
            return PS_RESULT(ERROR);
        default:
            assert(false && "unexpected command type");
        }
    } else if (is_simple(p)) {
        cmd->kind = PS_CMD_SIMPLE;
        if (ERR(parse_simple(cmd, p)))
            return PS_RESULT(ERROR);
    } else {
        return PS_RESULT(ERROR);
    }

    /* For any trailing redirects on non simple commands */
    while (lx_is_redir(PEEK(p).kind) || is_io_num(p))
        if (ERR(parse_redir(PUSH(&cmd->redirs), p)))
            return PS_RESULT(ERROR);

    return PS_RESULT(OK);
}

PS_DEF(parse_pline, PLINE, ps_pline, pline) {
    *pline = (ps_pline){
        .cmds.allo = p->ast->allo,
        .i = PEEK(p).i,
    };

    while (AT(p, LX_TOK_TEXT) && get_special(p) == LX_SP_NEGATE) {
        pline->negated = !pline->negated;
        tok_advance(p, 0);
    }

    if (ERR(parse_cmd(PUSH(&pline->cmds), p)))
        return PS_RESULT(ERROR);

    while (AT(p, LX_TOK_PIPE)) {
        tok_advance(p, 0);
        EAT_ALL(p, LX_TOK_NL);

        if (ERR(parse_cmd(PUSH(&pline->cmds), p)))
            return PS_RESULT(ERROR);
    }

    return PS_RESULT(OK);
}

PS_DEF(parse_andor, ANDOR, ps_andor, andor) {
    ps_andor_op op =
        (AT(p, LX_TOK_AND_IF)) ? PS_AND_IF :
        (AT(p, LX_TOK_OR_IF))  ? PS_OR_IF  : PS_NO_IF;

    if (op != PS_NO_IF)
        tok_advance(p, 0);

    EAT_ALL(p, LX_TOK_NL);

    *andor = (ps_andor){
        .op = op,
        .i = PEEK(p).i,
    };

    if (ERR(parse_pline(&andor->pline, p)))
        return PS_RESULT(ERROR);

    return PS_RESULT(OK);
}

PS_DEF(parse_chain, CHAIN, ps_chain, chain) {
    *chain = (ps_chain){
        .andors.allo = p->ast->allo,
        .i = PEEK(p).i,
    };

    if (AT(p, LX_TOK_AND_IF, LX_TOK_OR_IF))
        return PS_RESULT(ERROR);

    if (ERR(parse_andor(PUSH(&chain->andors), p)))
        return PS_RESULT(ERROR);

    while (AT(p, LX_TOK_AND_IF, LX_TOK_OR_IF))
        if (ERR(parse_andor(PUSH(&chain->andors), p)))
            return PS_RESULT(ERROR);

    if (AT(p, LX_TOK_AMPER)) {
        chain->bg = true;
        tok_advance(p, 0);
    }

    return PS_RESULT(OK);
}

[[nodiscard]]
static bool check_delims(int delims[], ps_parse *p) {
    for (int *delim = delims; *delim != -1; ++delim) {
        if (*delim >= LX_SP_FIRST && *delim <= LX_SP_LAST) {
            if (*delim == (int)get_special(p))
                return true;
        } else {
            if (*delim == (int)PEEK(p).kind)
                return true;
        }
    }

    return false;
}

static bool recover_to_delim(int delims[], ps_parse *p) {
    p->recovering = true;
    while (!check_delims(delims, p) && PEEK(p).kind != LX_TOK_EOF) {
        if (!p->last_err)
            err_tok(p);
        tok_advance(p, 0);
    }
    p->recovering = false;

    return (!AT(p, LX_TOK_EOF));
}

[[nodiscard]]
static ps_result parse_ast(ps_ast *ast, int delims[], ps_parse *p) {
    EAT_ALL(p, LX_TOK_NL);

    ast->allo = p->ast->allo;
    ast->chains.allo = p->ast->allo;

    while (true) {
        if (ERR(parse_chain(PUSH(&ast->chains), p)))
            return PS_RESULT(ERROR);

        bool found_sep = false;

        if (AT(p, LX_TOK_SEMI)) {
            tok_advance(p, 0);
            found_sep = true;
        }

        while (AT(p, LX_TOK_NL)) {
            tok_advance(p, 0);
            found_sep = true;
        }

        if (check_delims(delims, p))
            break;

        if (!found_sep) {
            err_tok(p);
            return PS_RESULT(ERROR);
        }
    }

    return PS_RESULT(OK);
}

[[nodiscard]]
static ps_result parse_ast_delim(ps_ast *ast, int delims[], bool skip_ws,
        ps_parse *p) {
    lx_mode m = LEX(p).mode;
    change_lex(LX_M_NOQ, p);

    if (ERR(parse_ast(ast, delims, p)))
        goto fail;

    if (skip_ws && AT(p, LX_TOK_SPACE))
        tok_advance(p, TOK_ADV_WS);

    change_lex(m, p);

    return PS_RESULT(OK);

fail:
    if (p->opts.cont_on_err) {
        change_lex(m, p);
        return (recover_to_delim(delims, p))
            ? PS_RESULT(OK)
            : PS_RESULT(ERROR);
    }

    change_lex(m, p);
    return PS_RESULT(ERROR);
}

[[nodiscard]]
static ps_result parse_ast_pair(ps_ast *ast, lx_kind a, lx_kind b,
        bool skip_ws, ps_parse *p) {
    if (tok_expect(a, 0, p) == -1)
        goto fail;

    lx_mode m = LEX(p).mode;
    change_lex(LX_M_NOQ, p);

    if (ERR(parse_ast(ast, LXSET(b), p)))
        goto fail;

    if (!AT(p, b))
        goto fail;

    tok_advance(p, TOK_ADV_WS);
    change_lex(m, p);

    if (skip_ws && AT(p, LX_TOK_SPACE))
        tok_advance(p, TOK_ADV_WS);

    return PS_RESULT(OK);

fail:
    if (p->opts.cont_on_err) {
        bool found_delim = recover_to_delim(LXSET(b), p);

        tok_advance(p, TOK_ADV_WS);
        change_lex(m, p);

        if (!found_delim)
            return PS_RESULT(ERROR);

        if (skip_ws && AT(p, LX_TOK_SPACE))
            tok_advance(p, TOK_ADV_WS);

        return PS_RESULT(OK);
    }

    change_lex(m, p);
    return PS_RESULT(ERROR);
}

[[nodiscard]]
static int parse_single(ps_parse *p) {
    while (!AT(p, LX_TOK_EOF)) {
        if (ERR(parse_chain(PUSH(&p->ast->chains), p)))
            if (!p->opts.cont_on_err)
                return PS_ERROR;

        if (AT(p, LX_TOK_EOF))
            return PS_OK;

        if (!AT(p, LX_TOK_SEMI, LX_TOK_NL)) {
            err_tok(p);

            if (!p->opts.cont_on_err)
                return PS_ERROR;

            // TODO: investigate this
            return -1;
        } else if (AT(p, LX_TOK_SEMI)) {
            tok_advance(p, 0);
            EAT_ALL(p, LX_TOK_NL);
        } else if (AT(p, LX_TOK_NL)) {
            tok_advance(p, 0);
            break;
        }
    }

    return PS_OK;
}

[[nodiscard]]
static int parse_all(ps_parse *p) {
    while (p->opts.parse_all && !AT(p, LX_TOK_EOF)) {
        if (ERR(parse_ast(p->ast, LXSET(LX_TOK_EOF), p))) {
            if (!p->opts.cont_on_err)
                return PS_ERROR;

            if (!AT(p, LX_TOK_EOF))
                tok_advance(p, 0);

            continue;
        }

        if (!AT(p, LX_TOK_EOF)) {
            err_tok(p);

            if (!p->opts.cont_on_err)
                return PS_ERROR;

            tok_advance(p, 0);
        }
    }

    return PS_OK;
}

ps_parse ps_create(const char *src, size_t src_n, ps_opt popts) {
    return (ps_parse){
        .opts = popts,
        .source = ast_src_create(src, src_n),
        .last_end = src,
    };
}

void ps_destroy(ps_parse *p) {
    ast_src_unref(p->source);
    *p = (ps_parse){0};
}

int ps_next(ps_parse *p, ps_ast **ast) {
    assert(p && ast);

    int status = PS_OK;

    *ast = nullptr;
    p->ast = ast_create(p->source);

    *PUSH(&p->node_stack) = PS_NODE_AST;
    EAT_ALL(p, LX_TOK_NL, LX_TOK_SPACE);

    if (AT(p, LX_TOK_EOF)) {
        status = PS_NONE;
        ast_unref(p->ast);
        goto cleanup;
    }

    if (p->opts.parse_all) {
        if (parse_all(p) == -1)
            goto fail;
    } else {
        if (parse_single(p) == -1)
            goto fail;
    }

    if (p->had_err)
        goto fail;

    *ast = p->ast;
    goto cleanup;

fail:
    if (p->last_err)
        tok_advance(p, 0);

    if (!p->opts.cont_on_err) {
        ast_unref(p->ast);
        status = PS_ERROR;
    } else {
        *ast = p->ast;
        status = PS_OK;
    }

cleanup:
    linc_array_free(&p->pend_hdocs);
    linc_array_free(&p->node_stack);
    return status;
}
