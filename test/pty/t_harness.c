#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/limits.h>
#include <ncurses.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/poll.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <linc/hds.h>
#include <linc/hda.h>
#include "t_harness.h"
#include "t_fixture.h"
#include "t_utils.h"

#define TEST_BIN_DIR "./test/pty/test_bins"

bool verbose = false;
bool memcheck = false;
bool script = true;

pty_harness ptyh = {0};
pty_test *test;
char dir_log_path[] = "/tmp/seashell/log/shlog-run-XXXXXX";
size_t dir_log_len = sizeof(dir_log_path) - 1;

static void test_make_dirs(void) {
    if (mkdir("/tmp/seashell", 0700) == -1 && errno != EEXIST)
        xtest_fatal("Failed to create seashell temp dir: %m");
    if (mkdir("/tmp/seashell/log", 0700) == -1 && errno != EEXIST)
        xtest_fatal("mkdir: %m");
    if (!mkdtemp(dir_log_path))
        xtest_fatal("mkdtemp: %m");

    test_relink(dir_log_path, "/tmp/shlog-latest");
}

static bool process_args(int argc, const char *const *argv) {
    for (int i = 0; i < argc; ++i) {
        if (strcmp("-v", argv[i]) == 0 || strcmp("--verbose", argv[i]) == 0) {
            verbose = true;
            linc_hds_append(ptyh.cmd_str, "--verbose");
        } else if (strcmp("-m", argv[i]) == 0 ||
                   strcmp("--memcheck", argv[i]) == 0) {
            memcheck = true;
            linc_hds_append(ptyh.cmd_str, "--memcheck");
        } else if (strcmp("-i", argv[i]) == 0 ||
                   strcmp("--interactive", argv[i]) == 0) {
            script = false;
            linc_hds_append(ptyh.cmd_str, "--interactive");
        } else if (strcmp("-h", argv[i]) == 0) {
            printf(
                "Custom harness options:\n"
                "  -m, --memcheck    Run the shell under Valgrind\n"
                "  -i, --interactive Open the debug REPL after failures\n"
                "  -v, --verbose     Describe passing tests\n"
                "\n"
                "Logs: /tmp/shlog-latest\n\n"
            );
            return false;
        } else {
            linc_hds_append(ptyh.cmd_str, argv[i]);
        }

        linc_hds_append(ptyh.cmd_str, " ");
    }

    return true;
}

void test_harness_init(int argc, const char *const *argv) {
    if (!process_args(argc, argv))
        return;

    test_make_dirs();

    char *path = getenv("PATH");
    char *new = nullptr;

    if (!path) {
        linc_hds_append(new, TEST_BIN_DIR);
    } else {
        linc_hds_append(new, path);
        linc_hds_append(new, ":");
        linc_hds_append(new, TEST_BIN_DIR);
    }

    if (setenv("PATH", new, 1) == -1)
        xtest_fatal("setenv: %m");

    linc_hds_free(new);

    /* unibi_from_env uses TERM */
    if (setenv("TERM", "xterm-256color", 1) == -1)
        xtest_fatal("setenv: %m");
}

void test_harness_deinit(void) {
    if (ptyh.log_file)
        fclose(ptyh.log_file);
    if (ptyh.log_raw_out)
        fclose(ptyh.log_raw_out);
    if (ptyh.log_raw_in)
        fclose(ptyh.log_raw_in);
    if (ptyh.log_snap)
        fclose(ptyh.log_snap);

    if (ptyh.fails == 0 && ptyh.val_errs == 0)
        ptyh.pass = true;
}

void print_val_sum(void) {
    printf("\nValgrind status -- ");
    if (ptyh.val_errs == 0)
        printf("\x1b[97;42mCLEAN\x1b[m\n");
    else
        printf("\x1b[97;41m%d TESTS DIRTY\x1b[m\n", ptyh.val_errs);
}

void test_resize_term(int row, int col) {
    if (row < 0 || col < 0)
        xtest_fatal("test_resize_term: bad row/col");

    vterm_set_size(test->vt.vp, row, col);
    test->vt.rows = row;
    test->vt.cols = col;

    struct winsize ws = { .ws_row = row, .ws_col = col };
    if (ioctl(test->mfd, TIOCSWINSZ, &ws) == -1)
        xtest_fatal("ioctl");
}

int test_poll(int tfd) {
    enum pfds {
        POLL_TFD, POLL_MFD, POLL_SH,
        POLL_VAL, POLL_NFDS
    };

    struct pollfd pollfds[POLL_NFDS] = {
        [POLL_TFD] = { .fd = tfd,           .events = POLLIN },
        [POLL_MFD] = { .fd = test->mfd,     .events = POLLIN },
        [POLL_SH]  = { .fd = test->sh_p[0],  .events = POLLIN },
        [POLL_VAL] = { .fd = test->val_p[0], .events = POLLIN }
    };

    while (true) {
        if (poll(pollfds, POLL_NFDS, -1) == -1)
            xtest_fatal("poll: %m");

        if (pollfds[POLL_TFD].revents & POLLIN)
            return -1;

        if (pollfds[POLL_MFD].revents & POLLIN) {
            char *data = flush_pty(test->mfd);
            linc_string_append(&test->pty_out_data, data);
            vt_write(data);
            free(data);
            return 0;
        }

        if (pollfds[POLL_SH].revents & POLLIN) {
            char *data = flush_pipe(test->sh_p[0]);
            linc_string_append(&test->shell_data, data);
            test_log("SHELL", "%s", data);
            free(data);
        }

        if (pollfds[POLL_VAL].revents & POLLIN) {
            char *data = flush_pipe(test->val_p[0]);
            linc_string_append(&test->val_data, data);
            test_log("VAL", "%s", data);
            free(data);
        }
    }
}

void test_pump_ms(int ms) {
    if (ms == 0) {
        char *data = flush_pty(test->mfd);
        linc_string_append(&test->pty_out_data, data);
        vt_write(data);
        free(data);

        data = flush_pipe(test->sh_p[0]);
        linc_string_append(&test->shell_data, data);
        free(data);

        data = flush_pipe(test->val_p[0]);
        linc_string_append(&test->val_data, data);
        free(data);

        return;
    }

    int tfd = start_timerfd(ms);

    while (test_poll(tfd) != -1)
        continue;

    if (close(tfd) == -1)
        xtest_fatal("close: %m");
}
