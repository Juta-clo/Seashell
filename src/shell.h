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

#define STATUS_FAIL    (sh_status){ .val = EXIT_FAILURE }
#define STATUS_SUCCESS (sh_status){0}

struct sh_status {
    int val;
    bool intr;
    bool stop;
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

void process_signals(void);
void print_job_event(const job_event *jev, bool verbose);

void seashell_shutdown(void);
int line_to_ast(const char *line, size_t n, ps_ast *ast, ps_scan *scan);
void ast_release(ps_ast *ast);
ps_ast *ast_acquire(const char *line, size_t n, bool alias);

void set_param_list(da_charp *params);
void unset_param_list(da_charp *params);
da_charp create_param_list(int argc, char **argv);
void destroy_param_list(da_charp *params);

int shell_run_capture_internal(const ps_ast *ast);
int shell_run_capture(const ps_ast *ast, int *pid);

sh_status shell_wait_pline(int jid, bool return_intr);
sh_status shell_run_file(const char *path, bool silent);
sh_status shell_run_chain(ps_chain *chain);
sh_status shell_run_ast(const ps_ast *ast);
sh_status shell_run(const char *line);

#endif
