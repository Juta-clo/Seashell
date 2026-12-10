#ifndef SIGNAL_FUNCS_H
#define SIGNAL_FUNCS_H

#include <signal.h>
#include <limits.h>

#include "linc/string.h"

#ifndef NSIG_MAX
#define NSIG_MAX NSIG
#endif

#define SIG_DATA \
    X(HUP)   X(INT)  X(QUIT)  X(KILL) \
    X(USR1)  X(SEGV) X(USR2)  X(PIPE) \
    X(ALRM)  X(TERM) X(CHLD)  X(CONT) \
    X(STOP)  X(TSTP) X(TTIN)  X(TTOU) \
    X(WINCH) X(XCPU)                  \

typedef void(sig_handler)(int);

typedef enum {
    TRAP_EXIT = NSIG_MAX,
} sh_trap;

typedef struct {
    bool has_trap;
    bool queued;
    linc_string trap;
    sig_handler *ohandler;
    volatile sig_atomic_t caught;
    const char *str;
} sh_sig;

extern sh_sig sh_traps[NSIG_MAX + 1];

void signal_handler(int sig);
bool sig_is_pending(int sig);
sig_handler *sig_set_handler(int sig, sig_handler *handler);
sigset_t sig_block(int sig);
sigset_t sig_unblock(int sig);

#endif
