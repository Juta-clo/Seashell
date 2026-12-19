#include <assert.h>
#include <linux/limits.h>
#include <pty.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>

#include "linc/hds.h"
#include "linc/hda.h"
#include "linc/xsys.h"
#include "t_assert.h"
#include "t_pview.h"
#include "unity_fixture.h" // IWYU pragma: keep
#include "t_fixture.h"
#include "t_harness.h"
#include "t_utils.h"

#define FD_START 25

static struct timespec tstart, tend;

static void test_open_log_files(void) {
    char log_path[4096];
    strcpy(log_path, dir_log_path);
    sprintf(&log_path[dir_log_len], "/%s", test->name);

    char log_raw_out_path[4096];
    strcpy(log_raw_out_path, dir_log_path);
    sprintf(&log_raw_out_path[dir_log_len], "/%s.out", test->name);

    char log_raw_in_path[4096];
    strcpy(log_raw_in_path, dir_log_path);
    sprintf(&log_raw_in_path[dir_log_len], "/%s.in", test->name);

    char log_snap_path[4096];
    strcpy(log_snap_path, dir_log_path);
    sprintf(&log_snap_path[dir_log_len], "/%s.snap", test->name);

    if (ptyh.log_file)
        fclose(ptyh.log_file);
    if (ptyh.log_raw_out)
        fclose(ptyh.log_raw_out);
    if (ptyh.log_raw_in)
        fclose(ptyh.log_raw_in);
    if (ptyh.log_snap)
        fclose(ptyh.log_snap);

    ptyh.log_file = fopen(log_path, "w+");
    if (!ptyh.log_file)
        xtest_fatal("fopen: %m");
    ptyh.log_raw_out = fopen(log_raw_out_path, "w+");
    if (!ptyh.log_raw_out)
        xtest_fatal("fopen: %m");
    ptyh.log_raw_in = fopen(log_raw_in_path, "w+");
    if (!ptyh.log_raw_in)
        xtest_fatal("fopen: %m");
    ptyh.log_snap = fopen(log_snap_path, "w+");
    if (!ptyh.log_snap)
        xtest_fatal("fopen: %m");
}

static void get_diff_msg(void) {
    if (test->vt.rows != test->vt_act.rows ||
        test->vt.rows != test->vt_exp.rows)
        xtest_fatal("unexpected row count");

    bool curs_dirty;
    da_int dirty_lines = vt_ch_dirty(&test->vt_exp, &test->vt_act, &curs_dirty,
            true);

    if (curs_dirty) {
        linc_string_appendf(&test->diff_msg, "CURSOR -- DIRTY\n");
    } else {
        linc_string_appendf(&test->diff_msg, "CURSOR -- CLEAN\n");
    }

    linc_string_appendf(&test->diff_msg, "expected [%d,%d] actual [%d,%d]\n",
            test->vt_exp.crow, test->vt_exp.ccol,
            test->vt_act.crow, test->vt_act.ccol);

    if (dirty_lines.size != 0) {
        linc_string_appendf(&test->diff_msg, "VTERM -- DIRTY\n");
        linc_string_appendf(&test->diff_msg, "---expected\n");
        linc_string_appendf(&test->diff_msg, "+++actual\n");

        for (size_t i = 0; i < dirty_lines.size; ++i) {
            int ind = dirty_lines.data[i];
            char *exp = test->vt_exp.lines.data[ind];
            char *act = test->vt_act.lines.data[ind];

            int n = strlen(act);
            while (n > 0 && act[n - 1] == ' ')
                --n;

            linc_string_appendf(&test->diff_msg, "%d -%s\n", ind, exp);
            linc_string_appendf(&test->diff_msg, "%d +%.*s\n", ind, (int)n, act);
        }
    } else {
        linc_string_appendf(&test->diff_msg, "VTERM -- CLEAN\n");
    }

    linc_array_free(&dirty_lines);
}

#define INFO_SEP "\x1b[1;38;2;255;133;54m:\x1b[m"

static void print_test_pass(void) {
    if (script) {
        printf("%s:%s:PASS\n",
                test->name, test->test_file);
    } else {
        printf("%s" INFO_SEP "%s" INFO_SEP "\x1b[97;42mPASS\x1b[m\n",
                test->name, test->test_file);
    }
}

