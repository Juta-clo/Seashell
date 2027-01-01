#include <linux/limits.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <assert.h>
#include <sys/resource.h>
#include <sys/stat.h>

#include "linc/args.h"
#include "linc/hda.h"

#include "parser.h"
#include "input.h"
#include "shell.h"
#include "sigs.h"
#include "variable.h"
#include "state.h"
#include "jobs.h"
#include "builtins.h"
#include "utils.h"
#include "highlight.h"

#define use_err(...) \
    do { \
        use_err_imp(argv[0], __VA_ARGS__); \
        return (sh_status){ .val = EXIT_FAILURE }; \
    } while (false)

__attribute__ ((__format__(printf, 2, 3)))
static void use_err_imp(const char *name, const char *fmt, ...) {
    va_list va;

    fprintf(stderr, "%s: ", name);

    va_start(va, fmt);
    vfprintf(stderr, fmt, va);
    va_end(va);

    fprintf(stderr, "\n");
}

static int arg_to_sig(char *sig_arg) {
#define X(_name) if (STREQ(#_name, sig_arg)) return SIG##_name;
    SIG_DATA
#undef X

    return -1;
}

static int validate_argc(char *name, int argc, int min, int max) {
    int arg_n = argc - 1;

    if (arg_n < min) {
        use_err_imp(name, "not enough arguments");
        return -1;
    }

    if (max != -1 && arg_n > max) {
        use_err_imp(name, "too many arguments");
        return -1;
    }

    return arg_n;
}

static sh_status run_fg_builtin(int argc, char **argv, shell_env *env) {
    if (env->subsh || !env->job_ctrl)
        use_err("no job control in this shell");

    if (validate_argc(argv[0], argc, 1, 1) == -1)
        return STATUS_FAIL;

    if (argv[1][0] != '%')
        use_err("invalid argument: %s", argv[1]);

    int jid;

    if (get_int(&argv[1][1], &jid, GET_INT_NON_NEG) == -1)
        use_err("job not found: %s", argv[1]);

    jc_job *job = job_lookup(jid);
    if (!job)
        use_err("no such job: %s", argv[1]);

    if (tcgetattr(env->tty_fd, &env->tio) == -1)
        use_err("tcgetattr: %m");

    if (tcsetattr(env->tty_fd, TCSANOW, &job->tio) == -1)
        use_err("tcsetattr: %m");

    if (tcsetpgrp(env->tty_fd, job->pgrp.pgid) == -1)
        use_err("tcsetpgrp: %m");

    job_event jev;
    if (job_set_running(jid, &jev)) {
        print_job_event(&jev, false);
        job_event_free(&jev);
    }

    if (killpg(job->pgrp.pgid, SIGCONT) == -1 && errno != ESRCH) {
        tcsetpgrp(env->tty_fd, getpgid(0));
        return STATUS_FAIL;
    }

    env->frame->fg_jid = jid;

    return STATUS_SUCCESS;
}

static sh_status run_bg_builtin(int argc, char **argv, shell_env *env) {
    if (env->subsh || !env->job_ctrl)
        use_err("no job control in this shell");

    if (validate_argc(argv[0], argc, 1, 1) == -1)
        return STATUS_FAIL;

    if (argv[1][0] != '%')
        use_err("invalid argument: %s", argv[1]);

    int jid;

    if (get_int(&argv[1][1], &jid, GET_INT_NON_NEG) == -1)
        use_err("job not found: %s", argv[1]);

    pid_t pgid = job_lookup_pgrp(jid);
    if (pgid == -1)
        use_err("no such job");

    if (killpg(pgid, SIGCONT) == -1 && errno != ESRCH)
        use_err("killpg: %m");

    job_event jev;
    if (job_set_running(jid, &jev)) {
        print_job_event(&jev, false);
        job_event_free(&jev);
    }

    return STATUS_SUCCESS;
}

