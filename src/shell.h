#ifndef SHELL_H
#define SHELL_H

#include <termios.h>

#include "linc/array.h"
#include "jobs.h"
#include "parser.h"
#include "utils.h"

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

char *make_word_str(ps_word *word);
char *make_redir_str(ps_redir *redir);
char *make_cmd_str(ps_cmd *cmd);
char *make_pline_str(ps_pline *pline);
char *make_chain_str(ps_chain *chain);
char *make_ast_str(ps_ast *ast);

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
sh_status shell_run(const char *cmd, size_t n, ps_opts popts);
sh_status shell_run_file(const char *path, ps_opts popts, bool silent);
sh_status shell_capture_internal(const char *src, size_t n, int *rfd,
        ps_opts popts);
sh_status shell_run_capture(const char *src, size_t n, int *rfd, ps_opts popts);

#endif
