#include "parser.h"
#include "arena.h"
#include "linc/array.h"
#include "utils.h"
#include "ast.h"

#define IN_NESTED_SRC(_p) \
    ((_p)->ast->srcs.size > 1)

#define CUR_SRC(_p) \
    (ARRLAST(&(_p)->ast->srcs))

#define CUR_LEX(_p) \
    (&ARRLAST(&(_p)->ast->srcs)->l)

#define PARSE_FUNC(_func, _type, _arg) \
    static int _func##_impl(_type *_arg, ps_parse *p); \
    \
    [[nodiscard]] \
    static int _func(_type *_arg, ps_parse *p) { \
        try_trace_enter(#_func, p); \
        int status = _func##_impl(_arg, p); \
        try_trace_exit(#_func, p); \
        return status; \
    } \
    \
    static int _func##_impl(_type *_arg, ps_parse *p) \

static void push_source(const char *src, ps_parse *p);
static bool recover_to_delim(int delims[], ps_parse *p);
static int parse_ast(ps_ast *ast, int delims[], ps_parse *p);
static int parse_ast_delim(ps_ast *ast, int delims[], bool skip_ws,
        ps_parse *p);
static int parse_ast_pair(ps_ast *ast, lx_kind a, lx_kind b, bool skip_ws,
        ps_parse *p);
static int parse_chain(ps_chain *chain, ps_parse *p);
static void tok_advance(ps_parse *p);
static void tok_advance_ws(ps_parse *p);
static int tok_expect(lx_kind kind, ps_parse *p);

static void try_trace_exit(const char *exit, ps_parse *p) {
    assert(exit && p);

    if (p->opts.trace_cb) {
        p->opts.trace_cb(&(ps_trace_ctx){
            .type = PS_TRACE_EXIT,
            .enter = exit,
        });
    }
}

static void try_trace_enter(const char *enter, ps_parse *p) {
    assert(enter && p);

    if (p->opts.trace_cb) {
        p->opts.trace_cb(&(ps_trace_ctx){
            .type = PS_TRACE_ENTER,
            .enter = enter,
        });
    }
}

static void try_trace_tok(ps_trace_type type, ps_parse *p) {
    assert(type == PS_TRACE_ERROR ||
           type == PS_TRACE_ADVANCE ||
           type == PS_TRACE_RECOVER);

    if (p->opts.trace_cb) {
        p->opts.trace_cb(&(ps_trace_ctx){
            .type = type,
            .tok = p->tok,
            .mode = CUR_LEX(p)->mode,
        });
    }
}

static void err_tok(ps_parse *p) {
    if (!p->recovering)
        try_trace_tok(PS_TRACE_ERROR, p);

    if (p->opts.print_err) {
        linc_string msg = LINC_STRING_INIT;

        if (!p->opts.interactive && p->opts.file) {
            linc_string_appendf(&msg, "%s:%zu ",
                    p->opts.file, CUR_LEX(p)->line_n + 1);
        } else {
            linc_string_appendf(&msg, "sea: ");
        }

        linc_string_append(&msg, "parse error near ");

        if (p->tok.kind == LX_TOK_EOF) {
            linc_string_append(&msg, "'eof'");
        } else if (p->tok.kind == LX_TOK_NL) {
            linc_string_append(&msg, "'\\n'");
        } else {
            linc_string_appendf(&msg, "'%.*s'",
                (int)SPANLEN(&p->tok), p->tok.start);
        }

        fprintf(stderr, "%s\n", msg.cstr);
        linc_string_free(&msg);

        if (p->opts.err_cb) {
            int lines = CUR_LEX(p)->line_n + 1;
            lx_lex l = lx_create(CUR_LEX(p)->src, CUR_LEX(p)->src_n);
            lx_tok tp = {0};

            lx_set_mode(&l, LX_M_LINES);

            while (lines != 0) {
                lx_tok t = lx_next(&l);

                if (t.kind == LX_TOK_EOF)
                    break;

                if (t.kind == LX_TOK_NL)
                    --lines;

                if (t.start <= p->tok.start && t.end >= p->tok.end) {
                    if (t.kind == LX_TOK_NL && tp.kind == LX_TOK_TEXT)
                        t = tp;

                    linc_string_appendf(&msg, "%.*s", (int)t.n, t.start);

                    size_t msg_n = msg.len;

                    if (t.kind != LX_TOK_NL)
                        linc_string_append(&msg, "\n");

                    linc_string_appendf(&msg, "%*s",
                        (int)MIN((size_t)(p->tok.start - t.start), t.n), "");

                    int marker_n = MAX((int)p->tok.n, 1);

                    for (int i = 0; i < marker_n; ++i) {
                        if (i == 0 || i == marker_n - 1) {
                            linc_string_appendf(&msg, "^");
                        } else {
                            linc_string_appendf(&msg, "~");
                        }
                    }

                    p->opts.err_cb(msg.cstr, msg_n);

                    break;
                }

                tp = t;
            }
        }

        linc_string_free(&msg);
    }

    ARRLAST(&p->ast->toks)->err_tok = true;
}

[[nodiscard]]
static bool is_func(ps_parse *p) {
    if (p->tok.kind != LX_TOK_TEXT)
        return false;
    if (lx_peek_tok(CUR_LEX(p), 1).kind != LX_TOK_LPAREN)
        return false;
    if (lx_peek_tok(CUR_LEX(p), 2).kind != LX_TOK_RPAREN)
        return false;

    return true;
}

static void read_hdoc_script(ps_parse *p) {
    ps_hdoc *hdoc = p->pend_hdocs.data[0];
    const char *delim = &CUR_LEX(p)->src[hdoc->delim.i];
    linc_string out = LINC_STRING_INIT;

    out.allo = p->ast->allo;
    lx_set_mode(CUR_LEX(p), LX_M_LINES);
    tok_advance(p);

    while (TOKIN(p->tok.kind, LX_TOK_TEXT, LX_TOK_NL, LX_TOK_EOF)) {
        if (p->tok.kind == LX_TOK_EOF)
            break;

        if (TOKIN(p->tok.kind, LX_TOK_TEXT)) {
            if ((int)p->tok.n == hdoc->delim.n &&
                strncmp(p->tok.start, delim, hdoc->delim.n) == 0) {
                break;
            }

            linc_string_append_n(&out, p->tok.start, p->tok.n);
            tok_advance(p);
        }

        if (p->tok.kind == LX_TOK_NL) {
            tok_advance(p);
            linc_string_append(&out, "\n");
        }
    }

    lx_set_mode(CUR_LEX(p), LX_M_NOQ);
    hdoc->body = out.cstr;

    if (p->tok.kind == LX_TOK_TEXT)
        tok_advance(p);
}

static void read_hdoc_input(ps_parse *p) {
    ps_hdoc *hdoc = p->pend_hdocs.data[0];
    const char *delim = &CUR_LEX(p)->src[hdoc->delim.i];
    linc_string out = LINC_STRING_INIT;

    out.allo = p->ast->allo;

    while (true) {
        char *line = p->opts.input_cb(delim, hdoc->delim.n);
        if (!line)
            break;

        if ((int)strlen(line) == hdoc->delim.n &&
            strncmp(line, delim, hdoc->delim.n) == 0) {
            free(line);
            break;
        }

        linc_string_appendf(&out, "%s\n", line);
        free(line);
    }

    hdoc->body = out.cstr;
}

static void tok_advance_ws(ps_parse *p) {
    if (p->tok.kind == LX_TOK_NL && CUR_LEX(p)->mode != LX_M_LINES) {
        while (p->pend_hdocs.size > 0) {
            if (p->opts.input_cb) {
                read_hdoc_input(p);
            } else {
                read_hdoc_script(p);
            }

            linc_array_delete(&p->pend_hdocs, 0, 1);
        }
    }

    if (p->tok.kind != LX_TOK_SPACE)
        p->last_tok = p->tok;

    p->tok = lx_next(CUR_LEX(p));
    try_trace_tok((p->recovering) ? PS_TRACE_RECOVER : PS_TRACE_ADVANCE, p);

    if (IN_NESTED_SRC(p) && p->tok.kind == LX_TOK_EOF) {
        linc_array_delete(&p->ast->srcs, p->ast->srcs.size - 1, 1);
        tok_advance_ws(p);
        return;
    }

    if (p->tok.kind != LX_TOK_SPACE) {
        *linc_array_push(&p->ast->toks) = (ps_tok_info){
            .tok = p->tok, .mode = CUR_LEX(p)->mode,
        };
    }
}

static void tok_advance(ps_parse *p) {
    tok_advance_ws(p);

    if (p->tok.kind == LX_TOK_SPACE)
        tok_advance_ws(p);
}

static void eat_newlines(ps_parse *p) {
    while (p->tok.kind == LX_TOK_NL)
        tok_advance(p);
}

[[nodiscard]]
static int tok_expect(lx_kind kind, ps_parse *p) {
    if (p->tok.kind != kind) {
        err_tok(p);
        return -1;
    }

    tok_advance(p);

    return 0;
}

[[nodiscard]]
static int try_get_alias(char **value, ps_parse *p) {
    *value = nullptr;

    if (p->tok.kind != LX_TOK_TEXT)
        return 0;

    if (lx_is_word(lx_peek_tok(CUR_LEX(p), 1).kind))
        return 0;

    char *alias = strndup(p->tok.start, SPANLEN(&p->tok));

    void *tmp;
    int found = mp_lookup(p->opts.aliases, alias, SPANLEN(&p->tok), &tmp);
    *value = tmp;

    if (found && STREQ(alias, *value)) {
        err_tok(p);
        free(alias);
        return -1;
    }

    free(alias);

    return 0;
}

static void push_source(const char *src, ps_parse *p) {
    ps_src *source = linc_array_push(&p->ast->srcs);
    *source = (ps_src){0};
    source->l = lx_create(src, strlen(src));

    tok_advance(p);
}

[[nodiscard]]
static lx_special get_special(ps_parse *p) {
    if (p->tok.kind != LX_TOK_TEXT)
        return LX_SP_NONE;

    return lx_get_spec(p->tok.start, SPANLEN(&p->tok));
}

[[nodiscard]]
PARSE_FUNC(parse_text, ps_atom, atom) {
    *atom = (ps_atom){
        .type = PS_ATOM_TEXT,
    };

    if (!TOKIN(p->tok.kind, LX_TOK_TEXT, LX_TOK_TILDE))
        return -1;

    atom->text = strndup_alloc(
        p->tok.start,
        SPANLEN(&p->tok),
        &p->ast->allo
    );

    tok_advance_ws(p);

    return 0;
}

[[nodiscard]]
PARSE_FUNC(parse_escape, ps_atom, atom) {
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

    tok_advance_ws(p);

    return 0;
}

[[nodiscard]]
PARSE_FUNC(parse_var, ps_atom, atom) {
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

    tok_advance_ws(p);

    return 0;
}

[[nodiscard]]
PARSE_FUNC(parse_tilde, ps_atom, atom) {
    *atom = (ps_atom){
        .type = PS_ATOM_HOME,
    };

    if (p->tok.kind != LX_TOK_TILDE) {
        err_tok(p);
        return -1;
    }

    tok_advance_ws(p);

    return 0;
}

[[nodiscard]]
PARSE_FUNC(parse_cmdsub, ps_atom, atom) {
    *atom = (ps_atom){
        .cmdsub.allo = p->ast->allo,
        .cmdsub.chains.allo = p->ast->allo,
        .type = PS_ATOM_CMDSUB,
    };

    if (parse_ast_pair(&atom->cmdsub, LX_TOK_CMDSUB, LX_TOK_RPAREN,
                false, p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
PARSE_FUNC(parse_procsub, ps_atom, atom) {
    *atom = (ps_atom){
        .procsub.allo = p->ast->allo,
        .procsub.chains.allo = p->ast->allo,
        .type = PS_ATOM_PROCSUB,
    };

    if (parse_ast_pair(&atom->procsub, LX_TOK_PROCSUB, LX_TOK_RPAREN,
                false, p) == -1)
        return -1;

    return 0;
}

static void end_part(ps_part *part, ps_parse *p) {
    part->n = (p->tok.i + p->tok.n) - part->i;

    part->raw = strndup_alloc(
        &CUR_LEX(p)->src[part->i],
        part->n,
        &p->ast->allo
    );

    lx_set_mode(CUR_LEX(p), LX_M_NOQ);
}

[[nodiscard]]
PARSE_FUNC(parse_dblq, ps_part, part) {
    assert(part && p);

    *part = (ps_part){
        .atoms.allo = p->ast->allo,
        .quote = PS_Q_DOUBLE,
        .i = p->tok.i,
        .n = CUR_LEX(p)->src_n - p->tok.i,
    };

    if (p->tok.kind != LX_TOK_DBLQ) {
        err_tok(p);
        return -1;
    }

    lx_set_mode(CUR_LEX(p), LX_M_DBLQ);
    tok_advance_ws(p);

    bool done = false;

    while (!done && lx_is_word(p->tok.kind)) {
        switch (p->tok.kind) {
        case LX_TOK_CMDSUB:
            if (parse_cmdsub(linc_array_push(&part->atoms), p) == -1)
                goto fail;
            break;
        case LX_TOK_PROCSUB:
            if (parse_procsub(linc_array_push(&part->atoms), p) == -1)
                goto fail;
            break;
        case LX_TOK_TEXT:
            if (parse_text(linc_array_push(&part->atoms), p) == -1)
                goto fail;
            break;
        case LX_TOK_BACKSL:
            if (parse_escape(linc_array_push(&part->atoms), p) == -1)
                goto fail;
            break;
        case LX_TOK_VAR:
            if (parse_var(linc_array_push(&part->atoms), p) == -1)
                goto fail;
            break;
        default:
            done = true;
            break;
        }
    }

    if (p->tok.kind != LX_TOK_DBLQ)
        goto fail;

    end_part(part, p);
    tok_advance_ws(p);

    return 0;

fail:
    if (!p->opts.cont_on_err) {
        err_tok(p);
        end_part(part, p);
        return -1;
    }

    bool found_delim = recover_to_delim(LXSET(LX_TOK_DBLQ), p);

    if (found_delim) {
        end_part(part, p);
        tok_advance_ws(p);
    } else {
        err_tok(p);
        end_part(part, p);
    }

    return 0;
}

[[nodiscard]]
PARSE_FUNC(parse_sglq, ps_part, part) {
    assert(part && p);

    *part = (ps_part){
        .atoms.allo = p->ast->allo,
        .quote = PS_Q_SINGLE,
        .i = p->tok.i,
    };

    if (p->tok.kind != LX_TOK_SGLQ) {
        err_tok(p);
        return -1;
    }

    lx_set_mode(CUR_LEX(p), LX_M_SGLQ);
    tok_advance(p);

    if (p->tok.kind == LX_TOK_TEXT)
        if (parse_text(linc_array_push(&part->atoms), p) == -1)
            goto fail;

    if (p->tok.kind != LX_TOK_SGLQ)
        goto fail;

    end_part(part, p);
    tok_advance_ws(p);

    return 0;

fail:
    if (!p->opts.cont_on_err) {
        err_tok(p);
        end_part(part, p);
        return -1;
    }

    bool found_delim = recover_to_delim(LXSET(LX_TOK_SGLQ), p);

    if (found_delim) {
        end_part(part, p);
        tok_advance_ws(p);
    } else {
        err_tok(p);
        end_part(part, p);
    }

    return 0;
}

[[nodiscard]]
static bool can_expand_tilde(ps_part *part, ps_word *word, ps_parse *p) {
    if (word->parts.size != 1 || part->atoms.size != 0)
        return false;

    lx_tok t = lx_peek_tok(CUR_LEX(p), 1);

    if (t.kind == LX_TOK_TEXT)
        return *t.start == '/';

    return TOKIN(t.kind, LX_TOK_EOF, LX_TOK_SPACE, LX_TOK_NL);
}

[[nodiscard]]
PARSE_FUNC(parse_noq, ps_word, word) {
    /* we need to save this becuase if an alias expanded then
     * when we go to save raw later CUR_LEX() will not point
     * to the start of the last part */
    const char *start = p->tok.start;

    ps_part *part = linc_array_push(&word->parts);
    *part = (ps_part){
        .atoms.allo = p->ast->allo,
        .quote = PS_Q_NONE,
        .i = p->tok.i,
    };

    int status = -1;
    bool done = false;

    while (!done && lx_is_word(p->tok.kind)) {
        switch (p->tok.kind) {
        case LX_TOK_CMDSUB:
            if (parse_cmdsub(linc_array_push(&part->atoms), p) == -1)
                goto done;
            break;
        case LX_TOK_PROCSUB:
            if (parse_procsub(linc_array_push(&part->atoms), p) == -1)
                goto done;
            break;
        case LX_TOK_TEXT:
            if (parse_text(linc_array_push(&part->atoms), p) == -1)
                goto done;
            break;
        case LX_TOK_BACKSL:
            if (parse_escape(linc_array_push(&part->atoms), p) == -1)
                goto done;
            break;
        case LX_TOK_VAR:
            if (parse_var(linc_array_push(&part->atoms), p) == -1)
                goto done;
            break;
        case LX_TOK_TILDE:
            if (can_expand_tilde(part, word, p)) {
                if (parse_tilde(linc_array_push(&part->atoms), p) == -1)
                    goto done;
            } else {
                if (parse_text(linc_array_push(&part->atoms), p) == -1)
                    return -1;
            }
            break;
        default:
            done = true;
            break;
        }
    }

    status = 0;

done:
    part->n = (p->last_tok.i + p->last_tok.n) - part->i;
    part->raw = strndup_alloc(start, part->n, &p->ast->allo);

    return status;
}

[[nodiscard]]
static int parse_word(ps_word *word, ps_parse *p) {
    *word = (ps_word){
        .parts.allo = p->ast->allo,
        .i = p->tok.i,
    };

    if (!lx_is_word(p->tok.kind)) {
        err_tok(p);
        goto fail;
    }

    while (lx_is_word(p->tok.kind)) {
        switch (p->tok.kind) {
        case LX_TOK_DBLQ:
            if (parse_dblq(linc_array_push(&word->parts), p) == -1)
                goto fail;
            break;
        case LX_TOK_SGLQ:
            if (parse_sglq(linc_array_push(&word->parts), p) == -1)
                goto fail;
            break;
        default:
            if (parse_noq(word, p) == -1)
                goto fail;
            break;
        }
    }

    word->n = (p->last_tok.i + p->last_tok.n) - word->i;

    /* Word needs to end with delim */
    if (lx_is_word(p->tok.kind)) {
        err_tok(p);
        goto fail;
    }

    /* If it was a space, skip it */
    if (p->tok.kind == LX_TOK_SPACE)
        tok_advance(p);

    return 0;

fail:
    while (lx_is_word(p->tok.kind))
        tok_advance_ws(p);

    word->n = (p->last_tok.i + p->last_tok.n) - word->i;
    return -1;
}

[[nodiscard]]
static bool is_io_num(ps_parse *p) {
    if (p->tok.kind != LX_TOK_TEXT)
        return false;

    if (!lx_is_redir(lx_peek_tok(CUR_LEX(p), 1).kind))
        return false;

    for (const char *c = p->tok.start; c != p->tok.end; ++c)
        if (*c < 48 || *c > 57)
            return false;

    return true;
}

[[nodiscard]]
static int parse_io_num(int *io_num, ps_parse *p) {
    if (!is_io_num(p)) {
        err_tok(p);
        return -1;
    }

    for (const char *c = p->tok.start; c != p->tok.end; ++c) {
        if (c != p->tok.start)
            *io_num *= 10;
        *io_num += *c - 48;
    }

    tok_advance(p);

    if (!lx_is_redir(p->tok.kind)) {
        err_tok(p);
        return -1;
    }

    return 0;
}

[[nodiscard]]
static int parse_hdoc(ps_hdoc *hdoc, ps_parse *p) {
    *hdoc = (ps_hdoc){0};

    if (parse_word(&hdoc->delim, p) == -1)
        return -1;

    *linc_array_push(&p->pend_hdocs) = hdoc;

    return 0;
}

[[nodiscard]]
static int parse_redir(ps_redir *redir, ps_parse *p) {
    *redir = (ps_redir){0};

    if (is_io_num(p)) {
        if (parse_io_num(&redir->io_num, p) == -1)
            return -1;
    } else if (lx_is_redir(p->tok.kind)) {
        redir->io_num = lx_get_default_redir_fd(p->tok.kind);
    } else {
        err_tok(p);
        return -1;
    }

    if (p->tok.kind == LX_TOK_HDOC)
        redir->is_hdoc = true;

    if (p->tok.kind == LX_TOK_APPEND)
        redir->append = true;

    if (TOKIN(p->tok.kind, LX_TOK_FD_IN, LX_TOK_RDR_IN, LX_TOK_HDOC))
        redir->rdr_in = true;

    if (p->tok.kind == LX_TOK_FD_IN || p->tok.kind == LX_TOK_FD_OUT)
        redir->fd_dup = true;

    if (p->tok.kind == LX_TOK_RDR_EXCL)
        redir->no_clob = true;

    if (p->tok.kind == LX_TOK_RDR_IO)
        redir->in_out = true;

    tok_advance(p);

    if (redir->is_hdoc) {
        redir->hdoc = arena_alloc(sizeof(ps_hdoc), p->ast->allo.ctx);
        if (parse_hdoc(redir->hdoc, p) == -1)
            return -1;
    } else {
        if (parse_word(&redir->target, p) == -1)
            return -1;
    }

    return 0;
}

[[nodiscard]]
PARSE_FUNC(parse_bgroup, ps_cmd, cmd) {
    cmd->kind = PS_CMD_BGROUP;
    cmd->bgroup = (ps_ast){
        .allo = p->ast->allo,
        .chains.allo = p->ast->allo,
    };

    if (parse_ast_pair(&cmd->bgroup, LX_TOK_LBRACE, LX_TOK_RBRACE, true, p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
PARSE_FUNC(parse_subsh, ps_cmd, cmd) {
    cmd->kind = PS_CMD_SUBSH;
    cmd->subsh = (ps_ast){
        .allo = p->ast->allo,
        .chains.allo = p->ast->allo,
    };

    if (parse_ast_pair(&cmd->subsh, LX_TOK_LPAREN, LX_TOK_RPAREN, true, p) == -1)
        return -1;

    return 0;
}

PARSE_FUNC(parse_if_part, ps_if_part, part) {
    *part = (ps_if_part){
        .cond.allo = p->ast->allo,
        .cond.chains.allo = p->ast->allo,
        .body.allo = p->ast->allo,
        .body.chains.allo = p->ast->allo
    };

    if (!lx_is_word(p->tok.kind) || (get_special(p) != LX_SP_IF &&
            get_special(p) != LX_SP_ELSE)) {
        err_tok(p);
        return -1;
    }

    if (get_special(p) == LX_SP_ELSE)
        tok_advance(p);

    if (lx_is_word(p->tok.kind) && get_special(p) == LX_SP_IF) {
        part->has_cond = true;

        tok_advance(p);

        if (parse_ast_delim(&part->cond, LXSET(LX_TOK_LBRACE), true, p) == -1)
            return -1;
    }

    if (parse_ast_pair(&part->body, LX_TOK_LBRACE, LX_TOK_RBRACE,
                true, p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
PARSE_FUNC(parse_if, ps_cmd, cmd) {
    if (!lx_is_word(p->tok.kind) || get_special(p) != LX_SP_IF) {
        err_tok(p);
        return -1;
    }

    cmd->kind = PS_CMD_IF;
    cmd->if_st = (ps_if){
        .parts = { .allo = p->ast->allo, },
    };

    bool on_first = true;
    bool found_final = false;

    while (lx_is_word(p->tok.kind) && (get_special(p) == LX_SP_IF ||
                get_special(p) == LX_SP_ELSE)) {
        if (found_final) {
            err_tok(p);
            return -1;
        }

        if (!on_first && get_special(p) == LX_SP_IF) {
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
PARSE_FUNC(parse_while, ps_cmd, cmd) {
    if (!lx_is_word(p->tok.kind) || get_special(p) != LX_SP_WHILE) {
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

    if (parse_ast_pair(&cmd->while_st.body, LX_TOK_LBRACE, LX_TOK_RBRACE,
                true, p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
PARSE_FUNC(parse_for, ps_cmd, cmd) {
    if (get_special(p) != LX_SP_FOR) {
        err_tok(p);
        return -1;
    }

    tok_advance(p);

    cmd->kind = PS_CMD_FOR;
    cmd->for_st = (ps_for){
        .ind = { .parts.allo = p->ast->allo, },
        .vals = { .allo = p->ast->allo, },
        .body = { .allo = p->ast->allo, .chains.allo = p->ast->allo, },
    };

    if (p->tok.kind != LX_TOK_TEXT ||
            lx_peek_tok(CUR_LEX(p), 1).kind != LX_TOK_SPACE) {
        err_tok(p);
        return -1;
    }

    if (parse_word(&cmd->for_st.ind, p) == -1)
        return -1;

    if (get_special(p) != LX_SP_IN) {
        err_tok(p);
        return -1;
    }

    tok_advance(p);

    while (lx_is_word(p->tok.kind)) {
        ps_word *word = linc_array_push(&cmd->for_st.vals);
        if (parse_word(word, p) == -1)
            return -1;
    }

    eat_newlines(p);

    if (parse_ast_pair(&cmd->for_st.body, LX_TOK_LBRACE, LX_TOK_RBRACE,
                true, p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
PARSE_FUNC(parse_func, ps_cmd, cmd) {
    cmd->kind = PS_CMD_FUNC;
    cmd->ast = p->ast;
    cmd->func = (ps_func){
        .body = { .allo = p->ast->allo, .chains.allo = p->ast->allo },
    };

    if (p->tok.kind != LX_TOK_TEXT) {
        err_tok(p);
        return -1;
    }

    cmd->func.name = strndup_alloc(
        p->tok.start,
        SPANLEN(&p->tok),
        &p->ast->allo
    );

    tok_advance(p);

    if (tok_expect(LX_TOK_LPAREN, p) == -1)
        return -1;

    if (tok_expect(LX_TOK_RPAREN, p) == -1)
        return -1;

    eat_newlines(p);

    if (parse_ast_pair(&cmd->func.body, LX_TOK_LBRACE, LX_TOK_RBRACE,
                true, p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
PARSE_FUNC(parse_case, ps_switch, switch_st) {
    ps_case *case_st = linc_array_push(&switch_st->cases);
    *case_st = (ps_case){
        .body.allo = p->ast->allo,
        .body.chains.allo = p->ast->allo,
        .patterns.allo = p->ast->allo,
    };

    if (get_special(p) != LX_SP_CASE) {
        err_tok(p);
        return -1;
    }

    tok_advance(p);

    while (lx_is_word(p->tok.kind)) {
        ps_word *pattern = linc_array_push(&case_st->patterns);
        *pattern = (ps_word){
            .parts.allo = p->ast->allo,
        };

        if (parse_word(pattern, p) == -1)
            return -1;
    }

    if (!TOKIN(p->tok.kind, LX_TOK_SEMI, LX_TOK_NL)) {
        err_tok(p);
        return -1;
    }

    if (p->tok.kind == LX_TOK_SEMI)
        tok_advance(p);

    eat_newlines(p);

    if (parse_ast(&case_st->body, LXSET(LX_TOK_RBRACE, LX_SP_CASE), p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
PARSE_FUNC(parse_switch, ps_cmd, cmd) {
    cmd->kind = PS_CMD_SWITCH;
    cmd->switch_st = (ps_switch){
        .cases.allo = p->ast->allo,
    };

    if (get_special(p) != LX_SP_SWITCH) {
        err_tok(p);
        return -1;
    }

    tok_advance(p);

    if (parse_word(&cmd->switch_st.expr, p) == -1)
        return -1;

    if (tok_expect(LX_TOK_LBRACE, p) == -1)
        return -1;

    eat_newlines(p);

    while (get_special(p) == LX_SP_CASE)
        if (parse_case(&cmd->switch_st, p) == -1)
            return -1;

    if (tok_expect(LX_TOK_RBRACE, p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
static bool is_simple(ps_parse *p) {
    return lx_is_word(p->tok.kind) || lx_is_redir(p->tok.kind)
                                   || is_io_num(p);
}

[[nodiscard]]
PARSE_FUNC(parse_simple, ps_cmd, cmd) {
    if (!is_simple(p)) {
        err_tok(p);
        return -1;
    }

    while (is_simple(p)) {
        if (lx_is_redir(p->tok.kind) || is_io_num(p)) {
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
static int parse_special(ps_cmd *cmd, ps_parse *p) {
    if (get_special(p) == LX_SP_NONE) {
        err_tok(p);
        return -1;
    }

    switch (get_special(p)) {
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
        if (value)
            push_source(value, p);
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
    } else if (get_special(p) != LX_SP_NONE) {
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
    while (lx_is_redir(p->tok.kind) || is_io_num(p))
        if (parse_redir(linc_array_push(&cmd->redirs), p) == -1)
            return -1;

    return 0;
}

[[nodiscard]]
static int parse_pline(ps_pline *pline, ps_parse *p) {
    *pline = (ps_pline){
        .cmds.allo = p->ast->allo,
        .i = p->tok.i,
    };

    while (p->tok.kind == LX_TOK_TEXT && get_special(p) == LX_SP_NEGATE) {
        pline->negated = !pline->negated;
        tok_advance(p);
    }

    if (parse_cmd(linc_array_push(&pline->cmds), p) == -1)
        return -1;

    while (p->tok.kind == LX_TOK_PIPE) {
        tok_advance(p);
        eat_newlines(p);

        if (parse_cmd(linc_array_push(&pline->cmds), p) == -1)
            return -1;
    }

    return 0;
}

[[nodiscard]]
static int parse_andor(ps_andor *andor, ps_parse *p) {
    ps_andor_op op =
        (p->tok.kind == LX_TOK_AND_IF) ? PS_AND_IF :
        (p->tok.kind == LX_TOK_OR_IF)  ? PS_OR_IF  : PS_NO_IF;

    if (op != PS_NO_IF)
        tok_advance(p);

    eat_newlines(p);

    *andor = (ps_andor){
        .op = op,
        .i = p->tok.i,
    };

    if (parse_pline(&andor->pline, p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
static int parse_chain(ps_chain *chain, ps_parse *p) {
    *chain = (ps_chain){
        .andors.allo = p->ast->allo,
        .i = p->tok.i,
    };

    if (TOKIN(p->tok.kind, LX_TOK_AND_IF, LX_TOK_OR_IF)) {
        err_tok(p);
        return -1;
    }

    if (parse_andor(linc_array_push(&chain->andors), p) == -1)
        return -1;

    while (TOKIN(p->tok.kind, LX_TOK_AND_IF, LX_TOK_OR_IF))
        if (parse_andor(linc_array_push(&chain->andors), p) == -1)
            return -1;

    if (p->tok.kind == LX_TOK_AMPER) {
        chain->bg = true;
        tok_advance(p);
    }

    return 0;
}

[[nodiscard]]
static bool check_delims(int delims[], ps_parse *p) {
    for (int *delim = delims; *delim != -1; ++delim) {
        if (*delim >= LX_SP_FIRST && *delim <= LX_SP_LAST) {
            if (*delim == (int)get_special(p))
                return true;
        } else {
            if (*delim == (int)p->tok.kind)
                return true;
        }
    }

    return false;
}

static bool recover_to_delim(int delims[], ps_parse *p) {
    p->recovering = true;
    while (!check_delims(delims, p) && p->tok.kind != LX_TOK_EOF) {
        if (!ARRLAST(&p->ast->toks)->err_tok)
            err_tok(p);
        tok_advance(p);
    }
    p->recovering = false;

    return (p->tok.kind != LX_TOK_EOF);
}

[[nodiscard]]
static int parse_ast(ps_ast *ast, int delims[], ps_parse *p) {
    eat_newlines(p);

    while (true) {
        ps_chain *chain = linc_array_push(&ast->chains);
        if (parse_chain(chain, p) == -1)
            return -1;

        bool found_sep = false;

        if (p->tok.kind == LX_TOK_SEMI) {
            tok_advance(p);
            found_sep = true;
        }

        while (p->tok.kind == LX_TOK_NL) {
            tok_advance(p);
            found_sep = true;
        }

        if (check_delims(delims, p))
            break;

        if (!found_sep) {
            err_tok(p);
            return -1;
        }
    }

    return 0;
}

[[nodiscard]]
static int parse_ast_delim(ps_ast *ast, int delims[], bool skip_ws,
        ps_parse *p) {
    lx_mode m = CUR_LEX(p)->mode;
    lx_set_mode(CUR_LEX(p), LX_M_NOQ);

    if (parse_ast(ast, delims, p))
        goto fail;

    lx_set_mode(CUR_LEX(p), m);

    if (skip_ws && p->tok.kind == LX_TOK_SPACE)
        tok_advance_ws(p);

    return 0;

fail:
    if (p->opts.cont_on_err) {
        lx_set_mode(CUR_LEX(p), m);
        return (recover_to_delim(delims, p)) ? 0 : -1;
    }

    lx_set_mode(CUR_LEX(p), m);
    return -1;
}

[[nodiscard]]
static int parse_ast_pair(ps_ast *ast, lx_kind a, lx_kind b, bool skip_ws,
        ps_parse *p) {
    lx_mode m = CUR_LEX(p)->mode;
    lx_set_mode(CUR_LEX(p), LX_M_NOQ);

    if (tok_expect(a, p) == -1)
        goto fail;

    if (parse_ast(ast, LXSET(b), p) == -1)
        goto fail;

    if (p->tok.kind != b)
        goto fail;

    lx_set_mode(CUR_LEX(p), m);
    tok_advance_ws(p);

    if (skip_ws && p->tok.kind == LX_TOK_SPACE)
        tok_advance_ws(p);

    return 0;

fail:
    if (p->opts.cont_on_err) {
        bool found_delim = recover_to_delim(LXSET(b), p);

        lx_set_mode(CUR_LEX(p), m);
        tok_advance_ws(p);

        if (!found_delim)
            return -1;

        if (skip_ws && p->tok.kind == LX_TOK_SPACE)
            tok_advance_ws(p);

        return 0;
    }

    lx_set_mode(CUR_LEX(p), m);
    return -1;
}

ps_parse ps_create(const char *src, size_t n, ps_opt popts) {
    assert(src);

    return (ps_parse){
        .opts = popts,
        .l = lx_create(src, n),
    };
}

[[nodiscard]]
static int parse_single(ps_parse *p) {
    while (p->tok.kind != LX_TOK_EOF) {
        ps_chain *chain = linc_array_push(&p->ast->chains);

        if (parse_chain(chain, p) == PS_ERROR)
            if (!p->opts.cont_on_err)
                return PS_ERROR;

        if (p->tok.kind == LX_TOK_EOF)
            return PS_OK;

        if (!TOKIN(p->tok.kind, LX_TOK_SEMI, LX_TOK_NL)) {
            err_tok(p);

            if (!p->opts.cont_on_err)
                return PS_ERROR;

            return -1;
        } else if (p->tok.kind == LX_TOK_SEMI) {
            tok_advance(p);
            eat_newlines(p);
        } else if (p->tok.kind == LX_TOK_NL) {
            tok_advance(p);
            break;
        }
    }

    return PS_OK;
}

[[nodiscard]]
static int parse_all(ps_parse *p) {
    while (p->opts.parse_all && p->tok.kind != LX_TOK_EOF) {
        if (parse_ast(p->ast, LXSET(LX_TOK_EOF), p) == -1) {
            if (!p->opts.cont_on_err)
                return PS_ERROR;

            if (p->tok.kind != LX_TOK_EOF)
                tok_advance(p);

            continue;
        }

        if (p->tok.kind != LX_TOK_EOF) {
            err_tok(p);

            if (!p->opts.cont_on_err)
                return PS_ERROR;

            tok_advance(p);
        }
    }

    return PS_OK;
}

int ps_next(ps_parse *p, ps_ast **ast) {
    assert(p && ast);

    *ast = nullptr;
    p->ast = ast_create();
    p->pend_hdocs = (da_hdocp){ .allo = p->ast->allo };

    *linc_array_push(&p->ast->srcs) = (ps_src){
        .l = p->l,
    };

    tok_advance(p);
    eat_newlines(p);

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

    for (size_t i = 0; i < p->tok.n; ++i)
        if (p->tok.start[i] == '\n')
            --p->l.line_n;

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
