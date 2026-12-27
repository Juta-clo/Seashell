#ifndef BUILTINS_H
#define BUILTINS_H

#include "shell.h"
#include "state.h"

#define BUILTIN_DATA \
    X(exit)   X(cd)      X(export) X(jobs)     X(trace)  \
    X(kill)   X(fg)      X(bg)     X(set)      X(unset)  \
    X(alias)  X(unalias) X(break)  X(continue) X(return) \
    X(source) X(wait)    X(true)   X(false)    X(ulimit) \
    X(umask)  X(history) X(read)   X(exec)     X(trap)   \
    X(type)   X(eval)    X(args)                         \

#define X(...) +1
enum { BUILTIN_COUNT = 0 BUILTIN_DATA };
#undef X

typedef sh_status (*builtin_func)(int, char **, shell_env *);

typedef struct {
    const char *name;
    builtin_func func;
} sh_builtin;

sh_builtin *get_builtin(const char *arg);

#endif