static void print_test_fail(void) {
    if (script) {
        printf("%s:%s:",
                test->name, test->test_file);

        if (test->fail_line != 0)
            printf("%d:", test->fail_line);

        printf("%s:FAIL\n", test->fail_msg.cstr);
    } else {
        printf("%s" INFO_SEP "%s" INFO_SEP,
                test->name, test->test_file);

        if (test->fail_line != 0)
            printf("\x1b[1;38;2;50;200;150m%d\x1b[m" INFO_SEP, test->fail_line);

        printf("%s" INFO_SEP "\x1b[97;41mFAIL\x1b[m\n", test->fail_msg.cstr);
    }
}

static char **create_exec_argv(char **args) {
    assert(args);
    char **out = nullptr;
    char lfd_arg[ARG_MAX];

    if (pipe2(test->val_p, O_NONBLOCK) == -1)
        xtest_fatal("pipe2: %m");

    if (test->val_p[1] < FD_START) {
        int newfd = fcntl(test->val_p[1], F_DUPFD, test->val_p[1] + FD_START);
        if (newfd == -1)
            xtest_fatal("fcntl: %m");

        xclose(test->val_p[1]);
        test->val_p[1] = newfd;
    }

    if (memcheck) {
        char *val_cmd[] = {
            "valgrind",
                "--vgdb=no",
                "--quiet",
                "--leak-check=full",
                "--errors-for-leak-kinds=definite,indirect",
                "--show-leak-kinds=definite,indirect",
                "--exit-on-first-error=yes",
                "--error-exitcode=99", /*seashell shouldn't return that*/
                "--track-fds=bad", /*this is awesome - bugged with forkpty tho*/
                "--modify-fds=high",
                /* this is bugged with sigsuspend. See bugzilla#526386 */
                "--enable-debuginfod=no",
                NULL
        };

        for (char **arg = val_cmd; memcheck && *arg != NULL; ++arg)
            linc_hds_append(*linc_hda_push(out, nullptr), *arg);

        if (snprintf(lfd_arg, ARG_MAX, "--log-fd=%d", test->val_p[1]) < 0)
            xtest_fatal("snprintf: %m");
        linc_hds_append(*linc_hda_push(out, nullptr), lfd_arg);
    }

    for (char **arg = args; *arg != NULL; ++arg)
        linc_hds_append(*linc_hda_push(out, nullptr), *arg);

    if (pipe2(test->sh_p, O_NONBLOCK) == -1)
        xtest_fatal("pipe2: %m");

    if (test->sh_p[1] < FD_START) {
        int newfd = fcntl(test->sh_p[1], F_DUPFD, test->sh_p[1] + FD_START);
        if (newfd == -1)
            xtest_fatal("fcntl: %m");

        xclose(test->sh_p[1]);
        test->sh_p[1] = newfd;
    }

    if (snprintf(lfd_arg, ARG_MAX, "--log-fd=%d", test->sh_p[1]) < 0)
        xtest_fatal("snprintf: %m");
    linc_hds_append(*linc_hda_push(out, nullptr), lfd_arg);

    linc_hds_append(*linc_hda_push(out, nullptr), "-C");

    linc_string ulimit_arg = LINC_STRING_INIT;
    linc_string_appendf(&ulimit_arg, (memcheck)
        ? "ulimit -S -t 10; ulimit -H -t 10"
        : "ulimit -S -t 5; ulimit -H -t 5"
    );

    linc_hds_append(*linc_hda_push(out, nullptr), ulimit_arg.cstr);
    linc_hda_push(out, nullptr);

    linc_string_free(&ulimit_arg);
    return out;
}

double test_get_time(void) {
    if (clock_gettime(CLOCK_MONOTONIC, &tend) == -1)
        xtest_fatal("clock_gettime");

    return (tend.tv_sec - tstart.tv_sec) +
           (tend.tv_nsec - tstart.tv_nsec) / 1e9;
}

