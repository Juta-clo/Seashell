#include "parser.h"
#include "arena.h"
#include "linc/array.h"
#include "utils.h"
#include "ast.h"

static void read_hdoc(ps_parse *p);
static void tok_advance(ps_parse *p, uint64_t flags);
static int tok_expect(lx_kind kind, uint64_t flags, ps_parse *p);
static ps_result parse_astp(ps_ast *ast, lx_kind a, lx_kind b, ps_parse *p);
static ps_result parse_chain(ps_chain *chain, ps_parse *p);
static ps_result parse_ast(ps_ast *ast, int delims[], ps_parse *p);

#define ADV_KEEP_WS   1
#define ADV_ERROR     2

#define PS_EXP(_exp) \
    ((ps_result){ \
        .status = PS_STATUS_ERROR, \
        .exp = _exp, \
    })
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
#define ALLO(_p) \
    ((_p)->ast->allo)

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
#define IN(_p, ...) \
    MODEIN(LEX(_p).mode, __VA_ARGS__)
#define AT(_p, ...) \
    (TOKIN(PEEK(_p).kind, __VA_ARGS__))
#define EAT_ALL(_p, ...) \
    do { while (AT(_p, __VA_ARGS__)) tok_advance(_p, 0); } while (false)
#define EAT(_p, ...) \
    do { if (AT(_p, __VA_ARGS__)) tok_advance(_p, 0); } while (false)
#define ADV(_p, ...) \
    do { assert(AT(_p, __VA_ARGS__)); tok_advance(_p, 0); } while (false)
#define ADV_SINGLE(_p, ...) \
    do { \
        assert(AT(_p, __VA_ARGS__)); \
        tok_advance(_p, ADV_KEEP_WS); \
    } while (false)

#define PS_DEF_CTX(_func, _node_type, _type, _arg, _ctx_type, \
                   _ctx_arg, _recover, ...) \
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
            .recover = _recover, \
        }; \
        \
        *(_arg) = __VA_OPT__(*(_arg);) (_type){0}; \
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

#define PS_DEF(_func, _node_type, _type, _arg, _recover, ...) \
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
            .recover = _recover, \
        }; \
        \
        *(_arg) = (_type){0}; \
        \
        parse_enter(&ctx, p); \
        ctx.result = _func##_impl(_arg, p); \
        parse_exit(&ctx, p); \
        return ctx.result; \
    } \
    \
    static ps_result _func##_impl(_type *_arg, ps_parse *p)

static ps_err_ctx err_ctx(ps_result *result, ps_parse *p) {
    assert(p);

    lx_tok err_tok = PEEK(p);
    int lines = SRC(p).nl_cnt + 1;
    lx_lex l = lx_create(LEX(p).src, LEX(p).src_n);
    lx_tok tp = {0};

    lx_set_mode(&l, M(LINES));
    ps_err_ctx ctx = (ps_err_ctx){
        .err_tok = err_tok,
        .line_n = 1,
        .col_start = 1,
        .col_end = 1,
        .result = result,
    };

    for (int line_n = 1; line_n <= lines;) {
        lx_tok t = lx_next(&l);

        if (t.kind == T(EOF))
            break;

        if (t.kind == T(NL))
            ++line_n;

        if (t.start <= err_tok.start && t.end >= err_tok.end) {
            bool eof_nl = err_tok.kind == T(EOF) && t.kind == T(NL);

            if (t.kind == T(NL )&& tp.kind == T(TEXT))
                t = tp;

            ctx.line_tok = t;
            ctx.line_n = line_n;
            ctx.col_start = err_tok.i - t.i;
            ctx.col_end = (err_tok.i + err_tok.n) - t.i;

            if (eof_nl) {
                --ctx.col_start;
                --ctx.col_end;
            }

            break;
        }

        tp = t;
    }

    return ctx;
}

static void span_start(ps_span *span, ps_parse *p) {
    span->start = PEEK(p).start;
    span->i = PEEK(p).i;
}

