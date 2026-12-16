#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/timerfd.h>
#include <time.h>
#include <stdarg.h>
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>

#include "linc/array.h"
#include "linc/xsys.h"
#include "t_utils.h"
#include "t_harness.h"

void test_fatal(const char *file, int line, const char *fmt, ...) {
    va_list va;

    fflush(stdout);
    fflush(stderr);

    fprintf(stderr, "\n\x1b[41m!FATAL ERROR!\x1b[0m:%s:%d: ", file, line);
    va_start(va, fmt);
    vfprintf(stderr, fmt, va);
    va_end(va);
    fprintf(stderr, "\n");

    test_harness_deinit();
    exit(EXIT_FAILURE);
}

void add_lines(da_dstr *lines, const char *str) {
    assert(lines && str);

    if (strcmp(str, "") == 0)
        return;

    if (lines->size == 0) {
        linc_string *line = linc_array_push(lines);
        *line = LINC_STRING_INIT;
    }

    for (const char *c = str; *c != '\0'; ++c) {
        if (*c == '\n') {
            linc_string *line = linc_array_push(lines);
            *line = LINC_STRING_INIT;
            continue;
        }

        linc_string_push(&lines->data[lines->size - 1], *c);
    }
}

void test_write(const char *fmt, ...) {
    va_list va;
    char *p;

    va_start(va, fmt);
    if (vasprintf(&p, fmt, va) < 0)
        xtest_fatal("vasprintf: %m");
    va_end(va);

    add_lines(&test->test_lines, p);
    add_lines(&test->test_lines, "\n");
    free(p);
}

void test_relink(const char *target, const char *link) {
    if (unlink(link) == -1 && errno != ENOENT)
        xtest_fatal("unlink(%s): %m", link);

    if (symlink(target, link) == -1)
        xtest_fatal("symlink(%s, %s): %m", target, link);
}

FILE *new_tmp_file(char *path) {
    int fd = mkostemp(path, O_CLOEXEC);
    if (fd == -1)
        xtest_fatal("mkotemp(%s): %m", path);

    FILE *f = fdopen(fd, "r+");
    if (!f)
        xtest_fatal("fdopen: %m");

    return f;
}

void convert_special_chars(linc_string *str_out) {
    linc_string out = LINC_STRING_INIT;

    for (char *c = str_out->cstr; *c != '\0'; ++c) {
        if (strncmp(c, "\033[", 2) == 0) {
            linc_string_append(&out, "CSI");
            ++c;
        } else {
            switch (*c) {
            case '\n': linc_string_append(&out, "\\n"); break;
            case '\t': linc_string_append(&out, "\\t"); break;
            case '\r': linc_string_append(&out, "\\r"); break;
            case '\b': linc_string_append(&out, "\\b"); break;
            case '\a': linc_string_append(&out, "\\a"); break;
            case '\f': linc_string_append(&out, "\\f"); break;
            case '\v': linc_string_append(&out, "\\v"); break;
            default:
                if (*c < 0x20) { /* fallback to caret notation */
                    linc_string_push(&out, '^');
                    linc_string_push(&out, *c + '@');
                } else if (*c == 0x7F) { /*DEL*/
                    linc_string_push(&out, *c);
                } else {
                    linc_string_push(&out, *c);
                }
            }
        }
    }

    linc_string_free(str_out);
    *str_out = out;
}

struct itimerspec ms_to_its(int ms) {
    int sec = ms / 1000;
    ms %= 1000;

    int ns = ms * 1000000;

    struct itimerspec its = {
        .it_value = {.tv_sec = sec, .tv_nsec = ns},
        .it_interval = {0}
    };

    return its;
}

void set_timerfd(int tfd, int ms) {
    struct itimerspec its = ms_to_its(ms);
    if (timerfd_settime(tfd, 0, &its, NULL) == -1)
        xtest_fatal("timerfd_settime: %m");
}

int start_timerfd(int ms) {
    if (memcheck)
        ms *= 15;

    struct itimerspec its;
    its = ms_to_its(ms);

    int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC);
    if (tfd == -1)
        xtest_fatal("timerfd_create: %m");

    if (timerfd_settime(tfd, 0, &its, NULL) == -1)
        xtest_fatal("timerfd_settime: %m");

    return tfd;
}

char *flush_stream(int fd, bool break_on_eio) {
#define FLUSH_STREAM_BS 4096
    int flags = fcntl(fd, F_GETFL);
    if (flags == -1)
        xtest_fatal("fcntl");

    if (!(flags & O_NONBLOCK))
        xtest_fatal("flush_stream receieved blocking fd");

    char *out = NULL;
    size_t out_size = 0;

    while (true) {
        char pbuf[FLUSH_STREAM_BS];
        int num_read = read(fd, pbuf, FLUSH_STREAM_BS);

        if (num_read == -1) {
            if (errno == EAGAIN) {
                break;
            } else if (break_on_eio && errno == EIO) {
                break;
            } else {
                xtest_fatal("read: %m");
            }
        }

        out = realloc(out, out_size + num_read);
        if (!out)
            xtest_fatal("realloc: %m");

        memcpy(out + out_size, pbuf, num_read);
        out_size += num_read;
    }

    out = realloc(out, out_size + 1);
    if (!out)
        xtest_fatal("realloc: %m");
    out[out_size] = '\0';

    return out;
}

struct Arena {
    da_charp blocks;
    size_t block_n;
};

Arena *arena_create(void) {
    Arena *arena = xcalloc(1, sizeof(Arena));
    return arena;
}

void arena_destroy(Arena *arena) {
    for (size_t i = 0; i < arena->block_n; ++i)
        free(arena->blocks.data[i]);

    linc_array_free(&arena->blocks);
    free(arena);
}

void *arena_alloc(size_t size, void *ctx) {
    Arena *arena = ctx;

    void *p = xmalloc(size);
    *linc_array_push(&arena->blocks) = p;

    arena->block_n++;

    return p;
}

void arena_free(void *ptr, size_t size, void *ctx) {
    (void)ptr,(void)size,(void)ctx;
    return;
};

char *strdup_alloc(const char *str, Arena *alloc) {
    size_t n = strlen(str) + 1;
    char *out = arena_alloc(n, alloc);
    memcpy(out, str, n);

    return out;
}
