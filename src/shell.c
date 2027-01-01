#include <errno.h>
#include <fnmatch.h>

#include "visitors.h"
#include "shell.h"
#include "builtins.h"
#include "expander.h"
#include "highlight.h"
#include "jobs.h"
#include "linc/xsys.h"
#include "linc/array.h"
#include "parser.h"
#include "sigs.h"
#include "utils.h"
#include "variable.h"
#include "state.h"
#include "input.h"

#define STATUS_SIG_BASE 128
#define STATUS_NO_CMD 127
#define STATUS_WAIT_EXIT 193 /* +1 highest signal exit status */

#define PFUNC "sea_prompt"
#define PFUNC_LEN (sizeof(PFUNC) - 1)

int sh_unlinked_tmp(void) {
    char template[] = "/tmp/sea-capture-XXXXXX";

    int fd = mkstemp(template);
    if (fd == -1)
        err_exit("mkstemp");

    fd = sh_fd_move(fd, STATE_FD_PRIVATE_BASE, 0);

    xunlink(template);
    return fd;
}

int sh_fd_dup(int fd, bool cloexec) {
    int type = (cloexec) ? F_DUPFD_CLOEXEC : F_DUPFD;

    int out = fcntl(fd, type, STATE_FD_PRIVATE_BASE);
    if (out == -1)
        err_exit("fcntl");

    return out;
}

int sh_fd_move(int fd1, int fd2, uint64_t flags) {
    if (fd1 == fd2) {
        int fd_flags = fcntl(fd1, F_GETFD);
        if (fd_flags == -1)
            err_exit("fcntl");

        if (flags & FD_MOVE_CLOEXEC) {
            fd_flags |= FD_CLOEXEC;
        } else {
            fd_flags &= ~FD_CLOEXEC;
        }

        if (fcntl(fd1, F_SETFD, fd_flags) == -1)
            err_exit("fcntl");

        return fd1;
    }

    int newfd;

    if (flags & FD_MOVE_EXACT) {
        int dup3_flags = (flags & FD_MOVE_CLOEXEC) ? O_CLOEXEC : 0;

        if (dup3(fd1, fd2, dup3_flags) == -1)
            err_exit("dup3");

        newfd = fd2;
    } else {
        int type = (flags & FD_MOVE_CLOEXEC) ? F_DUPFD_CLOEXEC : F_DUPFD;

        newfd = fcntl(fd1, type, fd2);
        if (newfd == -1)
            err_exit("fcntl");
    }

    xclose(fd1);
    return newfd;
}

static void output_err(const char *fmt, va_list *va, bool print_err) {
    char user_msg[BUF_SIZE] = "";
    char err_str[BUF_SIZE] = "";

    int n = vsnprintf(user_msg, BUF_SIZE, fmt, *va);
    if (n < 0)
        return;

    if (print_err) {
        strncat(err_str, strerror(errno), BUF_SIZE);
        fprintf(stderr, "sea: %s: %s\n", user_msg, err_str);
    } else {
        fprintf(stderr, "sea: %s\n", user_msg);
    }
}

void fatal_imp(const char *fmt, ...) {
    if (fmt) {
        va_list va;

        va_start(va, fmt);
        output_err(fmt, &va, false);
        va_end(va);
    }

    seashell_exit(EXIT_FAILURE);
}

void assert_bool_imp(linc_site site, ...) {
    va_list va;

    va_start(va, site);
    bool a = va_arg(va, int);
    char *ap = va_arg(va, char *);
    va_end(va);

    if (!a) {
        linc_log_write(
            env.assert_log, LINC_LOG_ERROR, site,
            "%s",
            ap
        );

        fatal_imp(nullptr);
    }
}

void err_exit_imp(const char *fmt, ...) {
    va_list va;
    va_start(va, fmt);
    output_err(fmt, &va, true);
    va_end(va);

    fatal_imp(nullptr);
}

void err_msg(const char *fmt, ...) {
    va_list va;
    va_start(va, fmt);
    output_err(fmt, &va, false);
    va_end(va);
}

char *sh_make_sea_file(const char *file) {
    linc_string config = LINC_STRING_INIT;
    char *home = getenv("HOME");

    if (home) {
        linc_string_appendf(&config, "%s/%s", home, file);
    } else {
        linc_string_appendf(&config, "./%s", file);
    }

    if (config.cap == 0)
        return xstrdup("");

    return config.cstr;
}

int sh_open_sea_file(const char *file, int flags, mode_t mode) {
    int out;

    char *sea_file = sh_make_sea_file(file);
    if ((out = open(sea_file, flags, mode)) == -1) {
        free(sea_file);
        return -1;
    }

    free(sea_file);
    return out;
}