static void span_end(ps_span *span, ps_parse *p) {
    span->end = p->last_end;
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

static void report_err(ps_result *result, ps_parse *p) {
    if (p->last_err)
        return;

    if (p->opts.err_cb) {
        ps_err_ctx ctx = err_ctx(result, p);
        p->opts.err_cb(&ctx, p->opts.err_user);
    }
}

static void trace(ps_node_action type, ps_parse *p) {
    assert(type == PS_NODE_ERROR || type == PS_NODE_ADVANCE ||
           type == PS_NODE_MODE || type == PS_NODE_RECOVER);

    if (p->opts.node_cb) {
        p->opts.node_cb(&(ps_node_ctx){
            .action_type = type,
            .node_type = *ARRLAST(&p->node_stack),
            .tok = PEEK(p),
            .ntok = PEEK(p, 1),
            .mode = LEX(p).mode,
        }, p->opts.node_user);
    }
}

static void change_lex(lx_mode m, ps_parse *p) {
    lx_set_mode(&LEX(p), m);
    trace(PS_NODE_MODE, p);
}

[[nodiscard]]
static lx_special get_special(ps_parse *p) {
    if (!AT(p, T(TEXT)))
        return LX_SP_NONE;

    return lx_get_spec(PEEK(p).start, TOKLEN(PEEK(p)));
}

[[nodiscard]]
static bool in_set(int in, int *set) {
    for (size_t i = 0; set[i] != -1; ++i)
        if (in == set[i])
            return true;

    return false;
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

static void parse_exit(ps_instr_ctx *ctx, ps_parse *p) {
    assert(p);

    linc_array_delete(&p->node_stack, p->node_stack.size - 1, 1);

    span_end(ctx->span, p);

    if (ERR(ctx->result) && !p->last_err) {
        p->had_err = true;

        report_err(&ctx->result, p);
        trace(PS_NODE_ERROR, p);
        tok_advance(p, ADV_ERROR);

        if (p->opts.cont_on_err) {
            ctx->result.status = PS_STATUS_OK;

            if (!in_set(T(EOF), ctx->recover))
                while (!check_delims(ctx->recover, p) && !AT(p, T(EOF)))
                    tok_advance(p, 0);

            span_end(ctx->span, p);
        }

        change_lex(M(NOQ), p);
        p->last_err = ERR(ctx->result);
    }

    if (p->opts.node_cb) {
        p->opts.node_cb(&(ps_node_ctx){
            .action_type = PS_NODE_EXIT,
            .node_type = ctx->node_type,
            .node_str = ctx->node_str,
            .status = ctx->result.status,
            .tok = PEEK(p),
            .mode = LEX(p).mode,
            .span = *ctx->span,
        }, p->opts.node_user);
    }
}

static void parse_enter(ps_instr_ctx *ctx, ps_parse *p) {
    assert(p);

    *PUSH(&p->node_stack) = ctx->node_type;

    span_start(ctx->span, p);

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

[[nodiscard]]
static bool is_func(ps_parse *p) {
    if (!AT(p, T(TEXT)))
        return false;
    if (lx_peek_tok(&LEX(p), 1).kind != T(LPAREN))
        return false;
    if (lx_peek_tok(&LEX(p), 2).kind != T(RPAREN))
        return false;

    return true;
}

static void tok_advance(ps_parse *p, uint64_t flags) {
    if (AT(p, T(NL)) && LEX(p).mode != M(HDOC)) {
        while (p->pend_hdocs.size > 0) {
            read_hdoc(p);
            linc_array_delete(&p->pend_hdocs, 0, 1);
        }
    }

    if (!AT(p, T(SPACE)))
        p->last_end = PEEK(p).end;

    trace((flags & ADV_ERROR)
        ? PS_NODE_RECOVER
        : PS_NODE_ADVANCE, p);

    if (!AT(p, T(SPACE))) {
        ps_tok_info *tinfo = PUSH(&p->ast->toks);

        *tinfo = (ps_tok_info){
            .tok = PEEK(p),
            .mode = LEX(p).mode,
            .err_tok = (flags & ADV_ERROR),
        };
    }

    lx_next(&LEX(p));

    if (AT(p, T(SPACE)) && !(flags & ADV_KEEP_WS))
        tok_advance(p, flags);
}

[[nodiscard]]
static int tok_expect(lx_kind kind, uint64_t flags, ps_parse *p) {
    if (!AT(p, kind))
        return -1;

    tok_advance(p, flags);

    return 0;
}

PS_DEF(parse_text, TEXT, ps_text, text, LXSET(T(EOF))) {
    assert(AT(p, T(TEXT), T(TILDE)));

    text->span = make_tok_span(p);

    ADV_SINGLE(p, T(TEXT), T(TILDE));
    return PS_RESULT(OK);
}

PS_DEF(parse_escape, ESCAPE, ps_esc, esc, LXSET(T(EOF))) {
    assert(AT(p, T(BACKSL)));

    esc->span = make_tok_span(p);

    ADV_SINGLE(p, T(BACKSL));
    return PS_RESULT(OK);
}

PS_DEF(parse_var, VAR, ps_var, var, LXSET(T(EOF))) {
    assert(AT(p, T(VAR)));

    var->span = make_tok_span(p);

    ADV_SINGLE(p, T(VAR));
    return PS_RESULT(OK);
}

PS_DEF(parse_tilde, TILDE, ps_home, home, LXSET(T(EOF))) {
    assert(AT(p, T(TILDE)));

    home->span = make_tok_span(p);

    ADV_SINGLE(p, T(TILDE));
    return PS_RESULT(OK);
}

PS_DEF(parse_cmdsub, CMDSUB, ps_cmdsub, cmdsub, LXSET(T(RPAREN))) {
    assert(AT(p, T(CMDSUB)));

    lx_mode m = LEX(p).mode;

    EAT(p, T(CMDSUB));
    change_lex(M(NOQ), p);

    if (ERR(parse_ast(&cmdsub->body, LXSET(T(RPAREN)), p)))
        return PS_RESULT(ERROR);

    if (tok_expect(T(RPAREN), ADV_KEEP_WS, p) == -1)
        return PS_RESULT(ERROR);

    change_lex(m, p);

    return PS_RESULT(OK);
}

PS_DEF(parse_procsub, PROCSUB, ps_procsub, procsub, LXSET(T(RPAREN))) {
    assert(AT(p, T(PROCSUB)));

    lx_mode m = LEX(p).mode;

    EAT(p, T(PROCSUB));
    change_lex(M(NOQ), p);

    if (ERR(parse_ast(&procsub->body, LXSET(T(RPAREN)), p)))
        return PS_RESULT(ERROR);

    if (tok_expect(T(RPAREN), ADV_KEEP_WS, p) == -1)
        return PS_RESULT(ERROR);

    change_lex(m, p);

    return PS_RESULT(OK);
}

PS_DEF(parse_dblq, DBLQ, ps_part, part, LXSET(T(DBLQ))) {
    assert(AT(p, T(DBLQ)));

    part->atoms.allo = ALLO(p);
    part->quote = PS_Q_DOUBLE;

    change_lex(M(DBLQ), p);
    ADV_SINGLE(p, T(DBLQ));

    while (lx_is_word(PEEK(p).kind)) {
        switch (PEEK(p).kind) {
        case T(CMDSUB):
            if (ERR(parse_cmdsub(&ATOM(CMDSUB, part)->cmdsub, p)))
                return PS_RESULT(ERROR);
            break;
        case T(PROCSUB):
            if (ERR(parse_procsub(&ATOM(PROCSUB, part)->procsub, p)))
                return PS_RESULT(ERROR);
            break;
        case T(TEXT):
            if (ERR(parse_text(&ATOM(TEXT, part)->text, p)))
                return PS_RESULT(ERROR);
            break;
        case T(BACKSL):
            if (ERR(parse_escape(&ATOM(ESCAPE, part)->esc, p)))
                return PS_RESULT(ERROR);
            break;
        case T(VAR):
            if (ERR(parse_var(&ATOM(VAR, part)->var, p)))
                return PS_RESULT(ERROR);
            break;
        default:
            goto done;
        }
    }

done:
    if (!AT(p, T(DBLQ)))
        return PS_RESULT(ERROR);

    change_lex(M(NOQ), p);
    ADV_SINGLE(p, T(DBLQ));

    return PS_RESULT(OK);
}

PS_DEF(parse_sglq, SGLQ, ps_part, part, LXSET(T(SGLQ))) {
    assert(AT(p, T(SGLQ)));

    part->atoms.allo = ALLO(p);
    part->quote = PS_Q_SINGLE;

    change_lex(M(SGLQ), p);
    ADV(p, T(SGLQ));

    if (AT(p, T(TEXT)))
        if (ERR(parse_text(&ATOM(TEXT, part)->text, p)))
            return PS_RESULT(ERROR);

    if (!AT(p, T(SGLQ)))
        return PS_RESULT(ERROR);

    change_lex(M(NOQ), p);
    ADV_SINGLE(p, T(SGLQ));

    return PS_RESULT(OK);
}

[[nodiscard]]
static bool can_expand_tilde(ps_part *part, bool has_parts, ps_parse *p) {
    if (has_parts || part->atoms.size != 0)
        return false;

    lx_tok t = lx_peek_tok(&LEX(p), 1);

    if (t.kind == T(TEXT))
        return *t.start == '/';

    return (!lx_is_word(t.kind));
}

PS_DEF_CTX(parse_noq, NOQ, ps_part, part, bool, has_parts, LXSET(T(EOF))) {
    assert(lx_is_word(PEEK(p).kind));

    part->atoms.allo = ALLO(p);
    part->quote = PS_Q_NONE;

    while (lx_is_word(PEEK(p).kind)) {
        switch (PEEK(p).kind) {
        case T(CMDSUB):
            if (ERR(parse_cmdsub(&ATOM(CMDSUB, part)->cmdsub, p)))
                return PS_RESULT(ERROR);
            break;
        case T(PROCSUB):
            if (ERR(parse_procsub(&ATOM(PROCSUB, part)->procsub, p)))
                return PS_RESULT(ERROR);
            break;
        case T(TEXT):
            if (ERR(parse_text(&ATOM(TEXT, part)->text, p)))
                return PS_RESULT(ERROR);
            break;
        case T(BACKSL):
            if (ERR(parse_escape(&ATOM(ESCAPE, part)->esc, p)))
                return PS_RESULT(ERROR);
            break;
        case T(VAR):
            if (ERR(parse_var(&ATOM(VAR, part)->var, p)))
                return PS_RESULT(ERROR);
            break;
        case T(TILDE):
            if (can_expand_tilde(part, has_parts, p)) {
                if (ERR(parse_tilde(&ATOM(HOME, part)->home, p)))
                    return PS_RESULT(ERROR);
            } else {
                if (ERR(parse_text(&ATOM(TEXT, part)->text, p)))
                    return PS_RESULT(ERROR);
            }
            break;
        default:
            goto done;
        }
    }

done:
    return PS_RESULT(OK);
}

PS_DEF(parse_word, WORD, ps_word, word, LXSET(T(EOF))) {
    assert(lx_is_word(PEEK(p).kind));

    word->parts.allo = ALLO(p);

    while (lx_is_word(PEEK(p).kind)) {
        switch (PEEK(p).kind) {
        case T(DBLQ):
            if (ERR(parse_dblq(PUSH(&word->parts), p)))
                return PS_RESULT(ERROR);
            break;
        case T(SGLQ):
            if (ERR(parse_sglq(PUSH(&word->parts), p)))
                return PS_RESULT(ERROR);
            break;
        default:
            bool has_parts = (word->parts.size != 0);
            if (ERR(parse_noq(PUSH(&word->parts), has_parts, p)))
                return PS_RESULT(ERROR);
            break;
        }
    }

    assert(!lx_is_word(PEEK(p).kind));

    EAT(p, T(SPACE));

    return PS_RESULT(OK);
}

[[nodiscard]]
static bool is_io_num(ps_parse *p) {
    if (!AT(p, T(TEXT)))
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

    change_lex(M(HDOC), p);
    tok_advance(p, 0);

    while (!AT(p, T(EOF))) {
        if (AT(p, T(TEXT))) {
            *PUSH(&hdoc->lines) = (ps_atom){
                .type = PS_ATOM_TEXT,
                .text.span = make_tok_span(p),
            };

            if (hdoc_match(delim, p)) {
                hdoc->delim_found = true;
                break;
            }
        } else if (AT(p, T(NL))) {
            *PUSH(&hdoc->lines) = (ps_atom){
                .type = PS_ATOM_TEXT,
                .text.span = make_tok_span(p),
            };
        }

        tok_advance(p, 0);
    }

    EAT(p, T(TEXT));

    change_lex(M(NOQ), p);
}

PS_DEF(parse_hdoc, HDOC, ps_hdoc, hdoc, LXSET(T(EOF))) {
    hdoc->lines.allo = ALLO(p);

    if (ERR(parse_word(&hdoc->delim, p)))
        return PS_RESULT(ERROR);

    *PUSH(&p->pend_hdocs) = hdoc;

    return PS_RESULT(OK);
}

static int read_io_num(ps_parse *p) {
    assert(AT(p, T(TEXT)));

    int out = 0;

    for (const char *c = PEEK(p).start; c != PEEK(p).end; ++c) {
        if (c != PEEK(p).start)
            out *= 10;
        out += *c - 48;
    }

    return out;
}

PS_DEF(parse_redir, REDIR, ps_redir, redir, LXSET(T(EOF))) {
    assert(is_io_num(p) || lx_is_redir(PEEK(p).kind));

    if (is_io_num(p)) {
        redir->io_num = read_io_num(p);
        tok_advance(p, 0);
        if (!lx_is_redir(PEEK(p).kind))
            return PS_RESULT(ERROR);
    } else {
        redir->io_num = lx_get_default_redir_fd(PEEK(p).kind);
    }

    if (PEEK(p).kind == T(HDOC))
        redir->is_hdoc = true;

    if (PEEK(p).kind == T(APPEND))
        redir->append = true;

    if (AT(p, T(FD_IN), T(RDR_IN), T(HDOC)))
        redir->rdr_in = true;

    if (AT(p, T(FD_IN), T(FD_OUT)))
        redir->fd_dup = true;

    if (AT(p, T(RDR_EXCL)))
        redir->no_clob = true;

    if (AT(p, T(RDR_IO)))
        redir->in_out = true;

    tok_advance(p, 0);

    if (redir->is_hdoc) {
        if (!lx_is_word(PEEK(p).kind))
            return PS_EXP("here-document delimiter");
        redir->hdoc = arena_alloc(sizeof(ps_hdoc), ALLO(p).ctx);
        if (ERR(parse_hdoc(redir->hdoc, p)))
            return PS_RESULT(ERROR);
    } else {
        if (!lx_is_word(PEEK(p).kind))
            return PS_EXP("redirection target");
        if (ERR(parse_word(&redir->target, p)))
            return PS_RESULT(ERROR);
    }

    return PS_RESULT(OK);
}

PS_DEF(parse_bgroup, BGROUP, ps_bgroup, bgroup, LXSET(T(RBRACE))) {
    assert(AT(p, T(LBRACE)));
    assert(IN(p, M(NOQ)));

    EAT(p, T(LBRACE));

    if (ERR(parse_ast(&bgroup->body, LXSET(T(RBRACE)), p)))
        return PS_RESULT(ERROR);

    if (tok_expect(T(RBRACE), 0, p) == -1)
        return PS_RESULT(ERROR);

    return PS_RESULT(OK);
}

PS_DEF(parse_subsh, SUBSH, ps_subsh, subsh, LXSET(T(RPAREN))) {
    assert(AT(p, T(LPAREN)));
    assert(IN(p, M(NOQ)));

    EAT(p, T(LPAREN));

    if (ERR(parse_ast(&subsh->body, LXSET(T(RPAREN)), p)))
        return PS_RESULT(ERROR);

    if (tok_expect(T(RPAREN), 0, p) == -1)
        return PS_RESULT(ERROR);

    return PS_RESULT(OK);
}

PS_DEF(parse_if_part, IF_PART, ps_if_part, part, LXSET(T(EOF))) {
    assert(get_special(p) == LX_SP_IF || get_special(p) == LX_SP_ELSE);
    assert(IN(p, M(NOQ)));

    if (get_special(p) == LX_SP_ELSE)
        ADV(p, LX_TOK_TEXT);

    if (get_special(p) == LX_SP_IF) {
        part->has_cond = true;

        EAT(p, T(TEXT));

        if (ERR(parse_ast(&part->cond, LXSET(T(LBRACE)), p)))
            return PS_RESULT(ERROR);
    }

    return (parse_astp(&part->body, T(LBRACE), T(RBRACE), p));
}

PS_DEF(parse_if, IF, ps_if, if_st, LXSET(T(EOF))) {
    assert(get_special(p) == LX_SP_IF);
    assert(IN(p, M(NOQ)));

    if_st->parts.allo = ALLO(p);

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

PS_DEF(parse_while, WHILE, ps_while, while_st, LXSET(T(EOF))) {
    assert(get_special(p) == LX_SP_WHILE);
    assert(IN(p, M(NOQ)));

    EAT(p, LX_TOK_TEXT);

    if (ERR(parse_ast(&while_st->cond, LXSET(T(LBRACE)), p)))
        return PS_RESULT(ERROR);

    return (parse_astp(&while_st->body, T(LBRACE), T(RBRACE), p));
}

PS_DEF(parse_for, FOR, ps_for, for_st, LXSET(T(EOF))) {
    assert(get_special(p) == LX_SP_FOR);
    assert(IN(p, M(NOQ)));

    EAT(p, T(TEXT));

    for_st->vals.allo = ALLO(p);
    for_st->ind.type = PS_ATOM_TEXT;

    if (!AT(p, T(TEXT)))
        return PS_RESULT(ERROR);

    if (ERR(parse_text(&for_st->ind.text, p)))
        return PS_RESULT(ERROR);

    EAT(p, T(SPACE));

    if (get_special(p) != LX_SP_IN)
        return PS_RESULT(ERROR);

    ADV(p, T(TEXT));

    while (lx_is_word(PEEK(p).kind)) {
        if (ERR(parse_word(PUSH(&for_st->vals), p)))
            return PS_RESULT(ERROR);
    }

    EAT_ALL(p, T(NL));

    return (parse_astp(&for_st->body, T(LBRACE), T(RBRACE), p));
}

PS_DEF(parse_func, FUNC, ps_func, func, LXSET(T(EOF))) {
    assert(AT(p, T(TEXT)));
    assert(IN(p, M(NOQ)));

    func->name.type = PS_ATOM_TEXT;

    if (ERR(parse_text(&func->name.text, p)))
        return PS_RESULT(ERROR);
    if (tok_expect(T(LPAREN), 0, p) == -1)
        return PS_RESULT(ERROR);
    if (tok_expect(T(RPAREN), 0, p) == -1)
        return PS_RESULT(ERROR);

    EAT_ALL(p, T(NL));

    return (parse_astp(&func->body, T(LBRACE), T(RBRACE), p));
}

PS_DEF(parse_case, CASE, ps_case, case_st, LXSET(T(EOF))) {
    assert(get_special(p) == LX_SP_CASE);

    case_st->patterns.allo = ALLO(p);

    ADV(p, T(TEXT));

    while (lx_is_word(PEEK(p).kind)) {
        if (ERR(parse_word(PUSH(&case_st->patterns), p)))
            return PS_RESULT(ERROR);
    }

    if (!AT(p, T(SEMI), T(NL)))
        return PS_RESULT(ERROR);

    EAT(p, T(SEMI));
    EAT_ALL(p, T(NL));

    return (parse_ast(&case_st->body, LXSET(T(RBRACE), LX_SP_CASE), p));
}

PS_DEF(parse_switch, SWITCH, ps_switch, switch_st, LXSET(T(EOF))) {
    assert(get_special(p) == LX_SP_SWITCH);

    switch_st->cases.allo = ALLO(p);

    EAT(p, T(TEXT));

    if (!lx_is_word(PEEK(p).kind))
        return PS_RESULT(ERROR);

    if (ERR(parse_word(&switch_st->expr, p)))
        return PS_RESULT(ERROR);

    if (tok_expect(T(LBRACE), 0, p) == -1)
        return PS_RESULT(ERROR);

    EAT_ALL(p, T(NL));

    while (get_special(p) == LX_SP_CASE)
        if (ERR(parse_case(PUSH(&switch_st->cases), p)))
            return PS_RESULT(ERROR);

    if (tok_expect(T(RBRACE), 0, p) == -1)
        return PS_RESULT(ERROR);

    return PS_RESULT(OK);
}

[[nodiscard]]
static bool is_simple(ps_parse *p) {
    return lx_is_word(PEEK(p).kind) || lx_is_redir(PEEK(p).kind)
                                    || is_io_num(p);
}

PS_DEF_CTX(parse_simple, SIMPLE, ps_simple, simple, da_redir *, redirs, \
        LXSET(T(EOF))) {
    assert(is_simple(p));

    simple->words.allo = ALLO(p);

    while (is_simple(p)) {
        if (lx_is_redir(PEEK(p).kind) || is_io_num(p)) {
            if (ERR(parse_redir(PUSH(redirs), p)))
                return PS_RESULT(ERROR);
        } else if (lx_is_word(PEEK(p).kind)) {
            if (ERR(parse_word(PUSH(&simple->words), p)))
                return PS_RESULT(ERROR);
        }
    }

    return PS_RESULT(OK);
}

PS_DEF(parse_cmd, CMD, ps_cmd, cmd, LXSET(T(EOF))) {
    cmd->redirs.allo = ALLO(p);

    if (AT(p, T(LPAREN))) {
        cmd->kind = PS_CMD_SUBSH;
        if (ERR(parse_subsh(&cmd->subsh, p)))
            return PS_RESULT(ERROR);
    } else if (AT(p, T(LBRACE))) {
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
            return PS_RESULT(ERROR);
        default:
            assert(false && "unexpected command type");
        }
    } else if (is_simple(p)) {
        cmd->kind = PS_CMD_SIMPLE;
        if (ERR(parse_simple(&cmd->simple, &cmd->redirs, p)))
            return PS_RESULT(ERROR);
    } else {
        return PS_EXP("command");
    }

    /* For any trailing redirects on non simple commands */
    while (lx_is_redir(PEEK(p).kind) || is_io_num(p))
        if (ERR(parse_redir(PUSH(&cmd->redirs), p)))
            return PS_RESULT(ERROR);

    return PS_RESULT(OK);
}

PS_DEF(parse_pline, PLINE, ps_pline, pline, LXSET(T(EOF))) {
    pline->cmds.allo = ALLO(p);

    while (AT(p, T(TEXT)) && get_special(p) == LX_SP_NEGATE) {
        pline->negated = !pline->negated;
        ADV(p, T(TEXT));
    }

    if (ERR(parse_cmd(PUSH(&pline->cmds), p)))
        return PS_RESULT(ERROR);

    while (AT(p, T(PIPE))) {
        ADV(p, T(PIPE));
        EAT_ALL(p, T(NL));

        if (ERR(parse_cmd(PUSH(&pline->cmds), p)))
            return PS_RESULT(ERROR);
    }

    return PS_RESULT(OK);
}

PS_DEF(parse_andor, ANDOR, ps_andor, andor, LXSET(T(EOF))) {
    andor->op =
        (AT(p, T(AND_IF))) ? PS_AND_IF :
        (AT(p, T(OR_IF))) ? PS_OR_IF  : PS_NO_IF;

    EAT(p, T(AND_IF), T(OR_IF));
    EAT_ALL(p, T(NL));

    if (ERR(parse_pline(&andor->pline, p)))
        return PS_RESULT(ERROR);

    return PS_RESULT(OK);
}

PS_DEF(parse_chain, CHAIN, ps_chain, chain, LXSET(T(EOF))) {
    chain->andors.allo = ALLO(p);

    if (AT(p, T(AND_IF), T(OR_IF)))
        return PS_RESULT(ERROR);

    if (ERR(parse_andor(PUSH(&chain->andors), p)))
        return PS_RESULT(ERROR);

    while (AT(p, T(AND_IF), T(OR_IF)))
        if (ERR(parse_andor(PUSH(&chain->andors), p)))
            return PS_RESULT(ERROR);

    if (AT(p, T(AMPER))) {
        chain->bg = true;
        ADV(p, T(AMPER));
    }

    return PS_RESULT(OK);
}

PS_DEF_CTX(parse_ast, AST, ps_ast, ast, int *, delims, LXSET(T(EOF)), no_init) {
    EAT_ALL(p, T(NL));

    ast->allo = ALLO(p);
    ast->chains.allo = ALLO(p);
    ast->toks.allo = ALLO(p);

    while (true) {
        if (ERR(parse_chain(PUSH(&ast->chains), p)))
            return PS_RESULT(ERROR);

        bool found_sep = false;

        if (AT(p, T(SEMI), T(NL))) {
            ADV(p, T(SEMI), T(NL));
            found_sep = true;
        }

        EAT_ALL(p, T(NL));

        if (check_delims(delims, p))
            break;

        if (!found_sep)
            return PS_EXP("chain separator");
    }

    return PS_RESULT(OK);
}

/* TODO: Make this not skip white space, then use it in cmdsub */
static ps_result parse_astp(ps_ast *ast, lx_kind a, lx_kind b, ps_parse *p) {
    if (tok_expect(a, 0, p) == -1)
        return PS_RESULT(ERROR);

    if (ERR(parse_ast(ast, LXSET(b), p)))
        return PS_RESULT(ERROR);

    if (tok_expect(b, 0, p) == -1)
        return PS_RESULT(ERROR);

    return PS_RESULT(OK);
}

[[nodiscard]]
static int parse_single(ps_parse *p) {
    while (!AT(p, T(EOF))) {
        ps_result result = parse_chain(PUSH(&p->ast->chains), p);

        if (ERR(result))
            if (!p->opts.cont_on_err)
                return PS_ERROR;

        if (AT(p, T(EOF)))
            return PS_OK;

        if (!AT(p, T(SEMI), T(NL))) {
            p->had_err = true;
            report_err(&PS_EXP("chain separator"), p);

            if (!p->opts.cont_on_err)
                return PS_ERROR;
        } else if (AT(p, T(SEMI))) {
            ADV(p, T(SEMI));
            EAT_ALL(p, T(NL));
        } else if (AT(p, T(NL))) {
            ADV(p, T(NL));
            break;
        }
    }

    return PS_OK;
}

[[nodiscard]]
static int parse_all(ps_parse *p) {
    while (p->opts.parse_all && !AT(p, T(EOF))) {
        ps_result result = parse_ast(p->ast, LXSET(T(EOF)), p);

        if (ERR(result)) {
            if (!p->opts.cont_on_err)
                return PS_ERROR;

            if (!AT(p, T(EOF)))
                tok_advance(p, 0);

            continue;
        }

        if (!AT(p, T(EOF))) {
            p->had_err = true;
            report_err(&PS_EXP("chain separator"), p);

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
    EAT_ALL(p, T(NL), T(SPACE));

    if (AT(p, T(EOF))) {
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