static sh_status run_kill_builtin(int argc, char **argv, shell_env *env) {
    if (env->subsh || !env->job_ctrl)
        use_err("no job control in this shell");

    if (validate_argc(argv[0], argc, 1, 2) == -1)
        return STATUS_FAIL;

    int jid;
    pid_t pid;

    char *signal_arg;
    char *target_arg;

    if (!argv[2]) {
        signal_arg = nullptr;
        target_arg = argv[1];
    } else {
        signal_arg = argv[1];
        target_arg = argv[2];
    }

    int sig = SIGTERM;

    if (signal_arg) {
        if (signal_arg[0] == '\0')
            use_err("bad signal argument");

        sig = arg_to_sig(&signal_arg[1]);
        if (sig == -1)
            use_err("unknown signal: %s", signal_arg);
    }

    if (target_arg[0] == '%') {
        if (get_int(&target_arg[1], &jid, GET_INT_NON_NEG) == -1)
            use_err("invalid job: %s", target_arg);

        pid_t pgid = job_lookup_pgrp(jid);
        if (pgid == -1)
            use_err("no such job");

        if (killpg(pgid, sig) == -1 && errno != ESRCH)
            use_err("killpg: %m");
    } else {
        if (get_int(target_arg, &pid, GET_INT_NON_NEG) == -1)
            use_err("illegal pid: %s", target_arg);

        if (kill(pid, sig) == -1 && errno != ESRCH)
            use_err("kill: %m");
    }

    /* Report termination/stop messages before the next prompt */
    nanosleep(&(struct timespec){0, 5000000}, nullptr);
    return STATUS_SUCCESS;
}

static sh_status run_jobs_builtin(int argc, char **argv, shell_env *_) {
    int arg_n = validate_argc(argv[0], argc, 0, 1);
    if (arg_n == -1)
        return STATUS_FAIL;

    enum { SHOW_PIDS, OPT_MAX };

    linc_args opts[] = {
        [SHOW_PIDS] = OPTION(long, 'l', ARG_NONE),
        [OPT_MAX]   = {0}
    };

    if (linc_args_parse(arg_n + 1, argv, opts, LINC_ARGS_NO_NON_OPTS) == -1)
        return STATUS_FAIL;

    da_jevent jevs = job_get_snapshot();
    for (size_t i = 0; i < jevs.size; ++i) {
        print_job_event(&jevs.data[i], opts[SHOW_PIDS].found);
        job_event_free(&jevs.data[i]);
    }

    linc_array_free(&jevs);
    return STATUS_SUCCESS;
}

static sh_status run_exit_builtin(int argc, char **argv, shell_env *_) {
    int arg_n = validate_argc(argv[0], argc, 0, 1);
    if (arg_n == -1)
        return STATUS_FAIL;

    int status = EXIT_SUCCESS;

    if (arg_n == 1) {
        if (get_int(argv[1], &status, GET_INT_NON_NEG) == -1)
            use_err("expected exit status, found '%s'", argv[1]);
    }

    if (!env.subsh)
        printf("exit\n");

    seashell_exit(status);

    ASSERT(false && "unexpected control flow");
    return STATUS_FAIL;
}

static sh_status run_cd_builtin(int argc, char **argv, shell_env *env) {
    if (validate_argc(argv[0], argc, 0, 1) == -1)
        return STATUS_FAIL;

    char *path;

    if (!argv[1]) {
        sh_var *var = var_lookup(&env->vars, "HOME");
        path = (var) ? var->value : ".";
    } else {
        path = argv[1];
    }

    if (chdir(path) == -1)
        use_err("%m");

    char cwd_buf[PATH_MAX];

    if (getcwd(cwd_buf, PATH_MAX))
        var_add(&env->vars, "PWD", cwd_buf, 0);

    return STATUS_SUCCESS;
}

static sh_status run_export_builtin(int argc, char **argv, shell_env *env) {
    if (validate_argc(argv[0], argc, 2, 2) == -1)
        return STATUS_FAIL;

    if (var_add(&env->vars, argv[1], argv[2], VAR_EXPORT) == -1)
        use_err("failed to add variable");

    return STATUS_SUCCESS;
}

static sh_status run_set_builtin(int argc, char **argv, shell_env *env) {
    if (validate_argc(argv[0], argc, 2, 2) == -1)
        return STATUS_FAIL;

    if (var_add(&env->vars, argv[1], argv[2], 0) == -1)
        use_err("failed to add variable");

    return STATUS_SUCCESS;
}

static sh_status run_unset_builtin(int argc, char **argv, shell_env *env) {
    int arg_n = validate_argc(argv[0], argc, 1, 2);
    if (arg_n == -1)
        return STATUS_FAIL;

    enum { FUNC, OPT_MAX };

    linc_args opts[] = {
        [FUNC]    = OPTION(function, 'f', ARG_NONE),
        [OPT_MAX] = {0}
    };

    if (linc_args_parse(arg_n + 1, argv, opts, 0) == -1)
        return STATUS_FAIL;

    if (!argv[optind])
        use_err("missing target");

    if (opts[FUNC].found) {
        if (deregister_func(argv[optind], strlen(argv[optind])) == -1)
            return STATUS_FAIL;
    } else {
        if (var_delete(&env->vars, argv[optind], false) == -1)
            use_err("failed to delete variable");
    }

    return STATUS_SUCCESS;
}