static void test_shutdown_prgm(void) {
    /* so the shell can write any final data to the mfd before
    *  exiting. If we don't sleep the transcript might be cut off.
    *  Also if the shell sends a dsr request allow the request to
    *  be passed to vterm so seashell doesn't fail becuase it did
    *  not receive the request. */

    test_log("TEST", "Sending SIGHUP to shell");

    if (kill(test->cpid, SIGHUP) == -1)
        xtest_fatal("kill: %m");

    int rv, stat, i;

    for (i = 0; i < 100; ++i) {
        if ((rv = waitpid(test->cpid, &stat, WNOHANG)) == -1)
            xtest_fatal("waitpid: %m");

        if (rv != 0)
            break;

        test_pump_ms(1);
    }

    if (i == 100) {
        da_pstat pstats;
        child_pstat(test->cpid, &pstats);

        for (size_t i = 0; i < pstats.size; ++i) {
            kill(pstats.data[i].pid, SIGHUP);
            kill(pstats.data[i].pid, SIGCONT);
        }

        linc_array_free(&pstats);

        test_log("TEST", "No exit; Sending SIGKILL");

        if (kill(test->cpid, SIGKILL) == -1)
            xtest_fatal("kill: %m");

        if (waitpid(test->cpid, &stat, 0) == -1)
            xtest_fatal("waitpid: %m");

        Unity.CurrentTestFailed = true;
        test_push_err("waitpid timed out");
    }

    test_pump_ms(0);

    if (WIFEXITED(stat)) {
        int exit_status = WEXITSTATUS(stat);
        if (exit_status == 199) {
            Unity.CurrentTestFailed = true;
            linc_string_clear(&test->fail_msg);
            test_push_err("failed to exec test program");
            test->fail_exec = true;
        }

        linc_string_appendf(&test->exit_msg, "Exited with status %d",
                exit_status);
    } else if (WIFSIGNALED(stat)) {
        int term_sig = WTERMSIG(stat);
        if (term_sig != SIGHUP) {
            Unity.CurrentTestFailed = true;
            test_push_err("Unexpected termination: %d (%s)",
                    term_sig, strsignal(term_sig));
        }

        linc_string_appendf(&test->exit_msg, "Terminated by signal %d (%s)",
                term_sig, strsignal(term_sig));
    } else {
        xtest_fatal("Unexpected wstat");
    }

    if ((WIFEXITED(stat) && WEXITSTATUS(stat) == 99) || test->val_data.len > 0) {
        test->val_err = true;
        ++ptyh.val_errs;
        test_push_err("valgrind error(s)");
    }

    add_lines(&test->shlog_lines, test->shell_data.cstr);
    add_lines(&test->val_lines, test->val_data.cstr);

    for (size_t i = 0; i < test->shlog_lines.size; ++i) {
        char *line = test->shlog_lines.data[i].cstr;
        if (strncmp("ERROR", line, 5) == 0 ||
            strncmp("WARN", line, 4) == 0) {
            Unity.CurrentTestFailed = true;
            test_push_err("suspicious shell log");
        }
    }

    test->test_ok = (Unity.CurrentTestFailed == false);

    if (!test->test_ok)
        ++ptyh.fails;

    if (clock_gettime(CLOCK_MONOTONIC, &tend) == -1)
        xtest_fatal("clock_gettime");

    test->duration = test_get_time();
}

void test_push_err(const char *fmt, ...) {
    char *msg;
    va_list va;

    va_start(va, fmt);
    if (vasprintf(&msg, fmt, va) == -1)
        xtest_fatal("vasprintf");
    va_end(va);

    if (test->fail_msg.len > 0)
        linc_string_append(&test->fail_msg, " && ");

    linc_string_append(&test->fail_msg, msg);
    free(msg);
}

void test_log(const char *header, const char *fmt, ...) {
    va_list va;
    char *str;

    double time = test_get_time();

    va_start(va, fmt);
    vasprintf(&str, fmt, va);
    va_end(va);

    if (!str)
        return;

    for (char *tok = strtok(str, "\n"); tok; tok = strtok(nullptr, "\n"))
        fprintf(ptyh.log_file, "%f %-6s: %s\n", time, header, tok);

    free(str);
}

