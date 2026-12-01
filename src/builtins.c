#include <linux/limits.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <assert.h>

#include "shell.h"
#include "variable.h"
#include "state.h"
#include "jobs.h"
#include "builtins.h"
#include "utils.h"

#include <linc/args.h>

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
    /* - just to be consistent */
    if (STREQ("-HUP", sig_arg))   return SIGHUP;
    if (STREQ("-INT", sig_arg))   return SIGINT;
    if (STREQ("-QUIT", sig_arg))  return SIGQUIT;
    if (STREQ("-KILL", sig_arg))  return SIGKILL;
    if (STREQ("-USR1", sig_arg))  return SIGUSR1;
    if (STREQ("-SEGV", sig_arg))  return SIGSEGV;
    if (STREQ("-USR2", sig_arg))  return SIGUSR2;
    if (STREQ("-PIPE", sig_arg))  return SIGPIPE;
    if (STREQ("-ALRM", sig_arg))  return SIGALRM;
    if (STREQ("-TERM", sig_arg))  return SIGTERM;
    if (STREQ("-CHLD", sig_arg))  return SIGCHLD;
    if (STREQ("-CONT", sig_arg))  return SIGCONT;
    if (STREQ("-STOP", sig_arg))  return SIGSTOP;
    if (STREQ("-TSTP", sig_arg))  return SIGTSTP;
    if (STREQ("-TTIN", sig_arg))  return SIGTTIN;
    if (STREQ("-TTOU", sig_arg))  return SIGTTOU;
    if (STREQ("-WINCH", sig_arg)) return SIGWINCH;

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

    /* Save current tty state then apply saved tty state for the
     * job if one was saved (it was a foreground job) */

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

    env->fg_jid = jid;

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

    if (killpg(pgid, SIGCONT) == -1 && errno != ESRCH)
        use_err("killpg: %m");

    job_event jev;
    if (job_set_running(jid, &jev)) {
        print_job_event(&jev, false);
        job_event_free(&jev);
    }

    return STATUS_SUCCESS;
}

/* default sig is TERM */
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
        sig = arg_to_sig(signal_arg);
        if (sig == -1)
            use_err("unknown signal: %d", sig);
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