static sh_status run_alias_builtin(int argc, char **argv, shell_env *env) {
    if (validate_argc(argv[0], argc, 2, 2) == -1)
        return STATUS_FAIL;

    linc_string s = LINC_STRING_INIT;
    linc_string_appendf(&s, "%s() { %s }", argv[1], argv[2]);

    sh_status status = sh_run(s.cstr, s.len, (ps_opt){
        .parse_all = true, .err_cb = env->on_ps_err
    });

    linc_string_free(&s);
    return status;
}

static sh_status run_unalias_builtin(int argc, char **argv, shell_env *_) {
    if (validate_argc(argv[0], argc, 1, 1) == -1)
        return STATUS_FAIL;

    if (deregister_func(argv[1], strlen(argv[1])) == -1)
        return STATUS_FAIL;

    return STATUS_SUCCESS;
}

static sh_status run_source_builtin(int argc, char **argv, shell_env *env) {
    int arg_n = validate_argc(argv[0], argc, 1, -1);
    if (arg_n == -1)
        return STATUS_FAIL;

    da_charp previous = env->cur_params;

    unset_param_list(&previous);
    da_charp current = create_param_list(arg_n, &argv[1]);
    set_param_list(&current);

    env->frame->sourcing = true;

    sh_status status = sh_run_file(argv[1], (ps_opt){
        .err_user = argv[1], .err_cb = env->on_ps_err
    }, false);

    unset_param_list(&env->cur_params);
    destroy_param_list(&env->cur_params);
    set_param_list(&previous);
    return status;
}

static sh_status run_break_builtin(int argc, char **argv, shell_env *env) {
    if (validate_argc(argv[0], argc, 0, 1) == -1)
        return STATUS_FAIL;

    if (env->loop_level == 0)
        use_err("can only break from inside a loop");

    int n = 1;

    if (argc == 2) {
        if (get_int(argv[1], &n, GET_INT_NON_NEG) == -1)
            use_err("invalid argument: %s", argv[1]);

        n = (env->loop_level < n) ? env->loop_level : n;
    }

    env->breaking += n;

    return STATUS_SUCCESS;
}

static sh_status run_continue_builtin(int argc, char **argv, shell_env *env) {
    if (validate_argc(argv[0], argc, 0, 0) == -1)
        return STATUS_FAIL;

    if (env->loop_level == 0)
        use_err("can only continue from inside a loop");

    env->continuing = true;

    return STATUS_SUCCESS;
}

static sh_status run_return_builtin(int argc, char **argv, shell_env *env) {
    int arg_n = validate_argc(argv[0], argc, 0, 1);
    if (arg_n == -1)
        return STATUS_FAIL;

    if (env->func_level == 0 && !env->frame->sourcing)
        use_err("can only return from a function or script");

    env->returning = true;

    sh_status status = {0};

    if (arg_n == 1) {
        if (get_int(argv[1], &status.val, GET_INT_NON_NEG) == -1)
            use_err("expected exit status, found '%s'", argv[1]);

        status.val %= 256;
    }

    return status;
}

static sh_status run_wait_builtin(int argc, char **argv, shell_env *_) {
    if (validate_argc(argv[0], argc, 1, 1) == -1)
        return STATUS_FAIL;

    if (argv[1][0] != '%')
        use_err("invalid argument: %s", argv[1]);

    int jid;

    if (get_int(&argv[1][1], &jid, GET_INT_NON_NEG) == -1)
        use_err("job not found: %s", argv[1]);

    jc_job *job = job_lookup(jid);
    if (!job)
        use_err("no such job: %s", argv[1]);

    if (job->stat == JOB_STOP)
        use_err("Job is stopped.");

    sh_status status = sh_wait_pline(job->jid, true);
    if (status.intr)
        printf("\n");

    return status;
}

static sh_status run_true_builtin(int argc, char **argv, shell_env *_) {
    (void)argc,(void)argv;
    return STATUS_SUCCESS;
}

static sh_status run_false_builtin(int argc, char **argv, shell_env *_) {
    (void)argc,(void)argv;
    return STATUS_FAIL;
}

static void print_rlimit(struct rlimit *rlim, bool soft) {
    rlim_t display = (soft)
        ? rlim->rlim_cur
        : rlim->rlim_max;

    if (display == RLIM_INFINITY) {
        printf("unlimited\n");
#ifdef RLIM_SAVED_CUR
    } else if (display == RLIM_SAVED_CUR) {
        puts("unrepresentable");
#endif
#ifdef RLIM_SAVED_MAX
    } else if (display == RLIM_SAVED_MAX) {
        puts("unrepresentable");
#endif
    } else {
        printf("%lld\n", (long long) display);
    }
}