void sh_get_prompt(linc_string *prompt) {
    linc_string_append(prompt, "> ");

    if (!mp_lookup(&env.funcs, PFUNC, PFUNC_LEN, nullptr))
        return;

    int rfd = -1;
    int saved_status =  var_status_get();
    int saved_log_fd = env.log_fd;
    env.log_fd = -1;

    ps_ast *ast = nullptr;
    ps_parse p = ps_create(PFUNC, PFUNC_LEN, (ps_opt){
        .err_cb = sh_on_parse_err
    });

    if (ps_next(&p, &ast) == PS_ERROR)
        goto cleanup;

    if (sh_capture_internal(ast, &rfd).intr)
        printf("\n");

    ast_unref(ast);
    ps_destroy(&p);

    linc_string_free(prompt);

    if (read_to_eof(rfd, prompt) == -1)
        goto cleanup;

    trim_newlines(prompt);

cleanup:
    var_status_update(saved_status);
    env.log_fd = saved_log_fd;
    if (rfd != -1)
        xclose(rfd);
}

void sh_config_init(void) {
    env.func_level += 1;
    ps_opt popts = { .err_cb = sh_on_parse_err };

    if (sh_opts[OPT_CONFIG].found) {
        sh_run_file(sh_opts[OPT_CONFIG].val_str, popts, false);
    } else {
        char *config = sh_make_sea_file(".searc");
        sh_run_file(config, popts, true);
        LOG_INFO("loaded config file: %s", config);
        free(config);
    }

    env.func_level -= 1;
}

static void subshell_setup(int type) {
    env.subsh |= type;

    job_clear();
    sig_restore(&env.og_mask);

    sig_block(SIGCHLD);
    sig_set_handler(SIGCHLD, signal_handler);

    var_add(&env.vars, "PID", nullptr, 0);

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

static void hl_print(const char *src, size_t src_n, bool err, bool mline) {
    if (env.tty_fd == NOTTY) {
        fprintf((err) ? stderr : stdout, "%.*s", (int)src_n, src);
        return;
    }

    char *s = xstrndup(src, src_n);
    input_buf ibuf = input_get_cells(s, 0);

    if (env.interactive)
        in_highlight(&ibuf, s, src_n);
    for (size_t i = 0; i < ibuf.cells.size; ++i)
        input_draw_cell(&ibuf.cells.data[i], nullptr, err, mline);

    input_free_cells(&ibuf);
    free(s);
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

        printf("%.*s", (int)strlen(pview->cmd), pview->cmd);

        if (i != jev->pviews.size - 1) {
            printf (" |");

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
    while (job_get_wstat(&wev, -1, WOPT_JOB) != -1)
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

        if (main_shell && redir->io_num >= (int)(ARRLEN(env.frame->saved_fds))) {
            err_msg("invalid main shell redirect fd number");
            return -1;
        }

        if (main_shell && env.frame->saved_fds[redir->io_num] == -1)
            env.frame->saved_fds[redir->io_num] = sh_fd_dup(redir->io_num, true);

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

            int fd;

            if (redir->is_hdoc) {
                if (!redir->hdoc_body)
                    fatal("unexpected hdoc state");
                fd = sh_unlinked_tmp();
                if (write(fd, redir->hdoc_body, strlen(redir->hdoc_body)) == -1)
                    fatal("redirect failed: %m");
                if (lseek(fd, SEEK_SET, 0) == -1)
                    fatal("redirect failed: %m");
            } else if ((fd = open(arg, oflags, 0600)) == -1) {
                err_msg("redirect failed: %m");
                return -1;
            }

            sh_fd_move(fd, redir->io_num, FD_MOVE_EXACT);
        }
    }

    return 0;
}

static sh_status run_if(ps_if_st *if_st) {
    for (size_t i = 0; i < if_st->parts.size; ++i) {
        ps_if_part *part = &if_st->parts.data[i];
        sh_status status = {0};

        if (part->has_cond)
            status = sh_run_ast(&part->cond);

        if (status.intr)
            return status;

        if (env.returning)
            return status;

        if (status.val == EXIT_SUCCESS)
            return sh_run_ast(&part->body);
    }

    return (sh_status){0};
}

