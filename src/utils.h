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
#define BUF_SIZE 1024

#define BITFL(_val) \
    (1u << _val)

#define ARRLAST(_arr) \
    ({ \
        __auto_type ARREND_arr = (_arr); \
        assert((ARREND_arr)->size > 0 && (ARREND_arr)->cap > 0); \
        &(ARREND_arr)->data[(ARREND_arr)->size - 1]; \
    })

#define MIN(a, b) ({ \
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
char *int_to_str(int num);
char *string_combine(const char *s1, const char *s2, linc_allo *allo);
char *string_combine_n(const char *s1, const char *s2, size_t n,
        linc_allo *allo);
int trim_newlines_raw(char *data, size_t n);
void trim_newlines(linc_string *data);
int read_to_eof(int fd, linc_string *data);
int get_ulong(const char *arg, int base, unsigned long *num);
int get_int(const char *arg, int *num, int flags);
bool is_bin(const char *path);
bool is_file(const char *path);
bool is_dir(const char *file);
char *strdup_alloc(const char *str, linc_allo *allo);
char *strndup_alloc(const char *str, size_t n, linc_allo *allo);
void *memdup(const void *src, size_t n);

#endif