static sh_status run_ulimit_builtin(int argc, char **argv, shell_env *_) {
    if (validate_argc(argv[0], argc, 0, 3) == -1)
        return STATUS_FAIL;

    const char *synop = "ulimit [-SH] [-a | resource_option] [limit]";

    enum {
        /* POSIX portable */
        RES_AS,
        RES_CORE,
        RES_CPU,
        RES_DATA,
        RES_FSIZE,
        RES_NOFILE,
        RES_STACK,
        /* Implenetation dependent */
#ifdef RLIMIT_MEMLOCK
        RES_MEMLOCK,
#endif
#ifdef RLIMIT_MSGQUEUE
        RES_MSGQUEUE,
#endif
#ifdef RLIMIT_NICE
        RES_NICE,
#endif
#ifdef RLIMIT_NPROC
        RES_NPROC,
#endif
#ifdef RLIMIT_RSS
        RES_RSS,
#endif
#ifdef RLIMIT_RTPRIO
        RES_RTPRIO,
#endif
#ifdef RLIMIT_RTTIME
        RES_RTTIME,
#endif
#ifdef RLIMIT_SIGPENDING
        RES_SIGPENDING,
#endif
        LIMIT_SOFT,
        LIMIT_HARD,
        HELP,
        LIST_ALL,
        OPT_MAX,
    };

    linc_args opts[] = {
        [RES_AS]     = OPTION(as,     'v', ARG_NONE),
        [RES_CORE]   = OPTION(core,   'c', ARG_NONE),
        [RES_CPU]    = OPTION(cpu,    't', ARG_NONE),
        [RES_DATA]   = OPTION(data,   'd', ARG_NONE),
        [RES_FSIZE]  = OPTION(fsize,  'f', ARG_NONE),
        [RES_NOFILE] = OPTION(nofile, 'n', ARG_NONE),
        [RES_STACK]  = OPTION(stack,  's', ARG_NONE),
#ifdef RLIMIT_MEMLOCK
        [RES_MEMLOCK]    = OPTION(memlock,    'l', ARG_NONE),
#endif
#ifdef RLIMIT_MSGQUEUE
        [RES_MSGQUEUE]   = OPTION(msgqueue,   'q', ARG_NONE),
#endif
#ifdef RLIMIT_NICE
        [RES_NICE]       = OPTION(nice,       'e', ARG_NONE),
#endif
#ifdef RLIMIT_NPROC
        [RES_NPROC]      = OPTION(nproc,      'u', ARG_NONE),
#endif
#ifdef RLIMIT_RSS
        [RES_RSS]        = OPTION(rss,        'm', ARG_NONE),
#endif
#ifdef RLIMIT_RTPRIO
        [RES_RTPRIO]     = OPTION(rtprio,     'r', ARG_NONE),
#endif
#ifdef RLIMIT_RTTIME
        [RES_RTTIME]     = OPTION(rttime,     'R', ARG_NONE),
#endif
#ifdef RLIMIT_SIGPENDING
        [RES_SIGPENDING] = OPTION(sigpending, 'i', ARG_NONE),
#endif
        [LIMIT_SOFT] = OPTION(soft-limit, 'S', ARG_NONE),
        [LIMIT_HARD] = OPTION(hard-limit, 'H', ARG_NONE),
        [LIST_ALL]   = OPTION(all,        'a', ARG_NONE),
        [HELP]       = OPTION(help,       'h', ARG_NONE),
        [OPT_MAX]    = {0}
    };

    if (linc_args_parse(argc, argv, opts, 0) == -1)
        return STATUS_FAIL;

    if (opts[HELP].found) {
        puts(synop);
        return STATUS_SUCCESS;
    }

    static const struct {
        int val;
        const char *desc;
    } resources[] = {
        { .val = RLIMIT_AS,         .desc = "max virtual memory" },
        { .val = RLIMIT_CORE,       .desc = "max core dump file size" },
        { .val = RLIMIT_CPU,        .desc = "max cpu time in seconds" },
        { .val = RLIMIT_DATA,       .desc = "max data segment size" },
        { .val = RLIMIT_FSIZE,      .desc = "max file size" },
        { .val = RLIMIT_NOFILE,     .desc = "exclusive fd limit" },
        { .val = RLIMIT_STACK,      .desc = "max stack size" },
#ifdef RLIMIT_MEMLOCK
        { .val = RLIMIT_MEMLOCK,    .desc = "max locked memory size" },
#endif
#ifdef RLIMIT_MSGQUEUE
        { .val = RLIMIT_MSGQUEUE,   .desc = "max message queue memory" },
#endif
#ifdef RLIMIT_NICE
        { .val = RLIMIT_NICE,       .desc = "nice priority ceiling" },
#endif
#ifdef RLIMIT_NPROC
        { .val = RLIMIT_NPROC,      .desc = "max processes and threads" },
#endif
#ifdef RLIMIT_RSS
        { .val = RLIMIT_RSS,        .desc = "max bytes in physical memory" },
#endif
#ifdef RLIMIT_RTPRIO
        { .val = RLIMIT_RTPRIO,     .desc = "max realtime priority" },
#endif
#ifdef RLIMIT_RTTIME
        { .val = RLIMIT_RTTIME,     .desc = "realtime non-blocking time" },
#endif
#ifdef RLIMIT_SIGPENDING
        { .val = RLIMIT_SIGPENDING, .desc = "Max queued signals" },
#endif
    };

    struct rlimit rlim;
    int res_ind = -1;

    if (opts[LIMIT_SOFT].found && opts[LIMIT_HARD].found)
        use_err("conflicting options: -H and -S");

    for (size_t i = RES_AS; i < ARRLEN(resources); ++i) {
        if (opts[i].found) {
            if (opts[LIST_ALL].found)
                use_err("conflicting options: -a and -%c",
                        opts[i].short_name);

            if (res_ind != -1)
                use_err("conflicting options: -%c and -%c",
                        opts[res_ind].short_name, opts[i].short_name);

            res_ind = i;
        }
    }

    bool soft = opts[LIMIT_SOFT].found || !opts[LIMIT_HARD].found;

    if (opts[LIST_ALL].found) {
        if (optind != argc)
            use_err("unexpected arguments found");

        for (size_t i = RES_AS; i < ARRLEN(resources); ++i) {
            if (getrlimit(resources[i].val, &rlim) == -1)
                use_err("getting limit: %s: %m", resources[i].desc);

            printf("-%c: %-30s ", opts[i].short_name, resources[i].desc);
            print_rlimit(&rlim, soft);
        }
    } else {
        int res_val = (res_ind == -1)
            ? RLIMIT_FSIZE
            : resources[res_ind].val;

        const char *res_desc = (res_ind == -1)
            ? resources[RES_FSIZE].desc
            : resources[res_ind].desc;

        if (getrlimit(res_val, &rlim) == -1)
            use_err("getting limit: %s: %m", res_desc);

        if (optind == argc) {
            print_rlimit(&rlim, soft);
        } else if (optind < argc - 1) {
            use_err("unexpected arguments found");
        } else {
            unsigned long lim_val;

            if (STREQ(argv[optind], "unlimited")) {
                lim_val = RLIM_INFINITY;
            } else if (get_ulong(argv[optind], 10, &lim_val) == -1)
                use_err("invalid number: %s", argv[optind]);

            if (soft) {
                rlim.rlim_cur = lim_val;
            } else {
                rlim.rlim_max = lim_val;
            }

            if (setrlimit(res_val, &rlim) == -1)
                use_err("setting limit: %s: %m", res_desc);
        }
    }

    return STATUS_SUCCESS;
}

