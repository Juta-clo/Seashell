#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <linux/limits.h>
#include <string.h>
#include <assert.h>
#include <fcntl.h>
#include <string.h>

#include "linc.h"
#include "linc/args.h"
#include "linc/xsys.h"
#include "input.h"
#include "shell.h"
#include "variable.h"
#include "map.h"
#include "state.h"
#include "sigs.h"
#include "utils.h"
#include "shell.h"

#define ALIAS_MAX 4096
#define FUNC_MAX 4096

shell_env env = {0};
char *script_file = nullptr;

linc_args sh_opts[] = {
    [OPT_LOG_FD] =    OPTION(log-fd,       'r', ARG_REQ, ARG_INT),
    [OPT_LOG_FILE] =  OPTION(log-file,     'l', ARG_REQ, ARG_STR),
    [OPT_LOG_LEVEL] = OPTION(log-level,    't', ARG_REQ, ARG_STR),
    [OPT_CONFIG] =    OPTION(config-file,  'e', ARG_REQ, ARG_STR),
    [OPT_SCRIPT] =    OPTION(script,       'c', ARG_REQ, ARG_STR),
    [OPT_INIT_CMD] =  OPTION(init-command, 'C', ARG_REQ, ARG_STR),
    [OPT_CLEAN] =     OPTION(clean,        'q', ARG_NONE),
    [OPT_MAX] = {0}
};

void linc_init(int argc, char *const *argv) {
    if (linc_args_parse(argc, argv, sh_opts, 0) == -1)
        exit(EXIT_FAILURE);

    env.shell_fatal = (linc_fatal_target){ .handler = shell_fatal_handler };
    env.shell_log = (linc_log){ .sink = shell_log_sink };
    env.assert_log = (linc_log){ .sink = assert_log_sink };

    linc_fatal_set_target(env.shell_fatal);
    linc_log_set_default(env.shell_log);
}

void sig_restore(sigset_t *og_mask) {
    xsigprocmask(SIG_SETMASK, og_mask, nullptr);

    if (!(env.subsh & SUBSH_CAPTURE)) {
        sig_set_handler(SIGTTOU, SIG_DFL);
        sig_set_handler(SIGTTIN, SIG_DFL);
        sig_set_handler(SIGTSTP, SIG_DFL);
    }

    sig_set_handler(SIGQUIT, SIG_DFL);
    sig_set_handler(SIGTERM, SIG_DFL);

    sig_set_handler(SIGCHLD, SIG_DFL);
    sig_set_handler(SIGHUP, SIG_DFL);
    sig_set_handler(SIGINT, SIG_DFL);
    sig_set_handler(SIGXCPU, SIG_DFL);
}

void ignore_job_ctrl_signals(void) {
    sig_set_handler(SIGTTOU, SIG_IGN);
    sig_set_handler(SIGTTIN, SIG_IGN);
    sig_set_handler(SIGTSTP, SIG_IGN);
}

static void sig_init(void) {
    ignore_job_ctrl_signals();

    sig_set_handler(SIGQUIT, SIG_IGN);
    sig_set_handler(SIGTERM, SIG_IGN);

    sig_set_handler(SIGCHLD, signal_handler);
    sig_set_handler(SIGHUP, signal_handler);
    sig_set_handler(SIGINT, signal_handler);
    sig_set_handler(SIGXCPU, signal_handler);

    env.og_mask = sig_block(SIGCHLD);
    sig_block(SIGHUP);
    sig_block(SIGINT);
}

static void log_init(void) {
#define LOG_FILE_OPTS (O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC)
    env.log_fd = -1;

    if (sh_opts[OPT_LOG_FD].found) {
        int logfd = sh_opts[OPT_LOG_FD].val_int;
        env.log_fd = shell_fd_move(logfd, STATE_FD_LOG,
                FD_MOVE_CLOEXEC | FD_MOVE_EXACT);
    } else if (sh_opts[OPT_LOG_FILE].found) {
        int logfd = open(sh_opts[OPT_LOG_FILE].val_str, LOG_FILE_OPTS, 0666);
        if (logfd == -1) {
            perror("Failed to open log file");
            exit(EXIT_FAILURE);
        }

        env.log_fd = shell_fd_move(logfd, STATE_FD_LOG,
                FD_MOVE_CLOEXEC | FD_MOVE_EXACT);
    }

}

static void var_init(void) {
    mp_init(&env.vars, VAR_KEY_SIZE);

    for (char **ep = environ; *ep != nullptr; ++ep) {
        char *match = strchr(*ep, '=');
        if (!match)
            fatal("invalid environ entry");

        char *lhs = strndup(*ep, match - *ep);
        char *rhs = xstrdup(match + 1);
                /* no need to re-export, already in env */
        if (add_var(&env.vars, lhs, rhs, false, false) == -1)
            LOG_ERR("Failed to add environment variable");

        free(lhs);
        free(rhs);
    }

    char cwd_buf[PATH_MAX];
    if (getcwd(cwd_buf, PATH_MAX))
        add_var(&env.vars, "PWD", cwd_buf, false, false);

    add_var(&env.vars, "?", "0", false, false);
    add_var(&env.vars, "PID", nullptr, false, false);
}

sh_frame *push_frame(void) {
    env.frame = linc_array_push(&env.frames);
    *env.frame = (sh_frame){
        .saved_fds = { -1, -1, -1 }
    };

    if (env.frames.size > 1) {
        sh_frame *last = &env.frames.data[env.frames.size - 2];
        env.frame->sourcing = last->sourcing;
    }

    return env.frame;
}

void pop_frame(void) {
    ASSERT(env.frames.size > 1);
    linc_array_delete(&env.frames, env.frames.size - 1, 1);
    env.frame = &env.frames.data[env.frames.size - 1];
}

void env_init(int argc, char *const *argv) {
    xsetvbuf(stdin, nullptr, _IONBF, 0);
    xsetvbuf(stdout, nullptr, _IONBF, 0);
    xsetvbuf(stderr, nullptr, _IONBF, 0);

    linc_init(argc, argv);
    mp_init(&env.aliases, ALIAS_MAX);
    mp_init(&env.funcs, FUNC_MAX);
    lx_init();

    log_init();
    var_init();
    sig_init();

    push_frame();

    script_file = argv[optind];

    if (!sh_opts[OPT_SCRIPT].found && argv[optind] == nullptr)
        env.job_ctrl = true;

    if (env.job_ctrl) {
        env.tty_fd = xopen("/dev/tty", O_RDWR | O_CLOEXEC);
        env.tty_fd = shell_fd_move(env.tty_fd, STATE_FD_TTY,
                FD_MOVE_CLOEXEC | FD_MOVE_EXACT);

        linc_string data = {0};

        if (!sh_opts[OPT_CLEAN].found) {
            int fd = shell_open_sea_file(".sea_history", O_RDONLY, 0);
            if (fd != -1) {
                read_to_eof(fd, &data);
                xclose(fd);
            }
        }

        input_init(STATE_FD_TTY, data.cstr);
        input_set_suspend_mask(env.og_mask);
        input_sig_cb = on_input_sig;
        linc_string_free(&data);
    }

    if (!sh_opts[OPT_CLEAN].found)
        shell_config_init();

    LOG_INFO("seashell PID(%d)", getpid());
}
