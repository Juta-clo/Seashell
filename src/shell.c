#include <errno.h>
#include <fnmatch.h>

#include "shell.h"
#include "builtins.h"
#include "expander.h"
#include "input.h"
#include "jobs.h"
#include "linc/xsys.h"
#include "linc/array.h"
#include "parser.h"
#include "sigs.h"
#include "utils.h"
#include "variable.h"
#include "state.h"

#define WAIT_EXIT 193 /* +1 highest signal exit status */

static void subshell_setup(int type) {
    env.subsh |= type;

    job_clear();
    sig_restore(&env.og_mask);

    sig_block(SIGCHLD);
    sig_set_handler(SIGCHLD, signal_handler);

    add_var(&env.vars, "PID", nullptr, false, false);

    for (size_t i = 0; i < env.frames.size; ++i) {
        sh_frame *frame = &env.frames.data[i];

        for (size_t i = 0; i < ARRLEN(frame->saved_fds); ++i) {
            if (frame->saved_fds[i] != -1) {
                xclose(frame->saved_fds[i]);
                frame->saved_fds[i] = -1;
            }
        }
    }
}

static void cursor_left_anchor(void) {
    struct winsize ws;
    if (ioctl(env.tty_fd, TIOCGWINSZ, &ws) == -1)
        fatal("ioctl");

    printf("%*s\x1b[1G", ws.ws_col, "");
}

static bool same_ev_type(const proc_view *p1, const proc_view *p2) {
    return (p1->stat == p2->stat) &&
        (p2->stat == PROC_RUN ||
        (p2->stat == PROC_EXIT && p1->exit_stat == p2->exit_stat) ||
        (p1->stat == PROC_SIG && p1->term_sig == p2->term_sig) ||
        (p1->stat == PROC_STOP && p1->stop_sig == p2->stop_sig));
}

static void str_append_free(char *s, linc_string *base) {
    linc_string_append(base, s);
    free(s);
}