static void get_symb_mode(char octal, char buf[4]) {
    int val = octal - '0';
    int i = 0;

    if (!(val & 4))
        buf[i++] = 'r';

    if (!(val & 2))
        buf[i++] = 'w';

    if (!(val & 1))
        buf[i++] = 'x';

    buf[i] = '\0';
}

static sh_status run_umask_builtin(int argc, char **argv, shell_env *_) {
    if (validate_argc(argv[0], argc, 0, 2) == -1)
        return STATUS_FAIL;

    enum { HELP, SYMBOLIC, OPT_MAX};
    const char *synop = "umask [-S] [mode]";

    linc_args opts[] = {
        [HELP]     = OPTION(help,     'h', ARG_NONE),
        [SYMBOLIC] = OPTION(symbolic, 'S', ARG_NONE),
        [OPT_MAX]  = {0}
    };

    if (linc_args_parse(argc, argv, opts, 0) == -1)
        return STATUS_FAIL;

    if (opts[HELP].found) {
        puts(synop);
        return STATUS_SUCCESS;
    }

    if (optind < argc - 1)
        use_err("unexpected arguments found");

    mode_t mode = umask(0);

    if (optind == argc - 1) {
        unsigned long tmp;

        if (get_ulong(argv[optind], 8, &tmp) == -1) {
            umask(mode);
            use_err("invalid mode: %s", argv[optind]);
        }

        mode = tmp & 0777;
    }

    umask(mode);

    if (opts[SYMBOLIC].found) {
        char buf[4] = "";

        int n = snprintf(buf, sizeof(buf), "%03o", (unsigned int)mode);
        if (n != 3)
            use_err("fatal I/O error");

        char symb[4];
        static const char groups[] = { 'u', 'g', 'o' };

        for (size_t i = 0; i < 3; ++i) {
            get_symb_mode(buf[i], symb);
            printf("%c=%s%c", groups[i], symb, (i == 2) ? '\n' : ',');
        }
    } else if (optind == argc) {
        printf("%04o\n", (unsigned int)mode);
    }

    return STATUS_SUCCESS;
}