static sh_status run_while(ps_while_st *while_st) {
    sh_status status = {0};

    env.loop_level += 1;

    while (true) {
        sh_status cond_status = sh_run_ast(&while_st->cond);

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

        status = sh_run_ast(&while_st->body);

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

static sh_status run_for(ex_res *res, ps_for_st *for_st) {
    sh_status status = {0};

    env.loop_level += 1;

    for (size_t i = 0; i < res->vals.size; ++i) {
        char *part = res->vals.data[i];

        int rv = var_add(&env.vars, res->ind, part, 0);
        if (rv == -1) {
            err_msg("bad index variable: %s", res->ind);
            status.val = EXIT_FAILURE;
            break;
        }

        status = sh_run_ast(&for_st->body);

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
                    status = sh_run_ast(case_st->body);
                }

                goto done;
            }
        }
    }

done:
    return status;
}

void set_param_list(da_charp *params) {
    linc_string args_param = LINC_STRING_INIT;

    for (size_t i = 0; i < params->size; ++i) {
        char *param = params->data[i];

        if (var_add(&env.vars, int_to_str(i), param, VAR_PARAM) == -1)
            fatal("add_var() failed to add positional parameter");

        if (i == 0)
            continue;

        linc_string_appendf(&args_param, "%s", param);
        if (i != params->size - 1)
            linc_string_append(&args_param, " ");

    }

    if (var_add(&env.vars, "args", args_param.cstr, 0) == -1)
        fatal("add_var() failed to add positional parameter");

    linc_string_free(&args_param);
    env.cur_params = *params;
}

void unset_param_list(da_charp *params) {
    for (size_t i = 0; i < params->size; ++i)
        if (var_delete(&env.vars, int_to_str(i), true) == -1)
            fatal("add_var() failed to add positional parameter");

    if (var_delete(&env.vars, "args", false) == -1)
        fatal("add_var() failed to add positional parameter");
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

    /* If we have a nested declaration of ourself, make sure not to
     * remove the ast when it exits. Note, expand_cmd() can run asts
     * in command or process substitutions so we need to reference
     * before that. */
    ast_ref(cmd->ast);

    if (expand_cmd(cmd, &func_res) == -1) {
        if (func_res.interrupted) {
            status.intr = true;
            status.val = SIGINT + STATUS_SIG_BASE;
        }

        goto cleanup;
    }

    if (apply_redirs(&func_res.redirs, main_shell) == -1)
        goto cleanup;

    env.func_level += 1;
    status = sh_run_ast(&cmd->func.body);
    env.returning = false;
    env.func_level -= 1;

cleanup:
    ast_unref(cmd->ast);
    expand_free(&func_res);
    unset_param_list(&env.cur_params);
    destroy_param_list(&env.cur_params);
    set_param_list(&previous);
    return status;
}

int deregister_func(const char *name, size_t n) {
    void *func;

    if (mp_lookup(&env.funcs, name, n, &func)) {
        ast_unref(((ps_cmd *)func)->ast);
        mp_delete(&env.funcs, name, n, false);
    }

    return 0;
}

int register_func(ps_cmd *cmd) {
    ASSERT(cmd && cmd->kind == PS_CMD_FUNC);

    ast_span func = cmd->func.name.span;

    ast_ref(cmd->ast);
    deregister_func(func.start, func.n);
    mp_add(&env.funcs, func.start, func.n, cmd, false);

    return EXIT_SUCCESS;
}

static int run_simple(ex_res *res) {
    if (res->argc == 0)
        _exit(EXIT_SUCCESS);

    sh_builtin *builtin = get_builtin(res->argv.data[0]);
    if (builtin)
        _exit(builtin->func(res->argc, res->argv.data, &env).val);

    void *func = nullptr;

    if (mp_lookup(&env.funcs, res->argv.data[0], strlen(res->argv.data[0]),
                &func)) {
        subshell_setup(SUBSH_ASYNC);

        sh_status status = run_func(func, res, false);
        _exit(status.val);
    }

    execvp(res->argv.data[0], res->argv.data);

    if (errno == ENOENT) {
        err_msg("command not found: %s", res->argv.data[0]);
        _exit(STATUS_NO_CMD);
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
         (mp_lookup(&env.funcs, res.argv.data[0], strlen(res.argv.data[0]),
                    &func)))))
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
                    status = sh_run_ast(&cmd->bgroup.body);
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

        vs_str_span cmd_span = vs_str_builder(AST_NODE_CMD, cmd);

        if (!builtin || !STREQ("fg", builtin->name) || status.val) {
            if (status.intr) {
                job_queue_interrupt(jid, cmd_span.start, cmd_span.n);
            } else {
                job_queue_exit(jid, cmd_span.start, cmd_span.n, status.val);
            }
        }

        for (size_t i = 0; i < ARRLEN(env.frame->saved_fds); ++i) {
            int *fd = &env.frame->saved_fds[i];

            if (*fd != -1)
                sh_fd_move(*fd, i, FD_MOVE_EXACT);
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
                sh_fd_move(prev_rfd, STDIN_FILENO, FD_MOVE_EXACT);

            if (!last) {
                sh_fd_move(next_pipe[1], STDOUT_FILENO, FD_MOVE_EXACT);
                xclose(next_pipe[0]);
            }

            subshell_setup(SUBSH_ASYNC);

            if (!first || !expand_in_main)
                if (expand_cmd(cmd, &res) == -1)
                    _exit(EXIT_FAILURE);

            if (apply_redirs(&res.redirs, false) == -1)
                _exit(EXIT_FAILURE);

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
                status = sh_run_ast(&cmd->subsh.body);
                break;
            case PS_CMD_BGROUP:
                status = sh_run_ast(&cmd->bgroup.body);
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

        vs_str_span cmd_span = vs_str_builder(AST_NODE_CMD, cmd);
        proc->cmd = xstrndup(cmd_span.start, cmd_span.n);
    }

    job_add(jid, &pld);

    vs_str_span pline_span = vs_str_builder(AST_NODE_PLINE, cmd);
    char *pline_str = xstrndup(pline_span.start, pline_span.n);
    LOG_INFO("started [ %s ] %d", pline_str, pld.pgid);
    free(pline_str);

    rv = 0;

