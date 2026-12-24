#include <assert.h>
#include <signal.h>
#include <unistd.h>

#include "linc/array.h"
#include "t_assert.h"
#include "t_harness.h"
#include "t_pview.h"
#include "t_utils.h"

char *assert_fail_msg(bool hl) {
    linc_string out = LINC_STRING_INIT;
    out.allo = (linc_allo){
        .alloc = arena_alloc,
        .free = arena_free,
        .ctx = test->alloc,
    };

    bool curs_dirty;
    da_int dirty_lines = vt_ch_dirty(&test->vt_exp, &test->vt_act,
            &curs_dirty, hl);

    if (curs_dirty) {
        linc_string_appendf(&out, "cursor");

        if (dirty_lines.size > 0)
            linc_string_appendf(&out, " && ");
    }

    if (dirty_lines.size > 0)
        linc_string_appendf(&out, "screen dirty:\n");

    if (curs_dirty)
        linc_string_appendf(&out,
            "expected cursor [%d,%d] actual cursor [%d,%d]\n",
                test->vt_exp.crow, test->vt_exp.ccol,
                test->vt_act.crow, test->vt_act.ccol);

    if (dirty_lines.size > 0) {
        for (size_t i = 0; i < dirty_lines.size; ++i) {
            int ind = dirty_lines.data[i];
            char *exp = test->vt_exp.lines.data[ind];
            char *act = test->vt_act.lines.data[ind];

            size_t n = strlen(act);
            while (n > 0 && act[n - 1] == '`')
                --n;

            linc_string_appendf(&out, "  %d -%s\n", ind, exp);
            linc_string_appendf(&out, "  %d +%.*s\n", ind, (int)n, act);
        }
    }

    linc_array_free(&dirty_lines);
    return out.cstr;
}

char *job_jid_str(int jid, bool no_jid, char *status) {
    char *out = arena_alloc(BUFSIZ, test->alloc);
    ssize_t len = 0;

    ssize_t n = snprintf(out, BUFSIZ, "[%d] ", jid);
    if (n <= 0)
        xtest_fatal("snprintf(): io error");

    len += n;

    if (no_jid) {
        memset(out, ' ', len);
        out[len] = '\0';
    }

    if (status) {
        n = snprintf(&out[len], BUFSIZ - len, "%s", status);
        if (n <= 0)
            xtest_fatal("snprintf(): io error");

        len += n;
    }

    if (len - 20 >= 0) {
        n = snprintf(&out[len], BUFSIZ - len, " ");
        if (n <= 0)
            xtest_fatal("snprintf(): io error");

        len += n;
    }

    return out;
}

char *job_status_str(int jid, int type, char *job, bool no_jid) {
    char *out = arena_alloc(BUFSIZ, test->alloc);

    if (type != JOB_STATUS_RUNNING)
        xtest_fatal("job_status_str(): unexpected type");

    char *jid_str = job_jid_str(jid, no_jid, "running");

    if (snprintf(out, BUFSIZ, "%-20s %s", jid_str, job) < 0)
        xtest_fatal("snprintf(): io error");

    return out;
}

char *job_exit_str(int jid, int exit_status, char *job, bool no_jid) {
    char *out = arena_alloc(BUFSIZ, test->alloc);

    char exit_buf[BUFSIZ];

    if (exit_status) {
        if (snprintf(exit_buf, BUFSIZ, "exit %d", exit_status) < 0)
            xtest_fatal("snprintf(): io error");
    } else {
        if (snprintf(exit_buf, BUFSIZ, "done") < 0)
            xtest_fatal("snprintf(): io error");
    }

    char *jid_str = job_jid_str(jid, no_jid, exit_buf);

    if (snprintf(out, BUFSIZ, "%-20s %s", jid_str, job) < 0)
        xtest_fatal("snprintf(): io error");

    return out;
}

char *job_sig_str(int jid, int signo, char *job, bool no_jid) {
    char *out = arena_alloc(BUFSIZ, test->alloc);
    char *jid_str = job_jid_str(jid, no_jid, strsignal(signo));

    if (snprintf(out, BUFSIZ, "%-20s %s", jid_str, job) < 0)
        xtest_fatal("snprintf(): io error");

    return out;
}

