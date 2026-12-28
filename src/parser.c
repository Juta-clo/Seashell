#include "parser.h"
#include "arena.h"
#include "linc/array.h"
#include "utils.h"
#include "ast.h"

#define TOK_ADV_WS   1
#define TOK_ADV_REQ  2

#define IN_NESTED_SRC(_p) \
    ((_p)->ast->lstack.size > 1)

#define CUR_SRC(_p) \
    (*(*ARRLAST(&(_p)->ast->lstack)))

#define CUR_LEX(_p) \
    ((*ARRLAST(&(_p)->ast->lstack))->l)

#define PARSE_FUNC(_func, _node_type, _type, _arg) \
    static int _func##_impl(_type *_arg, ps_parse *p); \
    \
    [[nodiscard]] \
    static int _func(_type *_arg, ps_parse *p) { \
        parse_enter(#_node_type, PS_NODE_##_node_type, p); \
        int status = _func##_impl(_arg, p); \
        parse_exit(#_node_type, PS_NODE_##_node_type, status, p); \
        return status; \
    } \
    \
    static int _func##_impl(_type *_arg, ps_parse *p) \

static void err_tok(ps_parse *p);
static void push_source(const char *src, ps_parse *p);
static bool recover_to_delim(int delims[], ps_parse *p);
static int parse_ast(ps_ast *ast, int delims[], ps_parse *p);
static int parse_ast_delim(ps_ast *ast, int delims[], bool skip_ws,
        ps_parse *p);
static int parse_ast_pair(ps_ast *ast, lx_kind a, lx_kind b, bool skip_ws,
        ps_parse *p);
static int parse_chain(ps_chain *chain, ps_parse *p);
static void tok_advance(ps_parse *p, uint64_t flags);
static int tok_expect(lx_kind kind, uint64_t flags, ps_parse *p);

static void parse_exit(const char *node_str, ps_node_type node_type,
        int status, ps_parse *p) {
    assert(p);

    linc_array_delete(&p->node_stack, p->node_stack.size - 1, 1);

    if (status == -1 && !ARRLAST(&p->ast->toks)->err_tok)
        err_tok(p);

    if (p->opts.node_cb) {
        p->opts.node_cb(&(ps_node_ctx){
            .action_type = PS_NODE_EXIT,
            .node_type = node_type,
            .node_str = node_str,
        }, p->opts.user);
    }
}

static void parse_enter(const char *node_str, ps_node_type node_type,
        ps_parse *p) {
    assert(p);

    *linc_array_push(&p->node_stack) = node_type;

    if (p->opts.node_cb) {
        p->opts.node_cb(&(ps_node_ctx){
            .action_type = PS_NODE_ENTER,
            .node_type = node_type,
            .node_str = node_str,
        }, p->opts.user);
    }
}

static void try_trace_tok(ps_node_action type, ps_parse *p) {
    assert(type == PS_NODE_ERROR || type == PS_NODE_ADVANCE);

    if (p->opts.node_cb) {
        p->opts.node_cb(&(ps_node_ctx){
            .action_type = type,
            .node_type = *ARRLAST(&p->node_stack),
            .ctok = p->ctok,
            .ntok = p->ntok,
            .mode = CUR_LEX(p).mode,
            .recovering = p->recovering,
        }, p->opts.user);
    }
}

static void err_tok(ps_parse *p) {
    if (!p->recovering)
        try_trace_tok(PS_NODE_ERROR, p);

    if (p->opts.print_err) {
        linc_string msg = LINC_STRING_INIT;

        if (!p->opts.interactive && p->opts.file) {
            linc_string_appendf(&msg, "%s:%zu ",
                    p->opts.file, CUR_SRC(p).line_n + 1);
        } else {
            linc_string_appendf(&msg, "sea: ");
        }

        linc_string_append(&msg, "parse error near ");

        if (p->ntok.kind == LX_TOK_EOF) {
            linc_string_append(&msg, "'eof'");
        } else if (p->ntok.kind == LX_TOK_NL) {
            linc_string_append(&msg, "'\\n'");
        } else {
            linc_string_appendf(&msg, "'%.*s'",
                (int)SPANLEN(&p->ntok), p->ntok.start);
        }

        fprintf(stderr, "%s\n", msg.cstr);
        linc_string_free(&msg);

        if (p->opts.err_cb) {
            int lines = CUR_SRC(p).line_n + 1;
            lx_lex l = lx_create(CUR_LEX(p).src, CUR_LEX(p).src_n);
            lx_tok tp = {0};

            lx_set_mode(&l, LX_M_LINES);

            while (lines != 0) {
                lx_tok t = lx_next(&l);

                if (t.kind == LX_TOK_EOF)
                    break;

                if (t.kind == LX_TOK_NL)
                    --lines;

                if (t.start <= p->ntok.start && t.end >= p->ntok.end) {
                    if (t.kind == LX_TOK_NL && tp.kind == LX_TOK_TEXT)
                        t = tp;

                    linc_string_appendf(&msg, "%.*s", (int)t.n, t.start);

                    size_t msg_n = msg.len;

                    if (t.kind != LX_TOK_NL)
                        linc_string_append(&msg, "\n");

                    linc_string_appendf(&msg, "%*s",
                        (int)MIN((size_t)(p->ntok.start - t.start), t.n), "");

                    int marker_n = MAX((int)p->ntok.n, 1);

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
    if (p->ntok.kind != LX_TOK_TEXT)
        return false;
    if (lx_peek_tok(&CUR_LEX(p), 1).kind != LX_TOK_LPAREN)
        return false;
    if (lx_peek_tok(&CUR_LEX(p), 2).kind != LX_TOK_RPAREN)
        return false;

    return true;
}

static void read_hdoc_script(ps_parse *p) {
    ps_hdoc *hdoc = p->pend_hdocs.data[0];
    const char *delim = hdoc->delim.start;
    linc_string out = LINC_STRING_INIT;

    out.allo = p->ast->allo;
    lx_set_mode(&CUR_LEX(p), LX_M_LINES);
    tok_advance(p, 0);

    while (TOKIN(p->ntok.kind, LX_TOK_TEXT, LX_TOK_NL, LX_TOK_EOF)) {
        if (p->ntok.kind == LX_TOK_EOF)
            break;

        if (TOKIN(p->ntok.kind, LX_TOK_TEXT)) {
            if (p->ntok.n == SPANLEN(&hdoc->delim) &&
                strncmp(p->ntok.start, delim, SPANLEN(&hdoc->delim)) == 0) {
                break;
            }

            linc_string_append_n(&out, p->ntok.start, p->ntok.n);
            tok_advance(p, 0);
        }

        if (p->ntok.kind == LX_TOK_NL) {
            tok_advance(p, 0);
            linc_string_append(&out, "\n");
        }
    }

    lx_set_mode(&CUR_LEX(p), LX_M_NOQ);
    hdoc->body = out.cstr;

    if (p->ntok.kind == LX_TOK_TEXT)
        tok_advance(p, 0);
}

static void read_hdoc_input(ps_parse *p) {
    ps_hdoc *hdoc = p->pend_hdocs.data[0];
    const char *delim = hdoc->delim.start;
    linc_string out = LINC_STRING_INIT;

    out.allo = p->ast->allo;

    while (true) {
        char *line = p->opts.input_cb(delim, SPANLEN(&hdoc->delim));
        if (!line)
            break;

        if (strlen(line) == SPANLEN(&hdoc->delim) &&
            strncmp(line, delim, SPANLEN(&hdoc->delim)) == 0) {
            free(line);
            break;
        }

        linc_string_appendf(&out, "%s\n", line);
        free(line);
    }

    hdoc->body = out.cstr;
}

static void tok_advance(ps_parse *p, uint64_t flags) {
    if (p->ntok.kind == LX_TOK_NL && CUR_LEX(p).mode != LX_M_LINES) {
        while (p->pend_hdocs.size > 0) {
            if (p->opts.input_cb) {
                read_hdoc_input(p);
            } else {
                read_hdoc_script(p);
            }

            linc_array_delete(&p->pend_hdocs, 0, 1);
        }
    }

    p->ctok = p->ntok;
    p->ntok = lx_next(&CUR_LEX(p));
    try_trace_tok(PS_NODE_ADVANCE, p);

    if (IN_NESTED_SRC(p) && p->ntok.kind == LX_TOK_EOF) {
        linc_array_delete(&p->ast->lstack, p->ast->lstack.size - 1, 1);
        tok_advance(p, flags);
        return;
    }

    if (!IN_NESTED_SRC(p) && p->ntok.kind == LX_TOK_EOF) {
        if (flags & TOK_ADV_REQ && p->opts.input_cb) {
            char *input = p->opts.input_cb("", 0);

            if (input) {
                push_source(input, p);
                tok_advance(p, flags);
                free(input);
            }
        }
    }

    if (p->ntok.kind != LX_TOK_SPACE) {
        *linc_array_push(&p->ast->toks) = (ps_tok_info){
            .tok = p->ntok, .mode = CUR_LEX(p).mode,
        };
    } else if (!(flags & TOK_ADV_WS)) {
        tok_advance(p, flags);
    }
}

static void eat_newlines(ps_parse *p, uint64_t flags) {
    while (p->ntok.kind == LX_TOK_NL)
        tok_advance(p, flags);
}

[[nodiscard]]
static int tok_expect(lx_kind kind, uint64_t flags, ps_parse *p) {
    if (p->ntok.kind != kind)
        return -1;

    tok_advance(p, flags);

    return 0;
}

[[nodiscard]]
static int try_get_alias(char **value, ps_parse *p) {
    *value = nullptr;

    if (p->ntok.kind != LX_TOK_TEXT)
        return 0;

    if (lx_is_word(lx_peek_tok(&CUR_LEX(p), 1).kind))
        return 0;

    char *alias = strndup(p->ntok.start, SPANLEN(&p->ntok));

    void *tmp;
    int found = mp_lookup(p->opts.aliases, alias, SPANLEN(&p->ntok), &tmp);
    *value = tmp;

    if (found && STREQ(alias, *value)) {
        free(alias);
        return -1;
    }

    free(alias);

    return 0;
}

/* push alias */
static void push_source(const char *src, ps_parse *p) {
    ps_source *source = ast_src_create(src, strlen(src));
    *linc_array_push(&p->ast->sources) = source;
    *linc_array_push(&p->ast->lstack) = source;
}

[[nodiscard]]
static lx_special get_special(ps_parse *p) {
    if (p->ntok.kind != LX_TOK_TEXT)
        return LX_SP_NONE;

    return lx_get_spec(p->ntok.start, SPANLEN(&p->ntok));
}

PARSE_FUNC(parse_text, TEXT, ps_atom, atom) {
    *atom = (ps_atom){
        .type = PS_ATOM_TEXT,
    };

    if (!TOKIN(p->ntok.kind, LX_TOK_TEXT, LX_TOK_TILDE))
        return -1;

    atom->text = strndup_alloc(
        p->ntok.start,
        SPANLEN(&p->ntok),
        &p->ast->allo
    );

    tok_advance(p, TOK_ADV_WS);

    return 0;
}

PARSE_FUNC(parse_escape, ESCAPE, ps_atom, atom) {
    *atom = (ps_atom){
        .type = PS_ATOM_ESCAPE,
    };

    if (p->ntok.kind != LX_TOK_BACKSL)
        return -1;

    atom->text = strndup_alloc(
        &p->ntok.start[1],
        SPANLEN(&p->ntok) - 1,
        &p->ast->allo
    );

    tok_advance(p, TOK_ADV_WS);

    return 0;
}

PARSE_FUNC(parse_var, VAR, ps_atom, atom) {
    *atom = (ps_atom){
        .type = PS_ATOM_VAR,
    };

    if (p->ntok.kind != LX_TOK_VAR)
        return -1;

    atom->var.name = strndup_alloc(
        &p->ntok.start[1],
        SPANLEN(&p->ntok) - 1,
        &p->ast->allo
    );

    tok_advance(p, TOK_ADV_WS);

    return 0;
}

PARSE_FUNC(parse_tilde, TILDE, ps_atom, atom) {
    *atom = (ps_atom){
        .type = PS_ATOM_HOME,
    };

    if (p->ntok.kind != LX_TOK_TILDE)
        return -1;

    tok_advance(p, TOK_ADV_WS);

    return 0;
}

PARSE_FUNC(parse_cmdsub, CMDSUB, ps_atom, atom) {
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

PARSE_FUNC(parse_procsub, PROCSUB, ps_atom, atom) {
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
    part->end = p->ntok.end;
    lx_set_mode(&CUR_LEX(p), LX_M_NOQ);
}

PARSE_FUNC(parse_dblq, DBLQ, ps_part, part) {
    assert(part && p);

    *part = (ps_part){
        .atoms.allo = p->ast->allo,
        .quote = PS_Q_DOUBLE,
        .start = p->ntok.start,
    };

    if (p->ntok.kind != LX_TOK_DBLQ)
        return -1;

    lx_set_mode(&CUR_LEX(p), LX_M_DBLQ);
    tok_advance(p, TOK_ADV_WS);

    bool done = false;

    while (!done && lx_is_word(p->ntok.kind)) {
        switch (p->ntok.kind) {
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

    if (p->ntok.kind != LX_TOK_DBLQ)
        goto fail;

    end_part(part, p);
    tok_advance(p, TOK_ADV_WS);

    return 0;

fail:
    if (!p->opts.cont_on_err) {
        end_part(part, p);
        return -1;
    }

    bool found_delim = recover_to_delim(LXSET(LX_TOK_DBLQ), p);

    if (found_delim) {
        end_part(part, p);
        tok_advance(p, TOK_ADV_WS);
    } else {
        err_tok(p);
        end_part(part, p);
    }

    return 0;
}

PARSE_FUNC(parse_sglq, SGLQ, ps_part, part) {
    assert(part && p);

    *part = (ps_part){
        .atoms.allo = p->ast->allo,
        .quote = PS_Q_SINGLE,
        .start = p->ntok.start,
    };

    if (p->ntok.kind != LX_TOK_SGLQ)
        return -1;

    lx_set_mode(&CUR_LEX(p), LX_M_SGLQ);
    tok_advance(p, 0);

    if (p->ntok.kind == LX_TOK_TEXT)
        if (parse_text(linc_array_push(&part->atoms), p) == -1)
            goto fail;

    if (p->ntok.kind != LX_TOK_SGLQ)
        goto fail;

    end_part(part, p);
    tok_advance(p, TOK_ADV_WS);

    return 0;

fail:
    if (!p->opts.cont_on_err) {
        end_part(part, p);
        return -1;
    }

    bool found_delim = recover_to_delim(LXSET(LX_TOK_SGLQ), p);

    if (found_delim) {
        end_part(part, p);
        tok_advance(p, TOK_ADV_WS);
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

    lx_tok t = lx_peek_tok(&CUR_LEX(p), 1);

    if (t.kind == LX_TOK_TEXT)
        return *t.start == '/';

    return (!lx_is_word(t.kind));
}

PARSE_FUNC(parse_noq, NOQ, ps_word, word) {
    ps_part *part = linc_array_push(&word->parts);
    *part = (ps_part){
        .atoms.allo = p->ast->allo,
        .quote = PS_Q_NONE,
        .start = p->ntok.start,
    };

    int status = -1;
    bool done = false;

    while (!done && lx_is_word(p->ntok.kind)) {
        switch (p->ntok.kind) {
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
                    goto done;
            }
            break;
        default:
            done = true;
            break;
        }
    }

    status = 0;

done:
    part->end = p->ctok.end;
    return status;
}

PARSE_FUNC(parse_word, WORD, ps_word, word) {
    *word = (ps_word){
        .parts.allo = p->ast->allo,
        .start = p->ntok.start,
    };

    if (!lx_is_word(p->ntok.kind))
        goto fail;

    while (lx_is_word(p->ntok.kind)) {
        switch (p->ntok.kind) {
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

    word->end = p->ctok.end;

    /* Word needs to end with delim */
    if (lx_is_word(p->ntok.kind))
        goto fail;

    /* If it was a space, skip it */
    if (p->ntok.kind == LX_TOK_SPACE)
        tok_advance(p, 0);

    return 0;

fail:
    if (!p->opts.cont_on_err)
        return -1;

    while (lx_is_word(p->ntok.kind))
        tok_advance(p, TOK_ADV_WS);

    word->end = p->ntok.end;
    return -1;
}

[[nodiscard]]
static bool is_io_num(ps_parse *p) {
    if (p->ntok.kind != LX_TOK_TEXT)
        return false;

    if (!lx_is_redir(lx_peek_tok(&CUR_LEX(p), 1).kind))
        return false;

    for (const char *c = p->ntok.start; c != p->ntok.end; ++c)
        if (*c < 48 || *c > 57)
            return false;

    return true;
}

PARSE_FUNC(parse_io_num, IO_NUM, int, io_num) {
    if (!is_io_num(p))
        return -1;

    for (const char *c = p->ntok.start; c != p->ntok.end; ++c) {
        if (c != p->ntok.start)
            *io_num *= 10;
        *io_num += *c - 48;
    }

    tok_advance(p, 0);

    if (!lx_is_redir(p->ntok.kind))
        return -1;

    return 0;
}

PARSE_FUNC(parse_hdoc, HDOC, ps_hdoc, hdoc) {
    *hdoc = (ps_hdoc){0};

    if (parse_word(&hdoc->delim, p) == -1)
        return -1;

    *linc_array_push(&p->pend_hdocs) = hdoc;

    return 0;
}

PARSE_FUNC(parse_redir, REDIR, ps_redir, redir) {
    *redir = (ps_redir){0};

    if (is_io_num(p)) {
        if (parse_io_num(&redir->io_num, p) == -1)
            return -1;
    } else if (lx_is_redir(p->ntok.kind)) {
        redir->io_num = lx_get_default_redir_fd(p->ntok.kind);
    } else {
        return -1;
    }

    if (p->ntok.kind == LX_TOK_HDOC)
        redir->is_hdoc = true;

    if (p->ntok.kind == LX_TOK_APPEND)
        redir->append = true;

    if (TOKIN(p->ntok.kind, LX_TOK_FD_IN, LX_TOK_RDR_IN, LX_TOK_HDOC))
        redir->rdr_in = true;

    if (p->ntok.kind == LX_TOK_FD_IN || p->ntok.kind == LX_TOK_FD_OUT)
        redir->fd_dup = true;

    if (p->ntok.kind == LX_TOK_RDR_EXCL)
        redir->no_clob = true;

    if (p->ntok.kind == LX_TOK_RDR_IO)
        redir->in_out = true;

    tok_advance(p, 0);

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

PARSE_FUNC(parse_bgroup, BGROUP, ps_cmd, cmd) {
    cmd->kind = PS_CMD_BGROUP;
    cmd->bgroup = (ps_ast){
        .allo = p->ast->allo,
        .chains.allo = p->ast->allo,
    };

    if (parse_ast_pair(&cmd->bgroup, LX_TOK_LBRACE, LX_TOK_RBRACE,
                true, p) == -1)
        return -1;

    return 0;
}

PARSE_FUNC(parse_subsh, SUBSH, ps_cmd, cmd) {
    cmd->kind = PS_CMD_SUBSH;
    cmd->subsh = (ps_ast){
        .allo = p->ast->allo,
        .chains.allo = p->ast->allo,
    };

    if (parse_ast_pair(&cmd->subsh, LX_TOK_LPAREN, LX_TOK_RPAREN,
                true, p) == -1)
        return -1;

    return 0;
}

PARSE_FUNC(parse_if_part, IF_PART, ps_if_part, part) {
    *part = (ps_if_part){
        .cond.allo = p->ast->allo,
        .cond.chains.allo = p->ast->allo,
        .body.allo = p->ast->allo,
        .body.chains.allo = p->ast->allo
    };

    if (!lx_is_word(p->ntok.kind) || (get_special(p) != LX_SP_IF &&
            get_special(p) != LX_SP_ELSE))
        return -1;

    if (get_special(p) == LX_SP_ELSE)
        tok_advance(p, 0);

    if (lx_is_word(p->ntok.kind) && get_special(p) == LX_SP_IF) {
        part->has_cond = true;

        tok_advance(p, 0);

        if (parse_ast_delim(&part->cond, LXSET(LX_TOK_LBRACE), true, p) == -1)
            return -1;
    }

    if (parse_ast_pair(&part->body, LX_TOK_LBRACE, LX_TOK_RBRACE,
                true, p) == -1)
        return -1;

    return 0;
}

PARSE_FUNC(parse_if, IF, ps_cmd, cmd) {
    if (!lx_is_word(p->ntok.kind) || get_special(p) != LX_SP_IF)
        return -1;

    cmd->kind = PS_CMD_IF;
    cmd->if_st = (ps_if){
        .parts = { .allo = p->ast->allo, },
    };

    bool on_first = true;
    bool found_final = false;

    while (lx_is_word(p->ntok.kind) && (get_special(p) == LX_SP_IF ||
                get_special(p) == LX_SP_ELSE)) {
        if (found_final)
            return -1;

        if (!on_first && get_special(p) == LX_SP_IF)
            return -1;

        ps_if_part *part = linc_array_push(&cmd->if_st.parts);
        if (parse_if_part(part, p) == -1)
            return -1;

        on_first = false;
        found_final = !part->has_cond;
    }

    return 0;
}

PARSE_FUNC(parse_while, WHILE, ps_cmd, cmd) {
    if (!lx_is_word(p->ntok.kind) || get_special(p) != LX_SP_WHILE)
        return -1;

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

    tok_advance(p, 0);

    if (parse_ast(&cmd->while_st.cond, LXSET(LX_TOK_LBRACE), p) == -1)
        return -1;

    if (parse_ast_pair(&cmd->while_st.body, LX_TOK_LBRACE, LX_TOK_RBRACE,
                true, p) == -1)
        return -1;

    return 0;
}

PARSE_FUNC(parse_for, FOR, ps_cmd, cmd) {
    if (get_special(p) != LX_SP_FOR)
        return -1;

    tok_advance(p, 0);

    cmd->kind = PS_CMD_FOR;
    cmd->for_st = (ps_for){
        .ind = { .parts.allo = p->ast->allo, },
        .vals = { .allo = p->ast->allo, },
        .body = { .allo = p->ast->allo, .chains.allo = p->ast->allo, },
    };

    if (p->ntok.kind != LX_TOK_TEXT ||
            lx_peek_tok(&CUR_LEX(p), 1).kind != LX_TOK_SPACE)
        return -1;

    if (parse_word(&cmd->for_st.ind, p) == -1)
        return -1;

    if (get_special(p) != LX_SP_IN)
        return -1;

    tok_advance(p, 0);

    while (lx_is_word(p->ntok.kind)) {
        ps_word *word = linc_array_push(&cmd->for_st.vals);
        if (parse_word(word, p) == -1)
            return -1;
    }

    eat_newlines(p, TOK_ADV_REQ);

    if (parse_ast_pair(&cmd->for_st.body, LX_TOK_LBRACE, LX_TOK_RBRACE,
                true, p) == -1)
        return -1;

    return 0;
}

PARSE_FUNC(parse_func, FUNC, ps_cmd, cmd) {
    cmd->kind = PS_CMD_FUNC;
    cmd->ast = p->ast;
    cmd->func = (ps_func){
        .body = { .allo = p->ast->allo, .chains.allo = p->ast->allo },
    };

    if (p->ntok.kind != LX_TOK_TEXT)
        return -1;

    cmd->func.name = strndup_alloc(
        p->ntok.start,
        SPANLEN(&p->ntok),
        &p->ast->allo
    );

    tok_advance(p, 0);

    if (tok_expect(LX_TOK_LPAREN, 0, p) == -1)
        return -1;

    if (tok_expect(LX_TOK_RPAREN, TOK_ADV_REQ, p) == -1)
        return -1;

    eat_newlines(p, TOK_ADV_REQ);

    if (parse_ast_pair(&cmd->func.body, LX_TOK_LBRACE, LX_TOK_RBRACE,
                true, p) == -1)
        return -1;

    return 0;
}

PARSE_FUNC(parse_case, CASE, ps_switch, switch_st) {
    ps_case *case_st = linc_array_push(&switch_st->cases);
    *case_st = (ps_case){
        .body.allo = p->ast->allo,
        .body.chains.allo = p->ast->allo,
        .patterns.allo = p->ast->allo,
    };

    if (get_special(p) != LX_SP_CASE)
        return -1;

    tok_advance(p, 0);

    while (lx_is_word(p->ntok.kind)) {
        ps_word *pattern = linc_array_push(&case_st->patterns);
        *pattern = (ps_word){
            .parts.allo = p->ast->allo,
        };

        if (parse_word(pattern, p) == -1)
            return -1;
    }

    if (!TOKIN(p->ntok.kind, LX_TOK_SEMI, LX_TOK_NL))
        return -1;

    if (p->ntok.kind == LX_TOK_SEMI)
        tok_advance(p, 0);

    eat_newlines(p, 0);

    if (parse_ast(&case_st->body, LXSET(LX_TOK_RBRACE, LX_SP_CASE), p) == -1)
        return -1;

    return 0;
}

PARSE_FUNC(parse_switch, SWITCH, ps_cmd, cmd) {
    cmd->kind = PS_CMD_SWITCH;
    cmd->switch_st = (ps_switch){
        .cases.allo = p->ast->allo,
    };

    if (get_special(p) != LX_SP_SWITCH)
        return -1;

    tok_advance(p, 0);

    if (parse_word(&cmd->switch_st.expr, p) == -1)
        return -1;

    if (tok_expect(LX_TOK_LBRACE, 0, p) == -1)
        return -1;

    eat_newlines(p, 0);

    while (get_special(p) == LX_SP_CASE)
        if (parse_case(&cmd->switch_st, p) == -1)
            return -1;

    if (tok_expect(LX_TOK_RBRACE, 0, p) == -1)
        return -1;

    return 0;
}

[[nodiscard]]
static bool is_simple(ps_parse *p) {
    return lx_is_word(p->ntok.kind) || lx_is_redir(p->ntok.kind)
                                   || is_io_num(p);
}

PARSE_FUNC(parse_simple, SIMPLE, ps_cmd, cmd) {
    if (!is_simple(p))
        return -1;

    while (is_simple(p)) {
        if (lx_is_redir(p->ntok.kind) || is_io_num(p)) {
            if (parse_redir(linc_array_push(&cmd->redirs), p) == -1)
                return -1;
        } else if (lx_is_word(p->ntok.kind)) {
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

PARSE_FUNC(parse_cmd, CMD, ps_cmd, cmd) {
    *cmd = (ps_cmd){
        .simple.words.allo = p->ast->allo,
        .redirs.allo = p->ast->allo,
        .i = p->ntok.i
    };

    if (p->opts.aliases) {
        char *value;
        if (try_get_alias(&value, p) == -1)
            return -1;
        if (value) {
            push_source(value, p);
            tok_advance(p, 0);
        }
    }

    if (p->ntok.kind == LX_TOK_LPAREN) {
        if (parse_subsh(cmd, p) == -1)
            return -1;
    } else if (p->ntok.kind == LX_TOK_LBRACE) {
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
        return -1;
    }

    /* For any trailing redirects on non simple commands */
    while (lx_is_redir(p->ntok.kind) || is_io_num(p))
        if (parse_redir(linc_array_push(&cmd->redirs), p) == -1)
            return -1;

    return 0;
}

PARSE_FUNC(parse_pline, PLINE, ps_pline, pline) {
    *pline = (ps_pline){
        .cmds.allo = p->ast->allo,
        .i = p->ntok.i,
    };

    while (p->ntok.kind == LX_TOK_TEXT && get_special(p) == LX_SP_NEGATE) {
        pline->negated = !pline->negated;
        tok_advance(p, 0);
    }

    if (parse_cmd(linc_array_push(&pline->cmds), p) == -1)
        return -1;

    while (p->ntok.kind == LX_TOK_PIPE) {
        tok_advance(p, TOK_ADV_REQ);
        eat_newlines(p, TOK_ADV_REQ);

        if (parse_cmd(linc_array_push(&pline->cmds), p) == -1)
            return -1;
    }

    return 0;
}

PARSE_FUNC(parse_andor, ANDOR, ps_andor, andor) {
    ps_andor_op op =
        (p->ntok.kind == LX_TOK_AND_IF) ? PS_AND_IF :
        (p->ntok.kind == LX_TOK_OR_IF)  ? PS_OR_IF  : PS_NO_IF;

    if (op != PS_NO_IF)
        tok_advance(p, TOK_ADV_REQ);

    eat_newlines(p, TOK_ADV_REQ);

    *andor = (ps_andor){
        .op = op,
        .i = p->ntok.i,
    };

    if (parse_pline(&andor->pline, p) == -1)
        return -1;

    return 0;
}

PARSE_FUNC(parse_chain, CHAIN, ps_chain, chain) {
    *chain = (ps_chain){
        .andors.allo = p->ast->allo,
        .i = p->ntok.i,
    };

    if (TOKIN(p->ntok.kind, LX_TOK_AND_IF, LX_TOK_OR_IF))
        return -1;

    if (parse_andor(linc_array_push(&chain->andors), p) == -1)
        return -1;

    while (TOKIN(p->ntok.kind, LX_TOK_AND_IF, LX_TOK_OR_IF))
        if (parse_andor(linc_array_push(&chain->andors), p) == -1)
            return -1;

    if (p->ntok.kind == LX_TOK_AMPER) {
        chain->bg = true;
        tok_advance(p, 0);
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
            if (*delim == (int)p->ntok.kind)
                return true;
        }
    }

    return false;
}

static bool recover_to_delim(int delims[], ps_parse *p) {
    p->recovering = true;
    while (!check_delims(delims, p) && p->ntok.kind != LX_TOK_EOF) {
        if (!ARRLAST(&p->ast->toks)->err_tok)
            err_tok(p);
        tok_advance(p, 0);
    }
    p->recovering = false;

    return (p->ntok.kind != LX_TOK_EOF);
}

[[nodiscard]]
static int parse_ast(ps_ast *ast, int delims[], ps_parse *p) {
    eat_newlines(p, TOK_ADV_REQ);

    while (true) {
        ps_chain *chain = linc_array_push(&ast->chains);
        if (parse_chain(chain, p) == -1)
            return -1;

        bool found_sep = false;

        if (p->ntok.kind == LX_TOK_SEMI) {
            tok_advance(p, 0);
            found_sep = true;
        }

        while (p->ntok.kind == LX_TOK_NL) {
            tok_advance(p, 0);
            found_sep = true;
        }

        if (check_delims(delims, p))
            break;

        if (!IN_NESTED_SRC(p) && p->ntok.kind == LX_TOK_EOF) {
            if (p->opts.input_cb) {
                char *src = p->opts.input_cb("", 0);
                if (src) {
                    push_source(src, p);
                    tok_advance(p, TOK_ADV_REQ);
                    free(src);

                    if (check_delims(delims, p))
                        break;
                }
            }
        }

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
    lx_mode m = CUR_LEX(p).mode;
    lx_set_mode(&CUR_LEX(p), LX_M_NOQ);

    if (parse_ast(ast, delims, p))
        goto fail;

    lx_set_mode(&CUR_LEX(p), m);

    if (skip_ws && p->ntok.kind == LX_TOK_SPACE)
        tok_advance(p, TOK_ADV_WS);

    return 0;

fail:
    if (p->opts.cont_on_err) {
        lx_set_mode(&CUR_LEX(p), m);
        return (recover_to_delim(delims, p)) ? 0 : -1;
    }

    lx_set_mode(&CUR_LEX(p), m);
    return -1;
}

[[nodiscard]]
static int parse_ast_pair(ps_ast *ast, lx_kind a, lx_kind b, bool skip_ws,
        ps_parse *p) {
    lx_mode m = CUR_LEX(p).mode;
    lx_set_mode(&CUR_LEX(p), LX_M_NOQ);

    if (tok_expect(a, TOK_ADV_REQ, p) == -1)
        goto fail;

    if (parse_ast(ast, LXSET(b), p) == -1)
        goto fail;

    if (p->ntok.kind != b)
        goto fail;

    lx_set_mode(&CUR_LEX(p), m);
    tok_advance(p, TOK_ADV_WS);

    if (skip_ws && p->ntok.kind == LX_TOK_SPACE)
        tok_advance(p, TOK_ADV_WS);

    return 0;

fail:
    if (p->opts.cont_on_err) {
        bool found_delim = recover_to_delim(LXSET(b), p);

        lx_set_mode(&CUR_LEX(p), m);
        tok_advance(p, TOK_ADV_WS);

        if (!found_delim)
            return -1;

        if (skip_ws && p->ntok.kind == LX_TOK_SPACE)
            tok_advance(p, TOK_ADV_WS);

        return 0;
    }

    lx_set_mode(&CUR_LEX(p), m);
    return -1;
}

ps_parse ps_create(ps_opt popts) {
    return (ps_parse){
        .opts = popts,
        .need_tok = true,
    };
}

[[nodiscard]]
static int parse_single(ps_parse *p) {
    while (p->ntok.kind != LX_TOK_EOF) {
        ps_chain *chain = linc_array_push(&p->ast->chains);

        if (parse_chain(chain, p) == PS_ERROR)
            if (!p->opts.cont_on_err)
                return PS_ERROR;

        if (p->ntok.kind == LX_TOK_EOF)
            return PS_OK;

        if (!TOKIN(p->ntok.kind, LX_TOK_SEMI, LX_TOK_NL)) {
            err_tok(p);

            if (!p->opts.cont_on_err)
                return PS_ERROR;

            return -1;
        } else if (p->ntok.kind == LX_TOK_SEMI) {
            tok_advance(p, 0);
            eat_newlines(p, 0);
        } else if (p->ntok.kind == LX_TOK_NL) {
            tok_advance(p, 0);

            /* We can't return with an active lexer stack, otherwise
             * we will leave p->tok at, for example, alias
             * text, and the next parser will reference it. */
            if (!IN_NESTED_SRC(p))
                break;
        }
    }

    return PS_OK;
}

[[nodiscard]]
static int parse_all(ps_parse *p) {
    while (p->opts.parse_all && p->ntok.kind != LX_TOK_EOF) {
        if (parse_ast(p->ast, LXSET(LX_TOK_EOF), p) == -1) {
            if (!p->opts.cont_on_err)
                return PS_ERROR;

            if (p->ntok.kind != LX_TOK_EOF)
                tok_advance(p, 0);

            continue;
        }

        if (p->ntok.kind != LX_TOK_EOF) {
            err_tok(p);

            if (!p->opts.cont_on_err)
                return PS_ERROR;

            tok_advance(p, 0);
        }
    }

    return PS_OK;
}

int ps_next(ps_parse *p, ps_source *source, ps_ast **ast) {
    assert(p && ast);

    *ast = nullptr;
    p->ast = ast_create(source);
    p->pend_hdocs = (da_hdocp){ .allo = p->ast->allo };
    p->node_stack = (da_node_type){ .allo = p->ast->allo };

    *linc_array_push(&p->node_stack) = PS_NODE_AST;
    *linc_array_push(&p->ast->lstack) = source;

    if (p->need_tok) {
        p->need_tok = false;
        tok_advance(p, 0);
    }

    eat_newlines(p, 0);

    if (p->ntok.kind == LX_TOK_EOF) {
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

    assert(!IN_NESTED_SRC(p));

    *ast = p->ast;
    return PS_OK;

fail:
    if (!p->opts.cont_on_err) {
        ast_release(p->ast);
        return PS_ERROR;
    } else {
        *ast = p->ast;
        return PS_OK;
    }
}