cleanup:
    expand_free(&res);
    return rv;
}

sh_status sh_wait_pline(int jid, bool return_intr) {
    job_event *jev = nullptr;
    sh_status status = {0};

    while (true) {
        sigsuspend(&env.og_mask);

        if (return_intr && sh_traps[SIGINT].caught) {
            sh_traps[SIGINT].caught = false;
            status.val = SIGINT + STATUS_SIG_BASE;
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
                        status.val = jev->last->term_sig + STATUS_SIG_BASE;
                    } else {
                        fatal("unexpected pline status");
                    }

                    if (jev->intr_sig)
                        status.intr = true;

                    goto cleanup;
                }

                if (!env.subsh && jev->type == JSTOPPED) {
                    if (jev->last->stat == PROC_STOP) {
                        status.val = jev->last->stop_sig + STATUS_SIG_BASE;
                    } else {
                        /* maybe this should be one of the procs stop sig */
                        status.val = STATUS_WAIT_EXIT;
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

sh_status sh_run_chain(ps_chain *chain) {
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

            vs_str_span chain_span = vs_str_builder(AST_NODE_CHAIN, chain);
            linc_string subsh_str = LINC_STRING_INIT;
            linc_string_appendf(&subsh_str, "(%.*s)", (int)chain_span.n,
                    chain_span.start);

            *linc_array_push(&pld.procs) = (sh_proc){
                .pid = subsh_pgid,
                .cmd = subsh_str.cstr,
            };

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
                status.val = SIGINT + STATUS_SIG_BASE;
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

            status = sh_wait_pline(env.frame->fg_jid, false);
        }

        pop_frame();

        if (andor->pline.negated)
            status.val = !status.val;

        var_status_update(status.val);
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

    int saved_status =  var_status_get();
    env.trapping = true;

    char *trap_str = xstrdup(sh_traps[trap].trap.cstr);
    size_t trap_len = sh_traps[trap].trap.len;

    sh_run( trap_str, trap_len, (ps_opt){ .err_cb = sh_on_parse_err });
    free(trap_str);

    env.trapping = false;
    var_status_update(saved_status);
}

void run_sig_traps(void) {
#define X(_name) try_run_trap(SIG##_name);
    SIG_DATA
#undef X
}

void seashell_exit(int status) {
    if (!env.exiting && sh_traps[TRAP_EXIT].has_trap) {
        env.exiting = true;

        sh_run(
            sh_traps[TRAP_EXIT].trap.cstr,
            sh_traps[TRAP_EXIT].trap.len,
            (ps_opt){ .err_cb = sh_on_parse_err }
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
        seashell_exit(term_sig + STATUS_SIG_BASE);
    }
}

void on_input_sig(void) {
    process_signals();
    run_sig_traps();
}

sh_status sh_run_ast(const ps_ast *ast) {
    ASSERT(ast);

    sh_status status = {0};

    for (size_t i = 0; i < ast->chains.size; ++i) {
        if (env.breaking || env.continuing || env.returning)
            break;

        status = sh_run_chain(&ast->chains.data[i]);
        if (status.intr)
            break;
    }

    return status;
}

void sh_on_parse_err(ps_err_ctx *ctx, const void *user) {
    const char *file = user;

    if (file) {
        fprintf(stderr, "%s:%d:%d: ",
            file,
            ctx->line_n,
            ctx->col_start + 1
        );
    } else {
        fprintf(stderr, "sea: ");
    }

    if (ctx->result->exp) {
        fprintf(stderr, "expected a %s, but found ", ctx->result->exp);
    } else {
        fprintf(stderr, "parse error near ");
    }

    switch (ctx->err_tok.kind) {
    case LX_TOK_EOF:
        fprintf(stderr, "'eof'");
        break;
    case LX_TOK_NL:
        fprintf(stderr, "'\\n'");
        break;
    default:
        fprintf(stderr, "'%.*s'", (int)ctx->err_tok.n,
                ctx->err_tok.start);
        break;
    }

    fprintf(stderr, "\n");
    hl_print(ctx->line_tok.start, ctx->line_tok.n, true, false);
    fprintf(stderr, "\n%*s", ctx->col_start, "");

    /* EOF is a zero length span */
    int end = (ctx->col_end > ctx->col_start)
        ? ctx->col_end
        : ctx->col_end + 1;

    fprintf(stderr, (env.tty_fd == NOTTY) ? "" : "\x1b[1;31m");

    for (int i = ctx->col_start; i < end; ++i) {
        fprintf(stderr,
            (i == ctx->col_start || i == ctx->col_end - 1)
            ? "^" : "~"
        );
    }

    fprintf(stderr, (env.tty_fd == NOTTY) ? "\n" : "\x1b[m\n");
}

sh_status sh_run(const char *src, size_t n, ps_opt popts) {
    sh_status status = STATUS_SUCCESS;
    int ps_rv;
    ps_ast *ast = nullptr;
    ps_parse p = ps_create(src, n, popts);

    while ((ps_rv = ps_next(&p, &ast)) != PS_NONE) {
        if (ps_rv == PS_ERROR) {
            status = STATUS_FAIL;
            break;
        }

        status = sh_run_ast(ast);
        ast_unref(ast);

        if (status.intr)
            break;
    }

    ps_destroy(&p);
    return status;
}

sh_status sh_run_file(const char *path, ps_opt popts, bool silent) {
    ASSERT(path);

    linc_string file_content = LINC_STRING_INIT;

    int fd = open(path, O_RDONLY);
    if (fd == -1) {
        if (!silent)
            err_msg("%m: %s", path);

        return STATUS_FAIL;
    }

    if (read_to_eof(fd, &file_content) == -1) {
        xclose(fd);
        return STATUS_FAIL;
    }

    xclose(fd);

    popts.err_user = path;

    sh_status out = sh_run(file_content.cstr, file_content.len, popts);
    linc_string_free(&file_content);

    return out;
}

sh_status sh_run_capture(ps_ast *ast, int *rfd) {
    int pipe_fd[2];
    xpipe(pipe_fd);

    pipe_fd[0] = sh_fd_move(pipe_fd[0], STATE_FD_PRIVATE_BASE, 0);
    pid_t cpid = xfork();

    if (cpid == 0) {
        subshell_setup(SUBSH_ASYNC | SUBSH_CAPTURE);
        ignore_job_ctrl_signals();
        env.job_ctrl = false;

        sh_fd_move(pipe_fd[1], STDOUT_FILENO, FD_MOVE_EXACT);
        xclose(pipe_fd[0]);

        _exit(sh_run_ast(ast).val);
    }

    *rfd = pipe_fd[0];
    xclose(pipe_fd[1]);

    return STATUS_SUCCESS;
}

sh_status sh_capture_internal(ps_ast *ast, int *rfd) {
    int tempfd = sh_unlinked_tmp();

    int saved_tempfd = sh_fd_dup(tempfd, true);
    int saved_out = sh_fd_dup(STDOUT_FILENO, true);

    sh_fd_move(tempfd, STDOUT_FILENO, FD_MOVE_EXACT);

    int job_ctrl = env.job_ctrl;
    env.job_ctrl = false;

    sig_handler *ttou = sig_set_handler(SIGTTOU, SIG_IGN);
    sig_handler *ttin = sig_set_handler(SIGTTIN, SIG_IGN);
    sig_handler *tstp = sig_set_handler(SIGTSTP, SIG_IGN);

    sh_status status = sh_run_ast(ast);

    sig_set_handler(SIGTTOU, ttou);
    sig_set_handler(SIGTTIN, ttin);
    sig_set_handler(SIGTSTP, tstp);

    env.job_ctrl = job_ctrl;

    sh_fd_move(saved_out, STDOUT_FILENO, FD_MOVE_EXACT);

    if (lseek(saved_tempfd, 0, SEEK_SET) == (off_t)-1)
        err_exit("lseek");

    *rfd = saved_tempfd;
    return status;
}