bool verify_bytes(const char *str) {
    int tfd = start_timerfd(100);
    size_t start = test->pty_out_data.len;

    while (test_poll(tfd) != -1) {
        if (start >= test->pty_out_data.len)
            continue;

        for (size_t i = start; i < test->pty_out_data.len; ++i) {
            if (strstr(&test->pty_out_data.cstr[i], str)) {
                if (close(tfd) == -1)
                    xtest_fatal("close: %m");
                return true;
            }
        }
    }

    if (close(tfd) == -1)
        xtest_fatal("close: %m");

    return false;
}

bool verify_kill(int sig, const char *name) {
    da_pstat pstats;

    for (size_t i = 0; i < 100; ++i) {
        if (child_pstat(test->cpid, &pstats) == -1)
            xtest_fatal("child_pstat");

        for (size_t y = 0; y < pstats.size; ++y) {
            if (strcmp(pstats.data[y].name, name) == 0) {
                if (test->cpid == pstats.data[y].pid)
                    xtest_fatal("kill_child: trying to kill seashell");

                if (kill(pstats.data[y].pid, sig) == -1)
                    xtest_fatal("kill: %m");

                linc_array_free(&pstats);
                return true;
            }
        }

        test_pump_ms(1);
    }

    linc_array_free(&pstats);
    return false;
}

bool verify_pstate(const char *name, const char *state) {
    da_pstat pstats;
    bool state_good = false;
    char pstate[4096];

    for (size_t i = 0; i < 100; ++i) {
        child_pstat(test->cpid, &pstats);

        for (size_t y = 0; y < pstats.size; ++y) {
            if (strcmp(name, pstats.data[y].name) == 0) {
                strncpy(pstate, pstats.data[y].state, sizeof(pstate));

                if (strncmp(state, pstate, 1) == 0) {
                    state_good = true;
                    linc_array_free(&pstats);
                    break;
                }
            }
        }

        linc_array_free(&pstats);

        if (state_good)
            break;

        test_pump_ms(1);
    }

    return state_good;
}

bool verify_termios(struct termios exp) {
    struct termios tio;

    for (int i = 0; i < 100; ++i) {
        if (tcgetattr(test->mfd, &tio) == -1)
            xtest_fatal("tcgetattr: %m");
        if (memcmp(exp.c_cc, tio.c_cc, sizeof(tio.c_cc))            == 0 &&
            memcmp(&exp.c_iflag, &tio.c_iflag, sizeof(tio.c_iflag)) == 0 &&
            memcmp(&exp.c_oflag, &tio.c_oflag, sizeof(tio.c_oflag)) == 0 &&
            memcmp(&exp.c_cflag, &tio.c_cflag, sizeof(tio.c_cflag)) == 0 &&
            memcmp(&exp.c_lflag, &tio.c_lflag, sizeof(tio.c_lflag)) == 0)
            return true;

        test_pump_ms(1);
    }

    return false;
}

bool verify_term(char **lines, int crow, int ccol, bool attr) {
    assert(crow >= 0 && ccol >= 0);
    assert(crow < test->vt.rows && ccol < test->vt.cols);

    vt_lines_to_snap(lines, &test->vt_exp, crow, ccol, false);

    if (vt_snap_cmp(&test->vt_exp, attr)) {
        vt_free_snap(&test->vt_exp);
        return true;
    }

    int tfd = start_timerfd(100);

    while (test_poll(tfd) != -1) {
        bool same = vt_snap_cmp(&test->vt_exp, attr);

        if (same) {
            vt_free_snap(&test->vt_exp);

            if (close(tfd) == -1)
                xtest_fatal("close: %m");

            return true;
        }
    }

    test->vt_act = vt_get_snap();
    vt_lines_to_snap(lines, &test->vt_exp_render, crow, ccol, true);
    test->diff_snaps = true;

    if (close(tfd) == -1)
        xtest_fatal("close: %m");

    return false;
}