static sh_status run_history_builtin(int argc, char **argv, shell_env *_) {
    if (validate_argc(argv[0], argc, 0, 1) == -1)
        return STATUS_FAIL;

    enum { CLEAR, NOHL, OPT_MAX };
    linc_args opts[] = {
        [CLEAR]   = OPTION(clear, 'c', ARG_NONE),
        [NOHL]  = OPTION(nohl, 'h', ARG_NONE),
        [OPT_MAX] = {0}
    };

    if (linc_args_parse(argc, argv, opts, LINC_ARGS_NO_NON_OPTS) == -1)
        return STATUS_FAIL;

    if (opts[CLEAR].found) {
        input_clear_history();
    } else {
        char *const *hist = input_get_history();

        for (size_t i = 0; i < linc_hda_size(hist); ++i) {
            input_buf ibuf = input_get_cells(hist[i], 0);
            if (!opts[NOHL].found)
                in_highlight(&ibuf, hist[i], strlen(hist[i]));

            for (size_t y = 0; y < ibuf.cells.size; ++y)
                input_draw_cell(&ibuf.cells.data[y], nullptr, false, true);

            input_free_cells(&ibuf);
            printf("\n");
        }
    }

    return STATUS_SUCCESS;
}

static sh_status run_read_builtin(int argc, char **argv, shell_env *env) {
    if (validate_argc(argv[0], argc, 1, -1) == -1)
        return STATUS_FAIL;

    enum { READ_EOF, PROMPT, OPT_MAX };

    linc_args opts[] = {
        [READ_EOF] = OPTION(eof,    'z', ARG_NONE),
        [PROMPT]   = OPTION(prompt, 'p', ARG_REQ, ARG_STR),
        [OPT_MAX]  = {0}
    };

    if (linc_args_parse(argc, argv, opts, 0) == -1)
        return STATUS_FAIL;

    if (optind < argc - 1)
        use_err("unexpected arguments found");

    if (optind == argc)
        use_err("no variable specified");

    if (!env->job_ctrl || env->subsh)
        use_err("can't invoke shell here");

    env->input = true;

    char *line = input_get_line((opts[PROMPT].found)
            ? opts[PROMPT].val_str
            : "");

    env->input = false;

    if (!line)
        use_err("failed to read line");

    if (var_add(&env->vars, argv[optind], line, 0) == -1) {
        free(line);
        use_err("bad variable name");
    }

    free(line);
    return STATUS_SUCCESS;
}

static sh_status run_exec_builtin(int argc, char **argv, shell_env *_) {
    if (validate_argc(argv[0], argc, 1, -1) == -1)
        return STATUS_FAIL;

    enum { NAME, NO_ENV, LOGIN_SH, OPT_MAX };

    linc_args opts[] = {
        [NAME]     = OPTION(name,     'n', ARG_REQ, ARG_STR),
        [NO_ENV]   = OPTION(no-env,   'c', ARG_NONE),
        [OPT_MAX]  = {0}
    };

    if (linc_args_parse(argc, argv, opts, 0) == -1)
        return STATUS_FAIL;

    if (optind == argc)
        return STATUS_SUCCESS;

    if (env.job_ctrl)
        job_hangup();

    if (env.interactive && !sh_opts[OPT_CLEAN].found)
        history_save(".sea_history");

    char *program = argv[optind];

    if (opts[NAME].found)
        argv[optind] = opts[NAME].val_str;

    if (!opts[NO_ENV].found) {
        execvp(program, &argv[optind]);
    } else {
        execve(program, &argv[optind], (char *[]){ nullptr });
    }

    argv[optind] = program;

    use_err_imp("exec", "%m: %s", argv[optind]);
    return STATUS_FAIL;
}

