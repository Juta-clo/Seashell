#ifndef SHELL_H
#define SHELL_H

#include <termios.h>

#include "linc/array.h"
#include "jobs.h"
#include "parser.h"
#include "utils.h"

#define LOG_INFO(...) \
    linc_log_write(env.shell_log, LINC_LOG_INFO, LINC_SITE, __VA_ARGS__)
#define LOG_WARN(...) \
    linc_log_write(env.shell_log, LINC_LOG_WARN, LINC_SITE, __VA_ARGS__)
#define LOG_ERR(...) \
    linc_log_write(env.shell_log, LINC_LOG_ERROR, LINC_SITE, __VA_ARGS__)

#define fatal(...) \
    do { \
        LOG_ERR(__VA_ARGS__); \
        fatal_imp(__VA_ARGS__); \
    } while (false)

__attribute__ ((__format__(printf, 1, 2), __noreturn__))
void fatal_imp(const char *fmt, ...);

#define err_exit(...) \
    do { \
        LOG_ERR(__VA_ARGS__); \
        err_exit_imp(__VA_ARGS__); \
    } while (false)

__attribute__ ((__format__(printf, 1, 2), __noreturn__))
void err_exit_imp(const char *fmt, ...);

__attribute__ ((__format__(printf, 1, 2)))
void err_msg(const char *fmt, ...);

#define ASSERT_OP_EQ  ==
#define ASSERT_OP_NEQ !=
#define ASSERT_OP_G   >
#define ASSERT_OP_GEQ >=
#define ASSERT_OP_L   <
#define ASSERT_OP_LEQ <=

#define assert_imp(_op, _a, _b, _ap, _bp) \
    ({ \
        if (!(_a _op _b)) { \
            linc_log_write( \
                env.assert_log, LINC_LOG_ERROR, LINC_SITE, \
                "%s %s %s, %s = %Lg, %s = %Lg", \
                _ap, STRINGIFY(_op), _bp, \
                _ap, (long double)_a, _bp, (long double)_b \
            ); \
        \
            fatal_imp(nullptr); \
        } \
    })

#define ASSERT_(_op, _a, _b) \
    ({ \
        __auto_type assert_value_a = (_a); \
        __auto_type assert_value_b = (_b); \
        \
        assert_imp( \
            ASSERT_OP_##_op, \
            assert_value_a, assert_value_b, \
            #_a, #_b \
        ); \
    })

#define ASSERT(_a) \
    assert_bool_imp(LINC_SITE, _a, #_a);

void assert_bool_imp(linc_site site, ...);

typedef struct sh_pgrp sh_pgrp;
typedef struct sh_proc sh_proc;
typedef struct sh_status sh_status;

LINC_ARRAY_TYPE(da_sh_proc, sh_proc);

#define STATUS_ERROR    (sh_status){ .val = EXIT_FAILURE, .err = true }
#define STATUS_FAIL    (sh_status){ .val = EXIT_FAILURE }
#define STATUS_SUCCESS (sh_status){0}

struct sh_status {
    int val;
    bool intr;
    bool err;
};

struct sh_pgrp {
    pid_t pgid;
    da_sh_proc procs;
};

struct sh_proc {
    pid_t pid;
    bool subsh;
    char *cmd;
};

int shell_fd_dup(int fd, bool cloexec);
int shell_fd_move(int fd1, int fd2, uint64_t flags);
int shell_open_sea_file(const char *file, int flags, mode_t mode);
char *shell_make_sea_file(const char *file);
void shell_get_prompt(linc_string *prompt);
void shell_config_init(void);

void run_sig_traps(void);
void process_signals(void);
void on_input_sig(void);
void print_job_event(const job_event *jev, bool verbose);

int deregister_func(char *name);
int register_func(ps_cmd *cmd);
[[noreturn]] void seashell_exit(int status);
void set_param_list(da_charp *params);
void unset_param_list(da_charp *params);
da_charp create_param_list(int argc, char **argv);
void destroy_param_list(da_charp *params);
sh_status shell_wait_pline(int jid, bool return_intr);

sh_status shell_run_chain(ps_chain *chain);
sh_status shell_run_ast(const ps_ast *ast);
sh_status shell_run(const char *cmd, size_t n, ps_opt popts);
sh_status shell_run_file(const char *path, ps_opt popts, bool silent);
sh_status shell_capture_internal(const char *src, size_t n, int *rfd,
        ps_opt popts);
sh_status shell_run_capture(const char *src, size_t n, int *rfd, ps_opt popts);

#endif
