#ifndef SHELL_STATE_H
#define SHELL_STATE_H

#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <sys/signal.h>

#include "linc.h"
#include "linc/args.h"
#include "linc/log.h"
#include "map.h"
#include "utils.h"

#define NOFG 0

#define SUBSH_ASYNC   2
#define SUBSH_CAPTURE 4

#define STATE_FD_LOG          50
#define STATE_FD_TTY          51
#define STATE_FD_PRIVATE_BASE 64

typedef struct {
    int fg_jid;
    int saved_fds[3];
    bool sourcing;
} sh_frame;

LINC_ARRAY_TYPE(da_sh_frame, sh_frame);

static da_sh_frame frames = {0};

typedef struct {
    uint64_t subsh;
    bool job_ctrl;
    int loop_level;
    int func_level;
    int breaking;
    bool continuing;
    bool returning;
    bool input;

    int tty_fd;
    struct termios tio;
    sigset_t og_mask;

    map_t vars;
    map_t aliases;
    map_t funcs;
    da_charp cur_params;

    linc_fatal_target shell_fatal;
    linc_log shell_log;
    linc_log assert_log;
    int log_fd;
    da_sh_frame frames;
    sh_frame *frame;
} shell_env;

enum {
    OPT_LOG_FD,
    OPT_LOG_FILE,
    OPT_LOG_LEVEL,
    OPT_CONFIG,
    OPT_SCRIPT,
    OPT_INIT_CMD,
    OPT_CLEAN,
    OPT_MAX,
};

extern shell_env env;
extern char *script_file;
extern linc_args opts[];

extern volatile sig_atomic_t sigchld_caught;
extern volatile sig_atomic_t sighup_caught;
extern volatile sig_atomic_t sigint_caught;
extern volatile sig_atomic_t sigxcpu_caught;

void sigchld_handler(int);
void sighup_handler(int);
void sigint_handler(int);
void sigxcpu_handler(int);

void ignore_job_ctrl_signals(void);
void sig_restore(sigset_t *og_mask);
void env_init(int argc, char *const *argv);

void drop_shell_fds(bool apply);
sh_frame *push_frame(void);
void pop_frame(void);

void shell_fatal_handler(const linc_fatal_ctx *ctx, void *);
void assert_log_sink(const linc_log_ctx *ctx, void *user_ctx);
void shell_log_sink(const linc_log_ctx *ctx, void *user_ctx);

#endif