static sh_status run_trap_builtin(int argc, char **argv, shell_env *_) {
    if (validate_argc(argv[0], argc, 2, -1) == -1)
        return STATUS_FAIL;

    for (int i = 2; i < argc; ++i) {
        int trap;

        if (STREQ("EXIT", argv[i])) {
            trap = TRAP_EXIT;
        } else {
            trap = arg_to_sig(argv[i]);
            if (trap == -1) {
                use_err_imp(argv[0], "unknown signal: %s", argv[i]);
                continue;
            }
        }

        /* Note**
         *
         * This also initializes the linc_string
         * */

        linc_string_free(&sh_traps[trap].trap);

        if (STREQ("-", argv[1])) {
            if (sh_traps[trap].has_trap) {
                sh_traps[trap].has_trap = false;

                if (trap < NSIG_MAX)
                    sig_set_handler(trap, sh_traps[trap].ohandler);
            }
        } else {
            linc_string_append(&sh_traps[trap].trap, argv[1]);
            sh_traps[trap].has_trap = true;

            if (trap < NSIG_MAX)
                sh_traps[trap].ohandler = sig_set_handler(trap, signal_handler);
        }
    }

    return STATUS_SUCCESS;
}

static sh_status run_type_builtin(int argc, char **argv, shell_env *env) {
    enum { TYPE_ONLY, OPT_MAX };

    linc_args opts[] = {
        [TYPE_ONLY] = OPTION(type, 't', ARG_NONE),
        [OPT_MAX]   = {0}
    };

    if (linc_args_parse(argc, argv, opts, 0) == -1)
        return STATUS_FAIL;

    sh_status status = STATUS_SUCCESS;

    for (int i = optind; i < argc; ++i) {
        size_t len = strlen(argv[i]);

        if (len == 0) {
            printf("'' is unknown\n");
            continue;
        }

        if (!opts[TYPE_ONLY].found)
            printf("%s is", argv[i]);

        if (lx_get_spec(argv[i], len) != LX_SP_NONE) {
            printf((opts[TYPE_ONLY].found) ? "" : " a ");
            printf("keyword\n");
        } else if (get_builtin(argv[i])) {
            printf((opts[TYPE_ONLY].found) ? "" : " a ");
            printf("builtin\n");
        } else if (mp_lookup(&env->funcs, argv[i], strlen(argv[i]), nullptr)) {
            printf((opts[TYPE_ONLY].found) ? "" : " a ");
            printf("function\n");
        } else if (in_path(argv[i])) {
            printf((opts[TYPE_ONLY].found) ? "" : " a ");
            printf("command\n");
        } else {
            printf((opts[TYPE_ONLY].found) ? "" : " ");
            printf("unknown\n");
            status = STATUS_FAIL;
        }
    }

    return status;
}

static sh_status run_eval_builtin(int argc, char **argv, shell_env *env) {
    if (argc != 2)
        use_err("expected evaluation string");

    env->frame->sourcing = true;

    sh_status status = sh_run(argv[1], strlen(argv[1]), (ps_opt){
        .parse_all = true, .err_cb = sh_on_parse_err
    });

    return status;
}

static sh_status run_argv_builtin(int argc, char **argv, shell_env *_) {
    enum { READ_STDIN, OPT_MAX };

    linc_args opts[] = {
        [READ_STDIN] = OPTION(read, 'r', ARG_NONE),
        [OPT_MAX]   = {0}
    };

    if (linc_args_parse(argc, argv, opts, 0) == -1)
        return STATUS_FAIL;

    for (int i = optind; i < argc; ++i)
        printf("arg: %s\n", argv[i]);

    printf("argc: %d\n", argc);

    int n;
    char buf[4096];

    if (opts[READ_STDIN].found) {
        if ((n = read(STDIN_FILENO, buf, 4096)) > 0) {
            printf("STDIN: %.*s", n, buf);
        } else {
            printf("STDIN: Nothing!\n");
        }
    }

    return STATUS_SUCCESS;
}

typedef struct {
    int parse_depth;
} trace_ctx;

static void print_tok(lx_tok tok) {
    if (!TOKIN(tok.kind, LX_TOK_EOF, LX_TOK_SPACE)) {
        printf("[%.*s]", (int)tok.n, tok.start);
    } else if (tok.kind == LX_TOK_EOF) {
        printf("EOF");
    } else {
        printf("[ ]");
    }
}

