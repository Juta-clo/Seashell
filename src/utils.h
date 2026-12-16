#ifndef UTILS_H
#define UTILS_H

#include <stdio.h>
#include <stdnoreturn.h>

#include "linc.h"
#include "linc/array.h"
#include "linc/string.h"
#include "linc/log.h" // IWYU pragma: export

#define FD_MOVE_CLOEXEC 1
#define FD_MOVE_EXACT   2

#define ARRLAST(_arr) \
    ({ \
        __auto_type ARREND_arr = (_arr); \
        assert((ARREND_arr)->size > 0 && (ARREND_arr)->cap > 0); \
        &(ARREND_arr)->data[(ARREND_arr)->size - 1]; \
    })

#define LOG_INFO(...) \
    linc_log_write(env.shell_log, LINC_LOG_INFO, LINC_SITE, __VA_ARGS__)

#define LOG_WARN(...) \
    linc_log_write(env.shell_log, LINC_LOG_WARN, LINC_SITE, __VA_ARGS__)

#define LOG_ERR(...) \
    linc_log_write(env.shell_log, LINC_LOG_ERROR, LINC_SITE, __VA_ARGS__)

#define MIN(a, b) \
    ({ \
        __auto_type min_a = (a); \
        __auto_type min_b = (b); \
        \
        ((min_a) < (min_b)) ? (min_a) : (min_b); \
    })

#define MAX(a, b) \
    ({ \
        __auto_type max_a = (a); \
        __auto_type max_b = (b); \
        \
        ((max_a) > (max_b)) ? (max_a) : (max_b); \
    })

#define STREQ(_a, _b) (strcmp(_a, _b) == 0)

#define STREQN(_a, _b, _n) \
    (strlen(_a) == (_n) && strncmp(_a, _b, _n) == 0)

#define STRINGIFY(_str) #_str

#define ARRLEN(_arr) \
        sizeof(_arr) / sizeof(typeof(*_arr))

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

LINC_ARRAY_TYPE(da_charp, char *);
LINC_ARRAY_TYPE(da_int, int);

#define GET_INT_NON_NEG 1

#define OPTION(_long_name, _short_name, _has_arg, ...) \
    { \
        .long_name = (#_long_name), \
        .short_name = (_short_name), \
        .has_arg = LINC_ARGS_##_has_arg, \
        .arg_type = (int){ __VA_OPT__(LINC_ARGS_##__VA_ARGS__) }, \
    }

__attribute__ ((__warn_unused_result__))
char **argv_copy(char **argv);
size_t argv_len(char **argv);
void argv_free(char **argv);
void argv_free_free(da_charp *arr);

void get_path_entries(da_charp *pents);
da_charp build_path_candidates(const char *name);
bool in_path(const char *text);
int open_sea_file(const char *file, int flags, mode_t mode);
char *make_sea_file(const char *file);
char *int_to_str(int num);
char *string_combine(const char *s1, const char *s2, linc_allo *allo);
char *string_combine_n(const char *s1, const char *s2, size_t n,
        linc_allo *allo);
int trim_newlines_raw(char *data, size_t n);
void trim_newlines(linc_string *data);
void read_to_eof(int fd, linc_string *data);
int fd_dup(int fd, bool cloexec);
int fd_move(int fd1, int fd2, uint64_t falgs);
int get_ulong(const char *arg, int base, unsigned long *num);
int get_int(const char *arg, int *num, int flags);
bool is_bin(const char *path);
bool is_file(const char *path);
bool is_dir(const char *file);
char *strdup_alloc(const char *str, linc_allo *allo);
char *strndup_alloc(const char *str, size_t n, linc_allo *allo);

#endif