char *make_word_str(ps_word *word) {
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

char *make_redir_str(ps_redir *redir) {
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

    str_append_free(make_word_str(&redir->target), &out);

    char *redir_str = xstrdup(out.cstr);
    linc_string_free(&out);
    return redir_str;
}

char *make_case_str(ps_case *case_st) {
    linc_string out = LINC_STRING_INIT;

    linc_string_append(&out, "case ");

    for (size_t i = 0; i < case_st->patterns.size; ++i) {
        str_append_free(make_word_str(&case_st->patterns.data[i]), &out);

        if (i != case_st->patterns.size - 1)
            linc_string_append(&out, " ");
    }

    linc_string_append(&out, "; ");
    str_append_free(make_ast_str(&case_st->body), &out);
    linc_string_append(&out, ";");

    char *case_str = xstrdup(out.cstr);
    linc_string_free(&out);
    return case_str;
}

char *make_cmd_str(ps_cmd *cmd) {
    linc_string out = LINC_STRING_INIT;

    if (cmd->kind == PS_CMD_SUBSH) {
        char *ast_str = make_ast_str(&cmd->subsh);
        linc_string_appendf(&out, "(%s)", ast_str);
        free(ast_str);
    } else if (cmd->kind == PS_CMD_BGROUP) {
        char *ast_str = make_ast_str(&cmd->bgroup);
        linc_string_appendf(&out, "{ %s }", ast_str);
        free(ast_str);
    } else if (cmd->kind == PS_CMD_IF) {
        for (size_t i = 0; i < cmd->if_st.parts.size; ++i) {
            ps_if_part *part = &cmd->if_st.parts.data[i];

            if (i != 0)
                linc_string_append(&out, "else ");

            if (part->has_cond) {
                char *cond_str = make_ast_str(&part->cond);
                linc_string_appendf(&out, "if %s ", cond_str);
                free(cond_str);
            }

            char *body_str = make_ast_str(&part->body);
            linc_string_appendf(&out, "{ %s }",  body_str);
            free(body_str);
        }
    } else if (cmd->kind == PS_CMD_WHILE) {
        char *cond_str = make_ast_str(&cmd->while_st.cond);
        char *body_str = make_ast_str(&cmd->while_st.body);
        linc_string_appendf(&out, "while %s { %s }", cond_str, body_str);
        free(cond_str);
        free(body_str);
    } else if (cmd->kind == PS_CMD_FOR) {
        char *ind_str = make_word_str(&cmd->for_st.ind);
        linc_string_appendf(&out, "for %s in ", ind_str);
        free(ind_str);

        for (size_t i = 0; i < cmd->for_st.vals.size; ++i) {
            char *val_str = make_word_str(&cmd->for_st.vals.data[i]);
            linc_string_appendf(&out, "%s ", val_str);
            free(val_str);
        }

        char *body_str = make_ast_str(&cmd->for_st.body);
        linc_string_appendf(&out, "{ %s }", body_str);
        free(body_str);
    } else if (cmd->kind == PS_CMD_SIMPLE) {
        for (size_t word_i = 0; word_i < cmd->simple.words.size; ++word_i) {
            ps_word *word = &cmd->simple.words.data[word_i];

            str_append_free(make_word_str(word), &out);

            if (word_i != cmd->simple.words.size - 1)
                linc_string_append(&out, " ");
        }
    } else if (cmd->kind == PS_CMD_FUNC) {
        char *ast_str = make_ast_str(&cmd->func.body);
        linc_string_appendf(&out, "%s() { %s }", cmd->func.name, ast_str);
        free(ast_str);
    } else if (cmd->kind == PS_CMD_SWITCH) {
        char *word_str = make_word_str(&cmd->switch_st.expr);
        linc_string_appendf(&out, "switch %s { ", word_str);
        free(word_str);

        for (size_t i = 0; i < cmd->switch_st.cases.size; ++i) {
            char *case_str = make_case_str(&cmd->switch_st.cases.data[i]);
            linc_string_appendf(&out, "%s", case_str);
            free(case_str);
        }

        linc_string_append(&out, " }");
    } else {
        fatal("unexpected command type");
    }

    for (size_t redir_i = 0; redir_i < cmd->redirs.size; ++redir_i) {
        ps_redir *redir = &cmd->redirs.data[redir_i];

        linc_string_append(&out, " ");
        str_append_free(make_redir_str(redir), &out);
    }

    char *cmd_str = xstrdup(out.cstr);
    linc_string_free(&out);
    return cmd_str;
}

char *make_pline_str(ps_pline *pline) {
    linc_string out = LINC_STRING_INIT;

    if (pline->negated)
        linc_string_append(&out, "! ");

    for (size_t cmd_i = 0; cmd_i < pline->cmds.size; ++cmd_i) {
        ps_cmd *cmd = &pline->cmds.data[cmd_i];

        str_append_free(make_cmd_str(cmd), &out);

        if (cmd_i != pline->cmds.size - 1)
            linc_string_append(&out, " | ");
    }

    char *pline_str = xstrdup(out.cstr);
    linc_string_free(&out);
    return pline_str;
}

char *make_chain_str(ps_chain *chain) {
    ASSERT(chain && chain->andors.size > 0);

    linc_string out = LINC_STRING_INIT;

    for (size_t andor_i = 0; andor_i < chain->andors.size; ++andor_i) {
        ps_andor *andor = &chain->andors.data[andor_i];

        if (andor->op == PS_AND_IF) {
            linc_string_append(&out, " && ");
        } else if (andor->op == PS_OR_IF) {
            linc_string_append(&out, " || ");
        }

        str_append_free(make_pline_str(&andor->pline), &out);
    }

    if (chain->bg)
        linc_string_append(&out, " &");

    char *ast_str = xstrdup(out.cstr);
    linc_string_free(&out);
    return ast_str;
}

char *make_ast_str(ps_ast *ast) {
    linc_string out = LINC_STRING_INIT;

    for (size_t i = 0; i < ast->chains.size; ++i) {
        ps_chain *chain = &ast->chains.data[i];
        str_append_free(make_chain_str(chain), &out);

        if (i != ast->chains.size - 1)
            linc_string_append(&out, "; ");
    }

    char *ast_str = xstrdup(out.cstr);
    linc_string_free(&out);
    return ast_str;
}

void print_job_event(const job_event *jev, bool verbose) {
    if (env.input || jev->intr_sig)
        printf("\n");

    int init_off = printf("[%d] ", jev->jid);
    int last_len;
    int argv_off = 21;

    for (size_t i = 0; i < jev->pviews.size; ++i) {
        proc_view *pview = &jev->pviews.data[i];

        if (verbose || i == 0 || !same_ev_type(pview, &pview[-1])) {
            if (pview->stat == PROC_EXIT) {
                if (pview->exit_stat == 0) {
                    last_len = printf("done");
                } else {
                    last_len = printf("exit %d", pview->exit_stat);
                }
            } else if (pview->stat == PROC_RUN) {
                last_len = printf("running");
            } else if (pview->stat == PROC_SIG) {
                last_len = printf("%s", strsignal(pview->term_sig));
            } else if (pview->stat == PROC_STOP) {
                last_len = printf("%s", strsignal(pview->stop_sig));
            } else {
                argv_off -= 1;
            }

            int off = MAX(argv_off - (last_len + init_off), 2);
            printf("%*s", off, "");
        }

        if (verbose)
            printf("%d ", pview->pid);

        input_buf ibuf = input_get_cells(pview->cmd, 0);
        input_highlight(&ibuf, pview->cmd, strlen(pview->cmd), 0);

        for (size_t i = 0; i < ibuf.cells.size; ++i)
            input_draw_cell(&ibuf.cells.data[i], nullptr, true);

        input_free_cells(&ibuf);

        if (i != jev->pviews.size - 1) {
            printf (" ");

            input_buf ibuf = input_get_cells("|", 0);
            input_highlight_tok(0, 0, LX_TOK_PIPE, &ibuf, 0);

            for (size_t i = 0; i < ibuf.cells.size; ++i)
                input_draw_cell(&ibuf.cells.data[i], nullptr, true);

            input_free_cells(&ibuf);

            if (!verbose && same_ev_type(pview, &pview[1])) {
                printf(" ");
            } else {
                printf("\n%*s", init_off, "");
            }
        }
    }

    printf("\n");
}

static void try_display_job_message(const job_event *jev) {
    if (env.subsh || !env.job_ctrl)
        return;

    print_job_event(jev, false);
}

static void reclaim_terminal(bool restore_termios) {
    if (!env.job_ctrl)
        return;

    if (xtcsetpgrp(env.tty_fd, getpgrp()) == -1)
        err_exit("tcsetpgrp");

    env.frame->fg_jid = NOFG;

    if (restore_termios) {
        LOG_INFO("Job exited abnormally. restoring termios");
        xtcsetattr(env.tty_fd, TCSANOW, &env.tio);
    }
}

static void handle_job_event(job_event *jev) {
    if (env.frame->fg_jid != jev->jid) {
        try_display_job_message(jev);
        input_on_new_line();
    } else if (jev->type == JEXITED) {
        reclaim_terminal(jev->signaled);

        if (jev->signaled)
            try_display_job_message(jev);
    } else if (jev->type == JSTOPPED) {
        jc_job *job = job_lookup(jev->jid);
        if (!job) {
            fatal("bad jctl state");
            /* Return instead of fatal? */
        }

        if (env.job_ctrl)
            xtcgetattr(env.tty_fd, &job->tio);
        reclaim_terminal(true);
        try_display_job_message(jev);
    }
}

static void flush_wait_events(void) {
    wait_event wev;
    while (get_wstat(&wev, -1, WOPT_JOB) != -1)
        job_update(wev);
}

static void flush_job_events(void) {
    job_event *jev;

    while ((jev = job_event_pop())) {
        if (!env.subsh)
            handle_job_event(jev);

        job_event_free(jev);
    }
}

static bool andor_should_run(ps_andor *andor, int status) {
    if (andor->op == PS_AND_IF && status != EXIT_SUCCESS)
        return false;

    if (andor->op == PS_OR_IF && status == EXIT_SUCCESS)
        return false;

    return true;
}

static int apply_redirs(da_ex_redir *redirs, bool main_shell) {
    for (size_t i = 0; i < redirs->size; ++i) {
        ex_redir *redir = &redirs->data[i];

        if (main_shell && redir->io_num > 2)
            continue;

        if (main_shell && env.frame->saved_fds[redir->io_num] == -1)
            env.frame->saved_fds[redir->io_num] = fd_dup(redir->io_num, true);

        if (redir->fd_dup) {
            int io_target;

            if (get_int(redir->target, &io_target, GET_INT_NON_NEG) == -1) {
                err_msg("invalid fd duplication target: '%s'", redir->target);
                return -1;
            }

            if (dup2(io_target, redir->io_num) == -1) {
                err_msg("%m");
                return -1;
            }
        } else {
            const char *arg = redir->target;

            int oflags =
                (redir->rdr_in)  ? O_RDONLY :
                (redir->append)  ? O_WRONLY | O_CREAT | O_APPEND :
                (redir->no_clob) ? O_WRONLY | O_CREAT | O_EXCL   :
                (redir->in_out)  ? O_RDWR   | O_CREAT:
                                   O_WRONLY | O_CREAT | O_TRUNC;

            int fd = open(arg, oflags, 0600);

            if (fd == -1) {
                err_msg("redirect failed: %m");
                return -1;
            }

            fd_move(fd, redir->io_num, FD_MOVE_EXACT);
        }
    }

    return 0;
}

static sh_status run_if(ps_if *if_st) {
    for (size_t i = 0; i < if_st->parts.size; ++i) {
        ps_if_part *part = &if_st->parts.data[i];
        sh_status status = {0};

        if (part->has_cond)
            status = shell_run_ast(&part->cond);

        if (status.intr)
            return status;

        if (env.returning)
            return status;

        if (status.val == EXIT_SUCCESS)
            return shell_run_ast(&part->body);
    }

    return (sh_status){0};
}

static sh_status run_while(ps_while *while_st) {
    sh_status status = {0};

    env.loop_level += 1;

    while (true) {
        sh_status cond_status = shell_run_ast(&while_st->cond);

        if (cond_status.intr) {
            status.intr = true;
            break;
        }

        if (env.continuing) {
            env.continuing = false;
            continue;
        }

        if (env.breaking) {
            env.breaking -= 1;
            break;
        }

        if (env.returning) {
            status = cond_status;
            break;
        }

        if (cond_status.val != EXIT_SUCCESS)
            break;

        status = shell_run_ast(&while_st->body);

        if (status.intr)
            break;

        if (env.continuing) {
            env.continuing = false;
            continue;
        }

        if (env.breaking) {
            env.breaking -= 1;
            break;
        }

        if (env.returning)
            break;
    }

    env.loop_level -= 1;

    return status;
}

static sh_status run_for(ex_res *res, ps_for *for_st) {
    sh_status status = {0};

    env.loop_level += 1;

    for (size_t i = 0; i < res->vals.size; ++i) {
        char *part = res->vals.data[i];

        int rv = add_var(&env.vars, res->ind, part, false, false);
        if (rv == -1) {
            err_msg("bad index variable: %s", res->ind);
            status.val = EXIT_FAILURE;
            break;
        }

        status = shell_run_ast(&for_st->body);

        if (status.intr)
            break;

        if (env.breaking) {
            env.breaking -= 1;
            break;
        }

        if (env.continuing)
            env.continuing = false;

        if (env.returning)
            break;
    }

    env.loop_level -= 1;

    return status;
}

static sh_status run_switch(ex_res *res) {
    sh_status status = {0};

    int fnmatch_opts = 0;

#ifdef FNM_EXTMATCH
    fnmatch_opts |= FNM_EXTMATCH;
#endif

    for (size_t i = 0; i < res->cases.size; ++i) {
        ex_case *case_st = &res->cases.data[i];

        for (size_t y = 0; y < case_st->patterns.size; ++y) {
            char *pattern = case_st->patterns.data[y];

            int rv = fnmatch(pattern, res->expr, fnmatch_opts);
            if (rv != FNM_NOMATCH) {
                if (rv != 0) {
                    err_msg("fnmatch: fatal error");
                    status = STATUS_FAIL;
                } else {
                    status = shell_run_ast(case_st->body);
                }

                goto done;
            }
        }
    }

done:
    return status;
}

void set_param_list(da_charp *params) {
    for (size_t i = 0; i < params->size; ++i) {
        char *param = params->data[i];

        if (add_var(&env.vars, int_to_str(i), param, false, true) == -1)
            fatal("add_var() failed to add positional parameter");
    }

    env.cur_params = *params;
}

void unset_param_list(da_charp *params) {
    for (size_t i = 0; i < params->size; ++i) {
        char *param = params->data[i];

        if (delete_var(&env.vars, int_to_str(i), param) == -1)
            fatal("add_var() failed to add positional parameter");
    }
}

da_charp create_param_list(int argc, char **argv) {
    da_charp out = {0};

    for (int i = 0; i < argc; ++i)
        *linc_array_push(&out) = argv[i];

    return out;
}

void destroy_param_list(da_charp *params) {
    linc_array_free(params);
}

static sh_status run_func(ps_cmd *cmd, const ex_res *res, bool main_shell) {
    sh_status status = { .val = EXIT_FAILURE };
    ex_res func_res = {0};

    da_charp previous = env.cur_params;
    unset_param_list(&previous);
    da_charp current = create_param_list(res->argc, res->argv.data);
    set_param_list(&current);

    if (expand_cmd(cmd, &func_res) == -1) {
        if (func_res.interrupted) {
            status.intr = true;
            status.val = SIGINT + 128;
        }

        goto cleanup;
    }

    if (apply_redirs(&func_res.redirs, main_shell) == -1)
        goto cleanup;

    env.func_level += 1;
    status = shell_run_ast(&cmd->func.body);
    env.returning = false;
    env.func_level -= 1;

cleanup:
    expand_free(&func_res);
    unset_param_list(&env.cur_params);
    destroy_param_list(&env.cur_params);
    set_param_list(&previous);
    return status;
}

int deregister_func(char *name) {
    void *func;

    if (mp_str_lookup(&env.funcs, name, &func) == 0) {
        ast_release(((ps_cmd *)func)->ast);

        if (mp_str_delete(&env.funcs, name, false) == -1)
            return -1;
    }

    return 0;
}

int register_func(ps_cmd *cmd) {
    ASSERT(cmd && cmd->kind == PS_CMD_FUNC);

    if (mp_str_add(&env.funcs, cmd->func.name, cmd) == -1)
        return EXIT_FAILURE;

    ast_ref(cmd->ast);

    return EXIT_SUCCESS;
}

static int run_simple(ex_res *res) {
    if (res->argc == 0)
        _exit(EXIT_SUCCESS);

    sh_builtin *builtin = get_builtin(res->argv.data[0]);
    if (builtin)
        _exit(builtin->func(res->argc, res->argv.data, &env).val);

    void *func = nullptr;

    if (mp_str_lookup(&env.funcs, res->argv.data[0], &func) == 0) {
        subshell_setup(SUBSH_ASYNC);

        sh_status status = run_func(func, res, false);
        _exit(status.val);
    }

    execvp(res->argv.data[0], res->argv.data);

    if (errno == ENOENT) {
        err_msg("command not found: %s", res->argv.data[0]);
        _exit(127);
    } else {
        err_exit("execvp");
    }
}

static int run_pline(ps_pline *pline, bool bg, int jid, bool *intr) {
    int rv = -1;
    ps_cmd *cmd = &pline->cmds.data[0];
    sh_builtin *builtin = nullptr;
    void *func = nullptr;
    ex_res res = {0};
    *intr = false;

    bool expand_in_main = (
        (!bg || (env.subsh & SUBSH_ASYNC)) &&
        (pline->cmds.size == 1) &&
        (cmd->kind != PS_CMD_SUBSH)
    );

    if (expand_in_main && (cmd->kind != PS_CMD_FUNC)) {
        if (expand_cmd(cmd, &res) == -1) {
            if (res.interrupted)
                *intr = true;

            goto cleanup;
        }
    }

    bool run_in_main = (
        (expand_in_main) && (cmd->kind != PS_CMD_SIMPLE ||
        ((res.argc > 0) && ((builtin = get_builtin(res.argv.data[0])) ||
         (mp_str_lookup(&env.funcs, res.argv.data[0], &func) == 0))))
    );

    if (run_in_main) {
        sh_status status = {0};

        if (apply_redirs(&res.redirs, true) != -1) {
            if (builtin) {
                status = builtin->func(res.argc, res.argv.data, &env);
            } else if (func) {
                status = run_func(func, &res, true);
            } else {
                switch (cmd->kind) {
                case PS_CMD_IF:
                    status = run_if(&cmd->if_st);
                    break;
                case PS_CMD_WHILE:
                    status = run_while(&cmd->while_st);
                    break;
                case PS_CMD_FOR:
                    status = run_for(&res, &cmd->for_st);
                    break;
                case PS_CMD_FUNC:
                    status.val = register_func(cmd);
                    break;
                case PS_CMD_BGROUP:
                    status = shell_run_ast(&cmd->bgroup);
                    break;
                case PS_CMD_SWITCH:
                    status = run_switch(&res);
                    break;
                default:
                    fatal("unexpected command type: %d", cmd->kind);
                }
            }
        } else {
            status.val = EXIT_FAILURE;
        }

        char *cmd_str = make_cmd_str(cmd);

        if (!builtin || !STREQ("fg", builtin->name) || status.val) {
            if (status.intr) {
                job_queue_interrupt(jid, cmd_str);
            } else {
                job_queue_exit(jid, cmd_str, status.val);
            }
        }

        free(cmd_str);

        for (size_t i = 0; i < ARRLEN(env.frame->saved_fds); ++i) {
            int *fd = &env.frame->saved_fds[i];

            if (*fd != -1)
                fd_move(*fd, i, FD_MOVE_EXACT);
        }

        rv = 0;
        goto cleanup;
    }

    sh_pgrp pld = {0};
    int next_pipe[2];
    int prev_rfd;

    for (size_t i = 0; i < pline->cmds.size; ++i) {
        cmd = &pline->cmds.data[i];
        bool first = (i == 0);
        bool last = (i == pline->cmds.size - 1);

        if (!last)
            xpipe(next_pipe);

        int cpid = xfork();

        if (first)
            pld.pgid = (env.subsh & SUBSH_ASYNC) ? getpgrp() : cpid;

        if (cpid == 0) {
            if (env.job_ctrl)
                xsetpgid(0, pld.pgid);

            if (!bg && first && !env.subsh && env.job_ctrl)
                xtcsetpgrp(env.tty_fd, getpgrp());

            if (!first)
                fd_move(prev_rfd, STDIN_FILENO, FD_MOVE_EXACT);

            if (!last) {
                fd_move(next_pipe[1], STDOUT_FILENO, FD_MOVE_EXACT);
                xclose(next_pipe[0]);
            }

            subshell_setup(SUBSH_ASYNC);

            if (!first || !expand_in_main)
                if (expand_cmd(cmd, &res) == -1)
                    _exit(EXIT_FAILURE);

            if (apply_redirs(&res.redirs, false) == -1)
                _exit(EXIT_FAILURE);

            export_vars();

            if (cmd->kind == PS_CMD_SIMPLE) {
                sig_restore(&env.og_mask);
                run_simple(&res);
            }

            sh_status status;

            switch (cmd->kind) {
            case PS_CMD_IF:
                status = run_if(&cmd->if_st);
                break;
            case PS_CMD_WHILE:
                status = run_while(&cmd->while_st);
                break;
            case PS_CMD_FOR:
                status = run_for(&res, &cmd->for_st);
                break;
            case PS_CMD_SUBSH:
                status = shell_run_ast(&cmd->subsh);
                break;
            case PS_CMD_BGROUP:
                status = shell_run_ast(&cmd->bgroup);
                break;
            case PS_CMD_SWITCH:
                status = run_switch(&res);
                break;
            default:
                fatal("unexpected command type");
            }

            _exit(status.val);
        }


        if (env.job_ctrl)
            if (setpgid(cpid, pld.pgid) == -1 && errno != EACCES)
                err_exit("setpgid");

        if (!bg && first && !env.subsh && env.job_ctrl)
            xtcsetpgrp(env.tty_fd, pld.pgid);

        if (!first)
            xclose(prev_rfd);

        if (!last) {
            prev_rfd = next_pipe[0];
            xclose(next_pipe[1]);
        }

        if (first)
            expand_free(&res);

        sh_proc *proc = linc_array_push(&pld.procs);
        proc->pid = cpid;
        proc->cmd = make_cmd_str(cmd);
    }

    job_add(jid, &pld);

    char *pline_str = make_pline_str(pline);
    LOG_INFO("started '%s' %d", pline_str, pld.pgid);
    free(pline_str);

    rv = 0;

cleanup:
    expand_free(&res);
    return rv;
}

sh_status shell_wait_pline(int jid, bool return_intr) {
    job_event *jev = nullptr;
    sh_status status = {0};

    while (true) {
        sigsuspend(&env.og_mask);

        if (return_intr && sh_traps[SIGINT].caught) {
            sh_traps[SIGINT].caught = false;
            status.val = SIGINT + 128;
            status.intr = true;
            break;
        }

        process_signals();

        while ((jev = job_event_pop())) {
            if (!env.subsh)
                handle_job_event(jev);

            if (jev->jid == jid) {
                if (jev->type == JEXITED) {
                    if (jev->last->stat == PROC_EXIT) {
                        status.val = jev->last->exit_stat;
                    } else if (jev->last->stat == PROC_SIG) {
                        status.val = jev->last->term_sig + 128;
                    } else {
                        fatal("unexpected pline status");
                    }

                    if (jev->intr_sig)
                        status.intr = true;

                    goto cleanup;
                }

                if (!env.subsh && jev->type == JSTOPPED) {
                    if (jev->last->stat == PROC_STOP) {
                        status.val = jev->last->stop_sig + 128;
                    } else {
                        /* maybe this should be one of the procs stop sig */
                        status.val = WAIT_EXIT;
                    }

                    env.breaking = env.loop_level;

                    goto cleanup;
                }
            }

            job_event_free(jev);
            jev = nullptr;
        }
    }

cleanup:
    job_event_free(jev);
    flush_job_events();
    return status;
}

sh_status shell_run_chain(ps_chain *chain) {
    sh_status status = {0};
    bool caller = true;

    if (chain->bg && chain->andors.size > 1) {
        chain->bg = false;

        int subsh_pgid = xfork();

        if (env.job_ctrl)
            setpgid(subsh_pgid, subsh_pgid);

        if (subsh_pgid != 0) {
            int jid = job_new_id();
            sh_pgrp pld = { .pgid = subsh_pgid };

            char *chain_str = make_chain_str(chain);
            linc_string subsh_str = LINC_STRING_INIT;
            linc_string_appendf(&subsh_str, "(%s)", chain_str);

            *linc_array_push(&pld.procs) = (sh_proc){
                .pid = subsh_pgid,
                .cmd = subsh_str.cstr,
            };

            free(chain_str);
            job_add(jid, &pld);

            if (!env.subsh && env.job_ctrl && !env.frame->sourcing)
                printf("[%d] %d\n", jid, subsh_pgid);

            chain->bg = true;
            return status;
        } else {
            subshell_setup(SUBSH_ASYNC);
            caller = false;
        }
    }

    for (size_t i = 0; i < chain->andors.size; ++i) {
        ps_andor *andor = &chain->andors.data[i];

        if (!andor_should_run(andor, status.val))
            continue;

        if (!chain->bg && !env.subsh && env.job_ctrl)
            xtcgetattr(env.tty_fd, &env.tio);

        push_frame()->fg_jid = job_new_id();

        bool intr;
        int rv = run_pline(&andor->pline, chain->bg, env.frame->fg_jid, &intr);

        if (rv == -1) {
            if (intr) {
                status.val = SIGINT + 128;
                status.intr = true;
            } else {
                status.val = EXIT_FAILURE;
            }
        } else {
            if (chain->bg) {
                if (!env.subsh && env.job_ctrl && !env.frame->sourcing) {
                    pid_t pgrp = job_lookup_pgrp(env.frame->fg_jid);
                    printf("[%d] %d\n", env.frame->fg_jid, pgrp);
                }

                pop_frame();
                break;
            }

            status = shell_wait_pline(env.frame->fg_jid, false);
        }

        pop_frame();

        if (andor->pline.negated)
            status.val = !status.val;

        update_status_variable(status.val);
        process_signals();
        run_sig_traps();

        if (status.intr && env.job_ctrl) {
            cursor_left_anchor();
            break;
        }
    }

    if (!caller)
        _exit(status.val);

    return status;
}

void try_run_trap(int trap) {
    if (!sh_traps[trap].has_trap || !sh_traps[trap].queued || env.trapping)
        return;

    sh_traps[trap].queued = false;

    int saved_status =  get_last_status();
    env.trapping = true;

    shell_run(
        sh_traps[trap].trap.cstr,
        sh_traps[trap].trap.len,
        (ps_opts){ .print_err = true, .alias = true }
    );

    env.trapping = false;
    update_status_variable(saved_status);
}

void run_sig_traps(void) {
#define X(_name) try_run_trap(SIG##_name);
    SIG_DATA
#undef X
}

void seashell_exit(int status) {
    if (!env.exiting && sh_traps[TRAP_EXIT].has_trap) {
        env.exiting = true;

        shell_run(
            sh_traps[TRAP_EXIT].trap.cstr,
            sh_traps[TRAP_EXIT].trap.len,
            (ps_opts){ .print_err = true, .alias = true }
        );
    }

    if (env.subsh)
        _exit(status);

    if (env.job_ctrl)
        job_hangup();

    if (env.interactive && !sh_opts[OPT_CLEAN].found)
        history_save(".sea_history");

    exit(status);
}

void process_signals(void) {
    int term_sig = -1;

    if (sh_traps[SIGCHLD].caught || sig_is_pending(SIGCHLD)) {
        flush_wait_events();

        if (env.frame->fg_jid == NOFG && !env.subsh)
            flush_job_events();
    }

    if (sh_traps[SIGINT].caught) {
        if (env.input) {
            printf("^C\n");
            input_reset_line_state();
        }
    }

    if (sh_traps[SIGHUP].caught)
        term_sig = SIGHUP;

    if (sh_traps[SIGXCPU].caught)
        term_sig = SIGXCPU;

#define X(_name) \
    if (sh_traps[SIG##_name].caught) { \
        sh_traps[SIG##_name].caught = false; \
        sh_traps[SIG##_name].queued = true; \
    }
    SIG_DATA
#undef X

    if (term_sig != -1) {
        try_run_trap(term_sig);
        sig_restore(&env.og_mask);
        raise(term_sig);
        seashell_exit(128 + term_sig);
    }
}

void on_input_sig(void) {
    process_signals();
    run_sig_traps();
}

sh_status shell_run_ast(const ps_ast *ast) {
    ASSERT(ast);

    sh_status status = {0};

    for (size_t i = 0; i < ast->chains.size; ++i) {
        if (env.breaking || env.continuing || env.returning)
            break;

        status = shell_run_chain(&ast->chains.data[i]);
        if (status.intr)
            break;
    }

    return status;
}

sh_status shell_run(const char *cmd, size_t n, ps_opts popts) {
    int lx_rv;
    da_tok toks;
    if ((lx_rv = lx_tokenize(cmd, n, &toks)) != LX_OK) {
        err_msg("%s", lx_errstr(lx_rv));
        return STATUS_ERROR;
    }

    if (toks.size == 0) {
        lx_free(&toks);
        return STATUS_SUCCESS;
    }

    ps_parse p = {0};
    ps_init(&p, &toks, popts);
    lx_free(&toks);

    ps_ast *ast = nullptr;
    sh_status status = STATUS_SUCCESS;
    int ps_rv;

    while ((ps_rv = ps_next(&p, &ast)) != PS_NONE) {
        if (ps_rv == PS_ERROR) {
            status = STATUS_ERROR;
            break;
        }

        status = shell_run_ast(ast);
        ast_release(ast);

        if (status.intr)
            break;
    }

    ps_free(&p);
    return status;
}

sh_status shell_run_file(const char *path, ps_opts popts, bool silent) {
    ASSERT(path);

    linc_string file_content = LINC_STRING_INIT;

    int fd = open(path, O_RDONLY);
    if (fd == -1) {
        if (!silent)
            err_msg("%m: %s", path);

        return (sh_status){ .val = EXIT_FAILURE };
    }

    read_to_eof(fd, &file_content);
    xclose(fd);

    popts.file = path;

    sh_status out = shell_run(file_content.cstr, file_content.len, popts);
    linc_string_free(&file_content);

    return out;
}

sh_status shell_run_capture(const char *src, size_t n, int *rfd, ps_opts popts) {
    int lx_rv;
    da_tok toks = {0};
    if ((lx_rv = lx_tokenize(src, n, &toks)) != LX_OK) {
        err_msg("%s", lx_errstr(lx_rv));
        return STATUS_ERROR;
    }

    ps_parse p = {0};
    ps_init(&p, &toks, popts);
    lx_free(&toks);

    ps_ast *ast = nullptr;
    int ps_rv = ps_next(&p, &ast);
    ps_free(&p);

    if (ps_rv == PS_ERROR)
        return STATUS_ERROR;

    int pipe_fd[2];
    xpipe(pipe_fd);

    if (ps_rv == PS_NONE) {
        *rfd = pipe_fd[0];
        xclose(pipe_fd[1]);
        ast_release(ast);
        return STATUS_SUCCESS;
    }

    pipe_fd[0] = fd_move(pipe_fd[0], STATE_FD_PRIVATE_BASE, 0);
    pid_t cpid = xfork();

    if (cpid == 0) {
        subshell_setup(SUBSH_ASYNC | SUBSH_CAPTURE);
        ignore_job_ctrl_signals();
        env.job_ctrl = false;

        fd_move(pipe_fd[1], STDOUT_FILENO, FD_MOVE_EXACT);
        xclose(pipe_fd[0]);

        _exit(shell_run_ast(ast).val);
    }

    *rfd = pipe_fd[0];
    xclose(pipe_fd[1]);
    ast_release(ast);

    return STATUS_SUCCESS;
}

sh_status shell_capture_internal(const char *src, size_t n, int *rfd,
        ps_opts popts) {
    char template[] = "/tmp/sea-capture-XXXXXX";

    int tempfd = mkstemp(template);
    if (tempfd == -1)
        err_exit("mkstemp");

    xunlink(template);

    int saved_tempfd = fd_dup(tempfd, true);
    int saved_out = fd_dup(STDOUT_FILENO, true);

    fd_move(tempfd, STDOUT_FILENO, FD_MOVE_EXACT);

    int job_ctrl = env.job_ctrl;
    env.job_ctrl = false;

    sig_handler *ttou = sig_set_handler(SIGTTOU, SIG_IGN);
    sig_handler *ttin = sig_set_handler(SIGTTIN, SIG_IGN);
    sig_handler *tstp = sig_set_handler(SIGTSTP, SIG_IGN);

    sh_status status = shell_run(src, n, popts);

    sig_set_handler(SIGTTOU, ttou);
    sig_set_handler(SIGTTIN, ttin);
    sig_set_handler(SIGTSTP, tstp);

    env.job_ctrl = job_ctrl;

    fd_move(saved_out, STDOUT_FILENO, FD_MOVE_EXACT);

    if (lseek(saved_tempfd, 0, SEEK_SET) == (off_t)-1)
        err_exit("lseek");

    if (status.err) {
        LOG_INFO("cmdsub parsing failed");
        xclose(saved_tempfd);
        return status;
    }

    *rfd = saved_tempfd;
    return status;
}