static sh_status run_jobs_builtin(int argc, char **argv, shell_env *env) {
    if (env->subsh || !env->job_ctrl)
        use_err("no job control in this shell");

    int arg_n = validate_argc(argv[0], argc, 0, 1);
    if (arg_n == -1)
        return STATUS_FAIL;

    enum {
        SHOW_PIDS,
    };

    linc_args jobs_opts[] = {
        [SHOW_PIDS] = {
            .long_name = "long",
            .short_name = 'l',
            .has_arg = LINC_ARGS_ARG_NONE,
        },
        (linc_args){0}
    };

    if (linc_args_parse(arg_n + 1, argv, jobs_opts, LINC_ARGS_NO_NON_OPTS) == -1)
        return STATUS_FAIL;

    da_jevent jevs = job_get_snapshot();
    for (size_t i = 0; i < jevs.size; ++i) {
        print_job_event(&jevs.data[i], jobs_opts[SHOW_PIDS].found);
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

    if (env.subsh)
        _exit(status);

    printf("exit\n");
    exit(status);

    ASSERT(false && "unexpected control flow");
    return STATUS_FAIL;
}

static sh_status run_cd_builtin(int argc, char **argv, shell_env *env) {
    if (validate_argc(argv[0], argc, 0, 1) == -1)
        return STATUS_FAIL;

    char *path;

    if (!argv[1]) {
        sh_var *var = lookup_var(&env->vars, "HOME");
        path = (var) ? var->value : ".";
    } else {
        path = argv[1];
    }

    if (chdir(path) == -1)
        use_err("%m");

    char cwd_buf[PATH_MAX];

    if (getcwd(cwd_buf, PATH_MAX))
        add_var(&env->vars, "PWD", cwd_buf, false, false);

    return STATUS_SUCCESS;
}

static sh_status run_export_builtin(int argc, char **argv, shell_env *env) {
    if (validate_argc(argv[0], argc, 2, 2) == -1)
        return STATUS_FAIL;

    if (add_var(&env->vars, argv[1], argv[2], true, false) == -1)
        use_err("failed to add variable");

    return STATUS_SUCCESS;
}

static sh_status run_vars_builtin(int argc, char **argv, shell_env *env) {
    if (validate_argc(argv[0], argc, 0, 0) == -1)
        return STATUS_FAIL;

    for (size_t i = 0; i < env->vars.pairs.size; ++i) {
        mpair *pair = &env->vars.pairs.data[i];
        sh_var *var = pair->value;

        if (var->export)
            printf("(export) ");

        printf("%s=%s\n", (char *)pair->key, var->value);
    }

    return STATUS_SUCCESS;
}

static sh_status run_set_builtin(int argc, char **argv, shell_env *env) {
    if (validate_argc(argv[0], argc, 2, 2) == -1)
        return STATUS_FAIL;

    if (add_var(&env->vars, argv[1], argv[2], false, false) == -1)
        use_err("failed to add variable");

    return STATUS_SUCCESS;
}

static sh_status run_unset_builtin(int argc, char **argv, shell_env *env) {
    int arg_n = validate_argc(argv[0], argc, 1, 2);
    if (arg_n == -1)
        return STATUS_FAIL;

    enum {
        OPT_FUNC,
    };

    linc_args opts[] = {
        [OPT_FUNC] = {
            .long_name = "function",
            .short_name = 'f',
            .has_arg = LINC_ARGS_ARG_OPT,
            .arg_type = LINC_ARGS_ARG_NONE
        },
        (linc_args){0}
    };

    if (linc_args_parse(arg_n + 1, argv, opts, 0) == -1)
        return STATUS_FAIL;

    if (!argv[optind])
        use_err("missing target");

    if (opts[OPT_FUNC].found) {
        void *func;

        if (mp_str_lookup(&env->funcs, argv[optind], &func) == 0) {
            ast_release(((ps_cmd *)func)->ast);

            if (mp_str_delete(&env->funcs, argv[optind], false) == -1)
                return STATUS_FAIL;
        }
    } else {
        if (delete_var(&env->vars, argv[optind], false) == -1)
            use_err("failed to delete variable");
    }

    return STATUS_SUCCESS;
}

static sh_status run_alias_builtin(int argc, char **argv, shell_env *_) {
    if (validate_argc(argv[0], argc, 2, 2) == -1)
        return STATUS_FAIL;

    char *key = strdup(argv[1]);
    char *value = strdup(argv[2]);

    if (!key || !value)
        use_err("strdup: %m");

    mp_str_add(&env.aliases, key, value);
    free(key);

    return STATUS_SUCCESS;
}

static sh_status run_unalias_builtin(int argc, char **argv, shell_env *_) {
    if (validate_argc(argv[0], argc, 1, 1) == -1)
        return STATUS_FAIL;

    char *key = strdup(argv[1]);

    if (!key)
        use_err("strdup: %m");

    mp_str_delete(&env.aliases, key, true);

    free(key);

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

    int saved_jid = env->fg_jid;
    env->sourcing = true;
    sh_status status = shell_run_file(argv[1], false);
    env->sourcing = false;
    env->fg_jid = saved_jid;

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

    if (env->func_level == 0 && !env->sourcing)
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

static sh_status run_wait_builtin(int argc, char **argv, shell_env *env) {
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

    if (job->stat == JOB_STOP)
        use_err("Job is stopped.");

    sh_status status = shell_wait_pline(job->jid, true);
    if (status.intr)
        printf("\n");

    return status;
}

static sh_status run_true_builtin(int argc, char **argv, shell_env *_) {
    if (validate_argc(argv[0], argc, 0, 0) == -1)
        return STATUS_FAIL;

    return STATUS_SUCCESS;
}

static sh_status run_false_builtin(int argc, char **argv, shell_env *_) {
    if (validate_argc(argv[0], argc, 0, 0) == -1)
        return STATUS_FAIL;

    return STATUS_FAIL;
}

static sh_builtin builtins[BUILTIN_COUNT] = {
    { .name = "exit", .func = run_exit_builtin },
    { .name = "cd", .func = run_cd_builtin },
    { .name = "export", .func = run_export_builtin },
    { .name = "vars", .func = run_vars_builtin },
    { .name = "jobs", .func = run_jobs_builtin },
    { .name = "kill", .func = run_kill_builtin },
    { .name = "fg", .func = run_fg_builtin },
    { .name = "bg", .func = run_bg_builtin },
    { .name = "set", .func = run_set_builtin },
    { .name = "unset", .func = run_unset_builtin },
    { .name = "alias", .func = run_alias_builtin },
    { .name = "unalias", .func = run_unalias_builtin },
    { .name = "break", .func = run_break_builtin },
    { .name = "continue", .func = run_continue_builtin },
    { .name = "return", .func = run_return_builtin },
    { .name = "source", .func = run_source_builtin },
    { .name = "wait", .func = run_wait_builtin },
    { .name = "true", .func = run_true_builtin },
    { .name = "false", .func = run_false_builtin }
};

sh_builtin *get_builtin(const char *arg) {
    for (size_t i = 0; i < BUILTIN_COUNT; ++i)
        if (STREQ(builtins[i].name, arg))
            return &builtins[i];

    return nullptr;
}