void test_setup_imp(char **argv) {
    assert(argv);

    test = linc_array_push(&ptyh.tests);
    *test = (pty_test){ .alloc = arena_create() };

    struct winsize ws = { .ws_row = TERM_DEF_ROWS, .ws_col = TERM_DEF_COLS };

    test->argv = create_exec_argv(argv);
    test->cpid = forkpty(&test->mfd, NULL, NULL, &ws);
    if (test->cpid == -1)
        xtest_fatal("forkpty");

    if (test->cpid == 0) {
        xclose(test->sh_p[0]);
        xclose(test->val_p[0]);

        /* Sometimes 'Xmake r' leaves behind descriptors */
        for (size_t i = 3; i < FD_START; ++i)
            close(i);

        /* Also Xmake changes SIGPIPE disposition... */
        struct sigaction sa = { .sa_handler = SIG_DFL };
        xsigemptyset(&sa.sa_mask);
        xsigaction(SIGPIPE, &sa, nullptr);

        execvp(test->argv[0], test->argv);
        fprintf(stderr, "test_setup: execvp: %m\n");
        fflush(stderr);
        _exit(199);
    }

    if (ioctl(test->mfd, FIONBIO, &(int){1}) == -1)
        xtest_fatal("ioctl");

    test->vt = vt_new_vterm(&test->mfd, ws.ws_row, ws.ws_col);
    test->test_file = strdup(Unity.TestFile);

    test->pty_out_data = LINC_STRING_INIT;
    test->pty_in_data = LINC_STRING_INIT;
    test->shell_data = LINC_STRING_INIT;
    test->val_data = LINC_STRING_INIT;

    test->fail_msg = LINC_STRING_INIT;
    test->exit_msg = LINC_STRING_INIT;
    test->diff_msg = LINC_STRING_INIT;

    if (sscanf(Unity.CurrentTestName, "%*[^,], %255[^)]", test->name) != 1)
        xtest_fatal("sscanf: %m");

    test_open_log_files();
    fprintf(ptyh.log_file, "%lf %s -- %s\n", 0.0, test->name, ptyh.cmd_str);

    if (clock_gettime(CLOCK_MONOTONIC, &tstart) == -1)
        xtest_fatal("clock_gettime");

    if (!verify_term(LN(PROMPT), 0, PROMPT_LEN, false)) {
        test_log("ASSERT", "%s", assert_fail_msg(false));
        PTY_TEST_FAIL("ASSERT", "initial prompt assertion timed out");
    }

    vt_take_snap();
}

void test_teardown(void) {
    test_shutdown_prgm();

    test_write(
        "===%s===\n"
        "Test took %lf seconds\n"
        "Seashell %s",
        test->name,
        test->duration,
        test->exit_msg.cstr
    );

    linc_string arg_line = LINC_STRING_INIT;

    for (char **arg = test->argv; *arg != nullptr; ++arg)
        linc_string_appendf(&arg_line, "%s ", *arg);

    test_write("%s", arg_line.cstr);

    if (!test->test_ok || test->val_err) {
        print_test_fail();

        if (!test->fail_exec && test->diff_snaps) {
            get_diff_msg();
            test_write("===DIFF===");
            test_write("%s", test->diff_msg.cstr);
        }

        vt_snap *snap = vt_take_snap();

    fprintf(ptyh.log_snap, "TTY[rows=%d,cols=%d], CURSOR[row=%d,col=%d]\n",
            TERM_DEF_ROWS, TERM_DEF_COLS, snap->crow, snap->ccol);

        for (size_t i = 0; i < snap->lines.size; ++i) {
            int n = strlen(snap->lines.data[i]);

            while (n > 0 && snap->lines.data[i][n - 1] == ' ')
                --n;

            if (n == 0)
                continue;

            fprintf(ptyh.log_snap, "%.*s\n", (int)n, snap->lines.data[i]);
        }
    } else if (verbose) {
        print_test_pass();
    }

    convert_special_chars(&test->pty_out_data);
    convert_special_chars(&test->pty_in_data);

    fprintf(ptyh.log_raw_out, "%s\n", test->pty_out_data.cstr);
    fprintf(ptyh.log_raw_in, "%s\n", test->pty_in_data.cstr);

    test_log("EXIT", "%s", test->exit_msg.cstr);
    test_log("TEST", "Assertions %s%s%s",
        (test->test_ok) ? "PASS" : "FAIL",
        (test->val_err) ? " && " : "",
        (test->val_err) ? "Valgrind errors" : "");

    vterm_free(test->vt.vp);
    linc_string_free(&arg_line);

    xclose(test->sh_p[0]);
    xclose(test->sh_p[1]);
    xclose(test->val_p[0]);
    xclose(test->val_p[1]);
    xclose(test->mfd);

    arena_destroy(test->alloc);
}