static void print_mode(lx_mode mode) {
    switch (mode) {
    case LX_M_DBLQ:
        printf("DBLQ");
        break;
    case LX_M_SGLQ:
        printf("SGLQ");
        break;
    case LX_M_NOQ:
        printf("NOQ");
        break;
    case LX_M_LINES:
        printf("LINES");
        break;
    case LX_M_HDOC:
        printf("HDOC");
        break;
    default:
        break;
    }
}

static void parse_trace_cb(ps_trace_ctx *ctx, void *user) {
    trace_ctx *trace = (trace_ctx *)user;

    if (ctx->action_type == AST_NODE_ENTER || ctx->action_type == AST_NODE_EXIT)
        if (ctx->node_type == AST_NODE_CHAIN ||
            ctx->node_type == AST_NODE_ANDOR ||
            ctx->node_type == AST_NODE_PLINE ||
            ctx->node_type == AST_NODE_CMD   ||
            // ctx->node_type == AST_NODE_TEXT  ||
            ctx->node_type == AST_NODE_AST)
            return;

    if (ctx->action_type == AST_NODE_EXIT)
        --trace->parse_depth;

    for (int i = 0; i < trace->parse_depth; ++i)
        printf("  ");

    switch (ctx->action_type) {
    case AST_NODE_ERROR:
        printf("\x1b[31merror\x1b[m ");
        print_tok(ctx->tok);
        printf(" in ");
        break;
    case AST_NODE_RECOVER:
        printf("\x1b[33mrecover\x1b[m past");
        print_tok(ctx->tok);
        printf(" in ");
        break;
    case AST_NODE_ADVANCE:
        printf("\x1b[34madvance\x1b[m past ");
        print_tok(ctx->tok);
        printf(" in ");
        break;
    case AST_NODE_ENTER:
        printf("\x1b[37menter(%s)\x1b[m at ", ctx->node_str);
        print_tok(ctx->tok);
        printf(" in ");
        ++trace->parse_depth;
        break;
    case AST_NODE_EXIT:
        printf("\x1b[37mexit(%s)\x1b[m %s at ", ctx->node_str,
            (ctx->status == PS_OK) ? "OK" : "FAIL");
        print_tok(ctx->tok);
        printf(" collected %zu toks", ctx->span.toks.size);
        // printf(" [i=%zu,n=%zu]", ctx->span.i, ctx->span.n);
        printf(" in ");
        break;
    case AST_NODE_MODE:
        printf("\x1b[36mmode\x1b[m to ");
        break;
    }

    print_mode(ctx->mode);
    printf("\n");
}

static void parse_reconstruct_cb(ps_trace_ctx *ctx, void *_) {
    if (ctx->action_type != AST_NODE_ADVANCE)
        return;
    if (ctx->tok.kind == LX_TOK_SPACE) {
        printf(" ");
        return;
    }
    if (TOKIN(ctx->tok.kind, LX_TOK_EOF, LX_TOK_NL))
        return;

    printf("%.*s", (int)ctx->tok.n, ctx->tok.start);
}

static sh_status run_trace_builtin(int argc, char **argv, shell_env *_) {
    enum { RECONSTRUCT, OPT_MAX };

    linc_args opts[] = {
        [RECONSTRUCT] = OPTION(read, 'r', ARG_NONE),
        [OPT_MAX]   = {0}
    };

    if (linc_args_parse(argc, argv, opts, 0) == -1)
        return STATUS_FAIL;

    if (optind == argc)
        use_err("not enough arguments");

    if (STREQ("", argv[optind]))
        return STATUS_SUCCESS;

    trace_ctx trace = {0};

    ps_opt popts = {
        .node_cb = (opts[RECONSTRUCT].found)
            ? parse_reconstruct_cb
            : parse_trace_cb,
        .cont_on_err = true,
        .parse_all = true,
        .node_user = &trace,
    };

    ps_ast *ast;
    ps_parse p = ps_create(argv[optind], strlen(argv[optind]), popts);

    if (opts[RECONSTRUCT].found)
        printf("[");

    if (ps_next(&p, &ast) == PS_OK)
        ast_unref(ast);

    if (opts[RECONSTRUCT].found)
        printf("]\n");

    ps_destroy(&p);
    return STATUS_SUCCESS;
}

static sh_builtin builtins[BUILTIN_COUNT] = {
#define X(_name) { .name = #_name, .func = run_##_name##_builtin },
    BUILTIN_DATA
#undef X
};

sh_builtin *get_builtin(const char *arg) {
    for (size_t i = 0; i < BUILTIN_COUNT; ++i)
        if (STREQ(builtins[i].name, arg))
            return &builtins[i];

    return nullptr;
}
