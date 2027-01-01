#include <assert.h>
#include <sys/timerfd.h>
#include <sys/poll.h>
#include <unistd.h>
#include <pty.h>
#include <sys/wait.h>

#include "t_harness.h" // IWYU pragma: keep
#include "t_fixture.h"
#include "unity_fixture.h"
#include "t_assert.h"

TEST_GROUP(shell);

/************ Fixture ************/

TEST_SETUP(shell) {
    test_setup("./sea", "--clean");
}

TEST_TEAR_DOWN(shell) {
    test_teardown();
}

/************ Tests ************/

/* Must ensure that the program is in the foreground group
 * before writing to the pty, else the bytes will be interpreted
 * by seashells termios settings. */

// NOLINTBEGIN(bugprone-suspicious-missing-comma)

TEST(shell, prompt_after_reclaim_tty) {
    vt_send_str("/bin/echo x\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "/bin/echo x",
        "x",
        PROMPT
    );
}

TEST(shell, prompt_after_launch_bg_cmd) {
    vt_send_str("sleep 100 &\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "sleep 100 &",
        JOB_START(1),
        PROMPT
    );
}

TEST(shell, prompt_after_bg_job_done) {
    vt_send_str("sleep 100 &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "sleep 100 &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("x");
    assert_term(0, PROMPT_LEN + 1,
        PROMPT "x"
    );

    assert_kill(SIGTERM, "sleep");

    assert_term(2, PROMPT_LEN + 1,
        PROMPT "x",
        JOB_TERM(1, "sleep 100"),
        PROMPT "x"
    );
}

TEST(shell, interupt_foreground_job) {
    vt_send_str("write_sleep\n");
    assert_term(2, 0,
        PROMPT "write_sleep",
        "x"
    );

    vt_send_ch('c', VTERM_MOD_CTRL);
    assert_term(3, PROMPT_LEN,
        PROMPT "write_sleep",
        "x",
        "^C%%",
        PROMPT
    );
}

TEST(shell, stop_fg_job) {
    vt_send_str("write_sleep\n");
    assert_term(2, 0,
        PROMPT "write_sleep",
        "x"
    );

    vt_send_ch('z', VTERM_MOD_CTRL);
    assert_term(4, PROMPT_LEN,
        PROMPT "write_sleep",
        "x",
        "^Z",
        JOB_TSTP(1, "write_sleep"),
        PROMPT
    );
}

TEST(shell, bg_jobs_pid_state) {
    vt_send_str("sleep 100 &\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "sleep 100 &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("sleep 100 &\n");
    assert_term(4, PROMPT_LEN,
        PROMPT "sleep 100 &",
        JOB_START(1),
        PROMPT "sleep 100 &",
        JOB_START(2),
        PROMPT
    );
}

TEST(shell, unknown_cmd) {
    vt_send_str("zoobar\n"); /* hopefully no-one ever makes this... */
    assert_term(2, PROMPT_LEN,
        PROMPT "zoobar",
        "sea: command not found: zoobar",
        PROMPT
    );
}

TEST(shell, pipeline) {
    /* wc outputs 3 because it includes the newline from grep */
    vt_send_str("/bin/echo hi | grep h | wc -c\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "/bin/echo hi | grep h | wc -c",
        "3",
        PROMPT
    );
}

TEST(shell, bg_job_done_with_fg_job) {

    /* launch 2 bg jobs to determine if the prompt was not printed.
     * If the prompt does not print between job exit messages it was
     * correctly skipped. */

    vt_send_str("sleep 100 &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "sleep 100 &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("write_sleep\n"); /* lose fgroup control */
    assert_term(2, 0,
        PROMPT "write_sleep",
        "x"
    );

    assert_kill(SIGTERM, "sleep");

    assert_term(3, 0,
        PROMPT "write_sleep",
        "x",
        JOB_TERM(1, "sleep 100")
    );
}

TEST(shell, pipeline_of_builtins_does_not_duplicate_prompt) {

    /* Regression: after adding display_prompt() to try_run_builtin()
     * and neglecting to confirm if we are in the fg, and not calling
     * from a subshell, the prompt was duplicated. */

    vt_send_str("jobs | cd .\n");
    assert_term(1, PROMPT_LEN,
        PROMPT "jobs | cd .",
        PROMPT
    );
}

TEST(shell, simple_andor) {
    vt_send_str("true && /bin/echo bar\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "true && /bin/echo bar",
        "bar",
        PROMPT
    );
}

TEST(shell, simple_bg_andor) {
    vt_send_str("true && echo x >/tmp/shtest &\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "true && echo x >/tmp/shtest &",
        JOB_START(1),
        PROMPT,
        JOB_DONE(1, "(true && echo x >/tmp/shtest &)"),
        PROMPT
    );

    vt_send_str("cat /tmp/shtest\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "cat /tmp/shtest",
        "x",
        PROMPT
    );
}

TEST(shell, and_if_logic) {
    vt_send_str("true && /bin/echo x\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "true && /bin/echo x",
        "x",
        PROMPT
    );

    vt_send_str("false && /bin/echo x\n");
    assert_term(1, PROMPT_LEN,
        PROMPT "false && /bin/echo x",
        PROMPT
    );
}

TEST(shell, or_if_logic) {
    vt_send_str("false || /bin/echo y\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "false || /bin/echo y",
        "y",
        PROMPT
    );

    vt_send_str("true || /bin/echo y\n");
    assert_term(1, PROMPT_LEN,
        PROMPT "true || /bin/echo y",
        PROMPT
    );
}

TEST(shell, and_if_logic_bg) {
    vt_send_str("true && echo x >/tmp/shtest &\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "true && echo x >/tmp/shtest &",
        JOB_START(1),
        PROMPT,
        JOB_DONE(1, "(true && echo x >/tmp/shtest &)"),
        PROMPT
    );

    vt_send_str("false && echo x >>/tmp/shtest &\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "false && echo x >>/tmp/shtest &",
        JOB_START(1),
        PROMPT,
        JOB_FAIL(1, "(false && echo x >>/tmp/shtest &)"),
        PROMPT
    );

    vt_send_str("cat /tmp/shtest\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "cat /tmp/shtest",
        "x",
        PROMPT
    );
}

TEST(shell, or_if_logic_bg) {
    vt_send_str("false || echo x >/tmp/shtest &\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "false || echo x >/tmp/shtest &",
        JOB_START(1),
        PROMPT,
        JOB_DONE(1, "(false || echo x >/tmp/shtest &)"),
        PROMPT
    );

    vt_send_str("true || echo x >>/tmp/shtest &\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "true || echo x >>/tmp/shtest &",
        JOB_START(1),
        PROMPT,
        JOB_DONE(1, "(true || echo x >>/tmp/shtest &)"),
        PROMPT
    );

    vt_send_str("cat /tmp/shtest\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "cat /tmp/shtest",
        "x",
        PROMPT
    );
}

TEST(shell, and_or_chain_with_builtins) {
    vt_send_str("echo x && echo y\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "echo x && echo y",
        "x",
        "y",
        PROMPT
    );
}

TEST(shell, prompt_after_launch_fg_builtin) {
    vt_send_str("cd .\n");
    assert_term(1, PROMPT_LEN,
        PROMPT "cd .",
        PROMPT
    );
}

TEST(shell, jobs_builtin) {
    vt_send_str("jobs\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "jobs",
        PROMPT
    );

    vt_send_str("sleep 100 &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "sleep 100 &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("jobs\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "jobs",
        JOB_RUNNING(1, "sleep 100"),
        PROMPT
    );
}

TEST(shell, builtin_and_or_logic) {
    vt_send_str("cd /non-existant || echo ?\n");
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "cd /non-existant || echo ?",
        "cd: No such file or directory",
        "?",
        PROMPT
    );

    vt_send_str("cd /non-existant && echo ?\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "cd /non-existant && echo ?",
        "cd: No such file or directory",
        PROMPT
    );
}

TEST(shell, kill_builtin_works_on_bg_jobs) {
    vt_send_str("sleep 100 &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "sleep 100 &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("jobs\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "jobs",
        JOB_RUNNING(1, "sleep 100"),
        PROMPT
    );

    vt_send_str("kill %1\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "kill %%1",
        JOB_TERM(1, "sleep 100"),
        PROMPT
    );

    vt_send_str("jobs\n");
    assert_term(1, PROMPT_LEN,
        PROMPT "jobs",
        PROMPT
    );
}

TEST(shell, bg_on_stopped_job_resumes_it) {
    vt_send_str("sleep 100 &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "sleep 100 &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("kill -STOP %1\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "kill -STOP %%1",
        JOB_STOP(1, "sleep 100"),
        PROMPT
    );

    vt_send_str("bg %1\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "bg %%1",
        JOB_RUNNING(1, "sleep 100"),
        PROMPT
    );
}

TEST(shell, kill_multiple_proc_job) {
    vt_send_str("sleep 100 | sleep 100 | sleep 100 &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "sleep 100 | sleep 100 | sleep 100 &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("kill %1\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "kill %%1",
        JOB_TERM(1, "sleep 100 | sleep 100 | sleep 100"),
        PROMPT
    );
}

TEST(shell, sigint_on_non_final_proc_prints_newline) {
    vt_send_str("self_kill -INT | self_kill -TERM\n");
    assert_term(4, PROMPT_LEN,
        PROMPT "self_kill -INT | self_kill -TERM",
        "",
        JOB_INT(1, "self_kill -INT |"),
        JOB_TERM(1, "self_kill -TERM", true),
        PROMPT
    );
}

TEST(shell, sigint_on_final_proc) {
    vt_send_str("self_kill -INT\n");
    assert_term(1, PROMPT_LEN,
        PROMPT "self_kill -INT",
        PROMPT
    );
}

TEST(shell, fg_process_signaled) {
    vt_send_str("self_kill -TERM\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "self_kill -TERM",
        JOB_TERM(1, "self_kill -TERM"),
        PROMPT
    );
}

TEST(shell, fg_process_stopped) {
    vt_send_str("self_kill -STOP\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "self_kill -STOP",
        JOB_STOP(1, "self_kill -STOP"),
        PROMPT
    );
}

TEST(shell, fg_process_stopped_interactively) {
    vt_send_str("self_kill -TSTP\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "self_kill -TSTP",
        "",
        JOB_TSTP(1, "self_kill -TSTP"),
        PROMPT
    );
}

TEST(shell, send_sigint_to_process_that_catches_it) {
    vt_send_str("sleep 100 | write_sleep\n");
    assert_term(2, 0,
        PROMPT "sleep 100 | write_sleep",
        "x"
    );

    vt_send_ch('c', VTERM_MOD_CTRL);
    assert_term(3, PROMPT_LEN,
        PROMPT "sleep 100 | write_sleep",
        "x",
        "^C%s",
        PROMPT
    );
}

TEST(shell, stopped_process_then_kill_builtin) {
    vt_send_str("self_kill -STOP | sleep 100 &\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "self_kill -STOP | sleep 100 &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("x");
    assert_term(2, PROMPT_LEN + 1,
        PROMPT "self_kill -STOP | sleep 100 &",
        JOB_START(1),
        PROMPT "x"
    );

    vt_send_str("\b");
    assert_pstate("self_kill", PSTATE_STOPPED);

    vt_send_str("kill %1\n");
    assert_term(5, PROMPT_LEN,
        PROMPT "self_kill -STOP | sleep 100 &",
        JOB_START(1),
        PROMPT "kill %%1",
        JOB_STOP(1, "self_kill -STOP |"),
        JOB_TERM(1, "sleep 100", true),
        PROMPT
    );
}

TEST(shell, stop_pline_with_plines_left) {
    vt_send_str("sleep 100 || true &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "sleep 100 || true &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("kill -STOP %1\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "kill -STOP %%1",
        JOB_STOP(1, "(sleep 100 || true &)"),
        PROMPT
    );

    vt_send_str("kill -CONT %1\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "kill -CONT %%1",
        JOB_RUNNING(1, "(sleep 100 || true &)"),
        PROMPT
    );

    vt_send_str("kill %1\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "kill %%1",
        JOB_TERM(1, "(sleep 100 || true &)"),
        PROMPT
    );
}

TEST(shell, cancel_andor_with_interupt) {
    vt_send_str("interrupt_me && echo x\n");
    assert_term(1, 1,
        PROMPT "interrupt_me && echo x",
        "x"
    );

    vt_send_ch('c', VTERM_MOD_CTRL);
    assert_term(2, PROMPT_LEN,
        PROMPT "interrupt_me && echo x",
        "x^C%s",
        PROMPT
    );
}

TEST(shell, cancel_andor_with_signal) {
    vt_send_str("self_kill -TERM || echo x\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "self_kill -TERM || echo x",
        JOB_TERM(1, "self_kill -TERM"),
        "x",
        PROMPT
    );
}

TEST(shell, job_id_creation_after_unordered) {
    vt_send_str("sleep 100 &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "sleep 100 &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("yes >/dev/null &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "yes >/dev/null &",
        JOB_START(2),
        PROMPT
    );

    assert_kill(SIGTERM, "sleep");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "",
        JOB_TERM(1, "sleep 100"),
        PROMPT
    );

    vt_send_str("sleep 100 &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "sleep 100 &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("sleep 100 &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "sleep 100 &",
        JOB_START(3),
        PROMPT
    );
}

TEST(shell, set_builtin_affects_plines_in_andor) {
    vt_send_str("set FOO x && echo $FOO && set FOO y && echo $FOO\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "set FOO x && echo $FOO && set FOO y && echo $FOO",
        "x",
        "y",
        PROMPT
    );
}

TEST(shell, async_andor_message) {
    vt_send_str("self_kill -TERM || true && false &\n");
    assert_term(4, PROMPT_LEN,
        PROMPT "self_kill -TERM || true && false &",
        JOB_START(1),
        PROMPT "",
        JOB_FAIL(1, "(self_kill -TERM || true && false &)"),
        PROMPT
    );
}

TEST(shell, async_andor_stop_message_all_plines_execed) {
    vt_send_str("true && sleep 100 &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "true && sleep 100 &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("kill -STOP %1\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "kill -STOP %%1",
        JOB_STOP(1, "(true && sleep 100 &)"),
        PROMPT
    );

    vt_send_str("kill -CONT %1\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "kill -CONT %%1",
        JOB_RUNNING(1, "(true && sleep 100 &)"),
        PROMPT
    );

    vt_send_str("kill %1\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "kill %%1",
        JOB_TERM(1, "(true && sleep 100 &)"),
        PROMPT
    );
}

TEST(shell, async_andor_stop_message_unexeced_plines) {
    vt_send_str("true && sleep 100 && false &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "true && sleep 100 && false &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("kill -STOP %1\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "kill -STOP %%1",
        JOB_STOP(1, "(true && sleep 100 && false &)"),
        PROMPT
    );

    vt_send_str("kill -CONT %1\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "kill -CONT %%1",
        JOB_RUNNING(1, "(true && sleep 100 && false &)"),
        PROMPT
    );

    vt_send_str("kill %1\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "kill %%1",
        JOB_TERM(1, "(true && sleep 100 && false &)"),
        PROMPT
    );
}

TEST(shell, async_andor_with_builtin) {
    vt_send_str("true && cd . && true &\n");
    assert_term(4, PROMPT_LEN,
        PROMPT "true && cd . && true &",
        JOB_START(1),
        PROMPT "",
        JOB_DONE(1, "(true && cd . && true &)"),
        PROMPT
    );
}

TEST(shell, async_andor_with_multi_cmd_pline) {
    vt_send_str("true | false || true | false &\n");
    assert_term(4, PROMPT_LEN,
        PROMPT "true | false || true | false &",
        JOB_START(1),
        PROMPT "",
        JOB_FAIL(1, "(true | false || true | false &)"),
        PROMPT
    );
}

TEST(shell, async_andor_message_after_skipped_commands) {
    vt_send_str("false && true || false &\n");
    assert_term(4, PROMPT_LEN,
        PROMPT "false && true || false &",
        JOB_START(1),
        PROMPT "",
        JOB_FAIL(1, "(false && true || false &)"),
        PROMPT
    );
}

TEST(shell, async_andor_with_builtin_in_subshell) {
    vt_send_str("set FOO baz; set FOO bar && echo $FOO > /tmp/shtest &\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "set FOO baz; set FOO bar && echo $FOO > /tmp/shtest &",
        JOB_START(1),
        PROMPT "",
        JOB_DONE(1, "(set FOO bar && echo $FOO > /tmp/shtest &)"),
        PROMPT
    );

    vt_send_str("cat /tmp/shtest; echo $FOO\n");
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "cat /tmp/shtest; echo $FOO",
        "bar",
        "baz",
        PROMPT
    );
}

TEST(shell, fg_resumed_job_stopped_again) {
    vt_send_str("sleep 100 &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "sleep 100 &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("kill -STOP %1\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "kill -STOP %%1",
        JOB_STOP(1, "sleep 100"),
        PROMPT
    );

    vt_send_str("fg %1 || echo x\n");
    assert_term(2, 0,
        PROMPT "fg %%1 || echo x",
        JOB_RUNNING(1, "sleep 100")
    );

    verify_pstate("sleep", PSTATE_SLEEPING);

    vt_send_ch('z', VTERM_MOD_CTRL);
    assert_term_clear(5, PROMPT_LEN,
        PROMPT "fg %%1 || echo x",
        JOB_RUNNING(1, "sleep 100"),
        "^Z",
        JOB_TSTP(1, "sleep 100"),
        "x",
        PROMPT
    );

    vt_send_str("kill -TERM %1\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "kill -TERM %%1",
        PROMPT
    );

    vt_send_str("fg %1\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "fg %%1",
        JOB_RUNNING(1, "sleep 100"),
        JOB_TERM(1, "sleep 100"),
        PROMPT
    );
}

TEST(shell, fg_builtin_part_of_job_plan) {
    vt_send_str("sleep 100 &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "sleep 100 &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("kill -STOP %1\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "kill -STOP %%1",
        JOB_STOP(1, "sleep 100"),
        PROMPT
    );

    vt_send_str("echo x && fg %1 || echo x\n");
    assert_term(3, 0,
        PROMPT "echo x && fg %%1 || echo x",
        "x",
        JOB_RUNNING(1, "sleep 100")
    );

    verify_pstate("sleep", PSTATE_SLEEPING);

    vt_send_ch('c', VTERM_MOD_CTRL);
    assert_term(4, PROMPT_LEN,
        PROMPT "echo x && fg %%1 || echo x",
        "x",
        JOB_RUNNING(1, "sleep 100"),
        "^C%s",
        PROMPT
    );
}

TEST(shell, fg_bg_kill_regression) {
    vt_send_str("sleep 100 &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "sleep 100 &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("kill -STOP %1\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "kill -STOP %%1",
        JOB_STOP(1, "sleep 100"),
        PROMPT
    );

    vt_send_str("fg %1\n");
    assert_term(2, 0,
        PROMPT "fg %%1",
        JOB_RUNNING(1, "sleep 100")
    );

    assert_pstate("sleep", PSTATE_SLEEPING);

    vt_send_ch('c', VTERM_MOD_CTRL);
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "fg %%1",
        JOB_RUNNING(1, "sleep 100"),
        "^C%s",
        PROMPT
    );

    vt_send_str("sleep 100 &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "sleep 100 &",
        JOB_START(1),
        PROMPT
    );

    assert_pstate("sleep", PSTATE_SLEEPING);

    vt_send_str("true && kill %1\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "true && kill %%1",
        JOB_TERM(1, "sleep 100"),
        PROMPT
    );
}

TEST(shell, multiple_fg_builtins_in_andor) {
    vt_send_str("sleep 100 &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "sleep 100 &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("kill -STOP %1\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "kill -STOP %%1",
        JOB_STOP(1, "sleep 100"),
        PROMPT
    );

    vt_send_str("cat &\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "cat &",
        JOB_START(2),
        PROMPT "",
        JOB_TTIN(2, "cat"),
        PROMPT
    );

    vt_send_str("fg %1 || fg %2 || echo x\n");
    assert_term(2, 0,
        PROMPT "fg %%1 || fg %%2 || echo x",
        JOB_RUNNING(1, "sleep 100")
    );

    assert_kill(SIGTERM, "sleep");
    assert_pstate("cat", PSTATE_SLEEPING);

    vt_send_ch('c', VTERM_MOD_CTRL);
    assert_term(5, PROMPT_LEN,
        PROMPT "fg %%1 || fg %%2 || echo x",
        JOB_RUNNING(1, "sleep 100"),
        JOB_TERM(1, "sleep 100"),
        JOB_RUNNING(2, "cat"),
        "^C%s",
        PROMPT
    );
}

TEST(shell, main_shell_andor_interactive_stop) {
    vt_send_str("sleep 100 || echo x\n");
    assert_term(1, 0,
        PROMPT "sleep 100 || echo x"
    );

    assert_pstate("sleep", PSTATE_SLEEPING);

    vt_send_ch('z', VTERM_MOD_CTRL);
    assert_term(4, PROMPT_LEN,
        PROMPT "sleep 100 || echo x",
        "^Z",
        JOB_TSTP(1, "sleep 100"),
        "x",
        PROMPT
    );
}

TEST(shell, multiple_nested_subshells) {
    vt_send_str("(((echo x)))\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "(((echo x)))",
        "x",
        PROMPT
    );
}

TEST(shell, pipeline_captures_all_subshell_output) {
    vt_send_str("(echo x && echo y) | cat\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "(echo x && echo y) | cat",
        "x",
        "y",
        PROMPT
    );
}

TEST(shell, builtins_affect_subshell_only) {
    vt_send_str("(cd /tmp && pwd)\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "(cd /tmp && pwd)",
        "/tmp",
        PROMPT
    );
}

TEST(shell, setting_stdin_for_a_subshell) {
    vt_send_str("echo foo >/tmp/bar\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "echo foo >/tmp/bar",
        PROMPT
    );

    vt_send_str("(cat) </tmp/bar\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "(cat) </tmp/bar",
        "foo",
        PROMPT
    );
}

TEST(shell, background_subshell_should_exit_immediately) {
    vt_send_str("(sleep 100 &)\n");
    assert_term(1, PROMPT_LEN,
        PROMPT "(sleep 100 &)",
        PROMPT
    );
}

TEST(shell, subshell_background_single_pipeline) {
    vt_send_str("(sleep 100 &)\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "(sleep 100 &)",
        PROMPT
    );

    vt_send_str("(sleep 100) &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "(sleep 100) &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("(sleep 100 &) &\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "(sleep 100 &) &",
        JOB_START(2),
        PROMPT "",
        JOB_DONE(2, "(sleep 100 &)"),
        PROMPT
    );

    vt_send_str("jobs\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "jobs",
        JOB_RUNNING(1, "(sleep 100)"),
        PROMPT
    );
}

TEST(shell, subshell_background_andif_chain) {
    vt_send_str("(true && sleep 100 &)\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "(true && sleep 100 &)",
        PROMPT
    );

    vt_send_str("(true && sleep 100) &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "(true && sleep 100) &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("(true && sleep 100 &) &\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "(true && sleep 100 &) &",
        JOB_START(2),
        PROMPT "",
        JOB_DONE(2, "(true && sleep 100 &)"),
        PROMPT
    );

    vt_send_str("jobs\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "jobs",
        JOB_RUNNING(1, "(true && sleep 100)"),
        PROMPT
    );
}

TEST(shell, redirect_out_on_io_number_zero) {
    vt_send_str("echo x 0>/tmp/seashell/test\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "echo x 0>/tmp/seashell/test",
        "x",
        PROMPT
    );

    vt_send_str("stat >/dev/null /tmp/seashell/test && echo found\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "stat >/dev/null /tmp/seashell/test && echo found",
        "found",
        PROMPT
    );
}

TEST(shell, duplicate_stdout_onto_stderr) {
    vt_send_str("echo x 2>/tmp/seashell/test 1>&2\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "echo x 2>/tmp/seashell/test 1>&2",
        PROMPT
    );

    vt_send_str("cat /tmp/seashell/test\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "cat /tmp/seashell/test",
        "x",
        PROMPT
    );
}

TEST(shell, duplicating_fd_in_subshell) {
    vt_send_str("(echo x 2>/tmp/seashell/test 1>&2)\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "(echo x 2>/tmp/seashell/test 1>&2)",
        PROMPT
    );

    vt_send_str("cat /tmp/seashell/test\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "cat /tmp/seashell/test",
        "x",
        PROMPT
    );
}

TEST(shell, jobs_after_duplicating_fd_in_subshell) {
    vt_send_str("(echo x 2>/dev/null 1>&2 && sleep 100) &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "(echo x 2>/dev/null 1>&2 && sleep 100) &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("jobs\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "jobs",
        JOB_RUNNING(1, "(echo x 2>/dev/null 1>&2 && sleep 100)",),
        PROMPT
    );
}

TEST(shell, job_control_message_with_redirect) {
    vt_send_str("echo x >/dev/null &\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "echo x >/dev/null &",
        JOB_START(1),
        PROMPT "",
        JOB_DONE(1, "echo x >/dev/null"),
        PROMPT
    );
}

TEST(shell, job_control_message_with_redirect_in_subshell) {
    vt_send_str("(echo x >/dev/null) &\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "(echo x >/dev/null) &",
        JOB_START(1),
        PROMPT "",
        JOB_DONE(1, "(echo x >/dev/null)"),
        PROMPT
    );
}

TEST(shell, job_control_message_with_complex_ast_in_subshell) {
    vt_send_str(" ( true|false &&   true 1>&  2  )&\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT " ( true|false &&   true 1>&  2  )&",
        JOB_START(1),
        PROMPT "",
        JOB_FAIL(1, "( true|false &&   true 1>&  2  )"),
        PROMPT
    );
}

TEST(shell, job_control_message_subshell_with_redirect) {
    vt_send_str("(true) > /dev/null &\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "(true) > /dev/null &",
        JOB_START(1),
        PROMPT "",
        JOB_DONE(1, "(true) > /dev/null"),
        PROMPT
    );
}

TEST(shell, job_control_message_subshell_with_append_redirection) {
    vt_send_str("true >> /dev/null &\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "true >> /dev/null &",
        JOB_START(1),
        PROMPT "",
        JOB_DONE(1, "true >> /dev/null"),
        PROMPT
    );
}

TEST(shell, main_shell_builtin_with_redirections) {
    vt_send_str("sleep 100 &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "sleep 100 &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("jobs >/tmp/jobs-out\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "jobs >/tmp/jobs-out",
        PROMPT
    );

    vt_send_str("cat /tmp/jobs-out\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "cat /tmp/jobs-out",
        JOB_RUNNING(1, "sleep 100"),
        PROMPT
    );
}

TEST(shell, main_shell_redirections_preserve_previous_fd_state) {
    vt_send_str("./sea -c 'cd /tmp >/tmp/foo && pwd' >/tmp/shtest\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "./sea -c 'cd /tmp >/tmp/foo && pwd' >/tmp/shtest",
        PROMPT
    );

    vt_send_str("cat /tmp/shtest\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "cat /tmp/shtest",
        "/tmp",
        PROMPT
    );
}

TEST(shell, main_shell_redirections_above_two_are_rejected) {
    vt_send_str("cd . 10>/tmp/file\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "cd . 10>/tmp/file",
        "sea: invalid main shell redirect fd number",
        PROMPT
    );

    vt_send_str("cat /tmp/file\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "cat /tmp/file",
        "cat: /tmp/file: No such file or directory",
        PROMPT
    );
}

TEST(shell, running_multi_chain_list) {
    vt_send_str("echo -n 'hello '; echo world!\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "echo -n 'hello '; echo world!",
        "hello world!",
        PROMPT
    );
}

TEST(shell, ending_ast_with_semicolon) {
    vt_send_str("echo foo; (echo bar;);\n");
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "echo foo; (echo bar;);",
        "foo",
        "bar",
        PROMPT
    );
}

TEST(shell, redirections_in_cmd_position) {
    vt_send_str(">/dev/null echo hello\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT ">/dev/null echo hello",
        PROMPT
    );
}

TEST(shell, simple_if_statement) {
    vt_send_str("if (false) { echo bad }; if (true) { echo good }\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "if (false) { echo bad }; if (true) { echo good }",
        "good",
        PROMPT
    );
}

TEST(shell, simple_while_statement) {
    char *str = PROMPT
        "set ind 1;"
        "while (test $ind != 4) {"
            "echo $ind;"
            "set ind $(expr $ind + 1);"
        "}";

    vt_send_str(&str[2]);
    vt_send_str("\n");

    assert_term_clear(4, PROMPT_LEN,
        str,
        "1",
        "2",
        "3",
        PROMPT
    );
}

TEST(shell, async_if_statement) {
    vt_send_str("if (sleep 100) { echo done } &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "if (sleep 100) { echo done } &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("kill %1\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "kill %%1",
        JOB_TERM(1, "if (sleep 100) { echo done }"),
        PROMPT
    );
}

TEST(shell, async_while_statement) {
    vt_send_str("while (sleep 100) { echo done } &\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "while (sleep 100) { echo done } &",
        JOB_START(1),
        PROMPT
    );

    vt_send_str("kill %1\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "kill %%1",
        JOB_TERM(1, "while (sleep 100) { echo done }"),
        PROMPT
    );
}

TEST(shell, stream_control_structure_output_to_pipe) {
    vt_send_str("if (true) { echo foo; echo bar } | cat\n");
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "if (true) { echo foo; echo bar } | cat",
        "foo",
        "bar",
        PROMPT
    );
}

TEST(shell, stream_control_structure_output_to_file) {
    vt_send_str("if (true) { echo foo; echo bar } > /tmp/shtest\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "if (true) { echo foo; echo bar } > /tmp/shtest",
        PROMPT
    );

    vt_send_str("cat /tmp/shtest\n");
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "cat /tmp/shtest",
        "foo",
        "bar",
        PROMPT
    );
}

TEST(shell, if_statement_running_in_main_shell) {
    vt_send_str("if (true) { set FOO bar }; echo $FOO\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "if (true) { set FOO bar }; echo $FOO",
        "bar",
        PROMPT
    );
}

TEST(shell, while_statement_running_in_main_shell) {
    char *str = PROMPT
        "set FOO bar;"
        "while (test $FOO != baz) {"
            "set FOO baz"
        "}; echo $FOO";

    vt_send_str(&str[2]);
    vt_send_str("\n");

    assert_term_clear(2, PROMPT_LEN,
        str,
        "baz",
        PROMPT
    );
}

TEST(shell, interrupt_control_statements) {
    vt_send_str("if sleep 100 { echo foo } || echo bad\n");
    assert_term(1, 0,
        PROMPT "if sleep 100 { echo foo } || echo bad"
    );

    assert_pstate("sleep", PSTATE_SLEEPING);

    vt_send_ch('c', VTERM_MOD_CTRL);
    assert_term(2, PROMPT_LEN,
        PROMPT "if sleep 100 { echo foo } || echo bad",
        "^C%s",
        PROMPT
    );
}

TEST(shell, redirects_within_control_structure_body) {
    char *str = PROMPT
        "./sea --clean -c "
            "'if (true) { "
                "sleep 100 >/dev/null 2>&1 & "
            "}' | cat";

    vt_send_str(&str[2]);
    vt_send_str("\n");
    assert_term(1, PROMPT_LEN,
        str,
        PROMPT
    );
}

TEST(shell, redirects_within_control_structure_body_in_subsh) {
    char *str = PROMPT
        "./sea --clean -c "
            "'if (true) { "
                "(sleep 100) >/dev/null 2>&1 & "
            "}' | cat";

    vt_send_str(&str[2]);
    vt_send_str("\n");
    assert_term(1, PROMPT_LEN,
        str,
        PROMPT
    );
}

TEST(shell, empty_double_quote_argument) {
    vt_send_str("echo a \"\" b\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "echo a \"\" b",
        "a  b",
        PROMPT
    );
}

TEST(shell, empty_variable_redirect_target) {
    vt_send_str("echo foo > $UNSET_VAR\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "echo foo > $UNSET_VAR",
        "sea: ambiguous redirect",
        PROMPT
    );
}

TEST(shell, simple_for_loop) {
    vt_send_str("for i in a b c { echo $i }\n");
    assert_term(4, PROMPT_LEN,
        PROMPT "for i in a b c { echo $i }",
        "a",
        "b",
        "c",
        PROMPT
    );
}

TEST(shell, for_loop_with_cmd_sub_vals) {
    vt_send_str("for i in $(seq 1 3) { echo $i }\n");
    assert_term(4, PROMPT_LEN,
        PROMPT "for i in $(seq 1 3) { echo $i }",
        "1",
        "2",
        "3",
        PROMPT
    );
}

TEST(shell, for_loop_with_break_statement) {
    vt_send_str("for i in a b c { if (test $i = b) { break }; echo $i }\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "for i in a b c { if (test $i = b) { break }; echo $i }",
        "a",
        PROMPT
    );
}

TEST(shell, for_loop_with_continue_statement) {
    vt_send_str("for i in a b c { if (test $i = b) { continue }; echo $i }\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "for i in a b c { if (test $i = b) { continue }; echo $i }",
        "a",
        "c",
        PROMPT
    );
}

TEST(shell, arbitrary_fd_inheritance) {
    vt_send_str("sh -c 'echo foo >&3' 3>/tmp/shtest; cat /tmp/shtest\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "sh -c 'echo foo >&3' 3>/tmp/shtest; cat /tmp/shtest",
        "foo",
        PROMPT
    );
}

TEST(shell, running_empty_script_file) {
    vt_send_str(">/tmp/shtest; ./sea /tmp/shtest; echo $?\n");
    assert_term(2, PROMPT_LEN,
        PROMPT ">/tmp/shtest; ./sea /tmp/shtest; echo $?",
        "0",
        PROMPT
    );
}

TEST(shell, running_simple_script_file) {
    vt_send_str("./sea <(echo echo Hello, World!); echo $?\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "./sea <(echo echo Hello, World!); echo $?",
        "Hello, World!",
        "0",
        PROMPT
    );
}

TEST(shell, running_script_file_propagates_exit_status) {
    vt_send_str("./sea <(echo echo foo\\; false); echo $?\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "./sea <(echo echo foo\\; false); echo $?",
        "foo",
        "1",
        PROMPT
    );
}

TEST(shell, function_running_in_main_shell) {
    vt_send_str("foo() { set foo bar }; foo; echo $foo\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "foo() { set foo bar }; foo; echo $foo",
        "bar",
        PROMPT
    );
}

TEST(shell, overwriting_a_registered_function) {
    vt_send_str("a() { echo foo }; a; a() { echo bar }; a\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "a() { echo foo }; a; a() { echo bar }; a",
        "foo",
        "bar",
        PROMPT
    );
}

TEST(shell, unsetting_a_function) {
    vt_send_str("foo() { echo bar }; foo\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "foo() { echo bar }; foo",
        "bar",
        PROMPT
    );

    vt_send_str("unset -f foo; echo $?\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "unset -f foo; echo $?",
        "0",
        PROMPT
    );

    vt_send_str("foo\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "foo",
        "sea: command not found: foo",
        PROMPT
    );
}

TEST(shell, break_statement_not_in_loop) {
    vt_send_str("break\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "break",
        "break: can only break from inside a loop",
        PROMPT
    );

    vt_send_str("for i in a b c { echo $i }\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "for i in a b c { echo $i }",
        "a",
        "b",
        "c",
        PROMPT
    );
}

TEST(shell, continue_statement_not_in_loop) {
    vt_send_str("continue\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "continue",
        "continue: can only continue from inside a loop",
        PROMPT
    );

    vt_send_str("for i in a b c { echo $i }\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "for i in a b c { echo $i }",
        "a",
        "b",
        "c",
        PROMPT
    );
}

TEST(shell, returning_from_a_function) {
    vt_send_str("foo() { echo before; return; echo after }\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "foo() { echo before; return; echo after }",
        PROMPT
    );

    vt_send_str("return; foo; return\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "return; foo; return",
        "return: can only return from a function or script",
        "before",
        "return: can only return from a function or script",
        PROMPT
    );
}

TEST(shell, returning_from_a_nested_function) {
    char *inner = PROMPT
        "inner() { "
            "echo inner before; "
            "return; "
            "echo inner after; "
        "}";

    char *outer = PROMPT
        "outer() { "
            "echo outer before; "
            "inner; "
            "echo outer after; "
        "}";

    vt_send_str(&inner[2]);
    vt_send_str("\n");
    assert_term_clear(1, PROMPT_LEN,
        inner,
        PROMPT
    );

    vt_send_str(&outer[2]);
    vt_send_str("\n");
    assert_term_clear(1, PROMPT_LEN,
        outer,
        PROMPT
    );

    vt_send_str("return; outer; return\n");
    assert_term_clear(6, PROMPT_LEN,
        PROMPT "return; outer; return",
        "return: can only return from a function or script",
        "outer before",
        "inner before",
        "outer after",
        "return: can only return from a function or script",
        PROMPT
    );
}

TEST(shell, function_exit_status_is_last_command) {
    vt_send_str("foo() { true; false }; foo; echo $?\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "foo() { true; false }; foo; echo $?",
        "1",
        PROMPT
    );

    vt_send_str("foo() { return 99; echo foo }; foo; echo $?\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "foo() { return 99; echo foo }; foo; echo $?",
        "99",
        PROMPT
    );
}

TEST(shell, if_else_execution) {
    vt_send_str("if (false) { echo first } else { echo second }\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "if (false) { echo first } else { echo second }",
        "second",
        PROMPT
    );

    vt_send_str("if (true) { echo first } else { echo second }\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "if (true) { echo first } else { echo second }",
        "first",
        PROMPT
    );
}

TEST(shell, if_else_if_execution) {
    vt_send_str("if (false) { echo foo } else if (true) { echo bar }\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "if (false) { echo foo } else if (true) { echo bar }",
        "bar",
        PROMPT
    );

    vt_send_str("if (false) { echo foo } else if (false) { echo bar }\n");
    assert_term(1, PROMPT_LEN,
        PROMPT "if (false) { echo foo } else if (false) { echo bar }",
        PROMPT
    );
}

TEST(shell, if_condition_is_skipped_on_short_circuit) {
    vt_send_str("if (true) { echo foo } else if (echo hi) { echo bar }\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "if (true) { echo foo } else if (echo hi) { echo bar }",
        "foo",
        PROMPT
    );
}

TEST(shell, interrupting_else_if_chain) {
    vt_send_str("if (sleep 100) { true; } else if (echo bad) { true; }\n");
    assert_term(1, 0,
        PROMPT "if (sleep 100) { true; } else if (echo bad) { true; }"
    );

    test_pump_ms(3);

    vt_send_ch('c', VTERM_MOD_CTRL);
    assert_term(2, PROMPT_LEN,
        PROMPT "if (sleep 100) { true; } else if (echo bad) { true; }",
        "^C%s",
        PROMPT
    );
}

TEST(shell, if_immediately_after_if_body_is_not_consumed) {
    vt_send_str("if (false) { true; } if (true) { echo bad; }\n");
    assert_term(4, PROMPT_LEN,
        PROMPT "if (false) { true; } if (true) { echo bad; }",
        "sea: parse error near 'if'",
        "if (false) { true; } if (true) { echo bad; }",
        "                     ^^",
        PROMPT
    );
}

TEST(shell, multiple_else_only_blocks_are_rejected) {
    vt_send_str("if (false) { true; } else { echo good; } else { echo bad }\n");
    assert_term(4, PROMPT_LEN,
        PROMPT "if (false) { true; } else { echo good; } else { echo bad }",
        "sea: parse error near 'else'",
        "if (false) { true; } else { echo good; } else { echo bad }",
        "                                         ^~~^",
        PROMPT
    );
}

TEST(shell, functions_can_have_persistent_redirects) {
    vt_send_str("foo() { echo -n he; echo llo } >/tmp/shtest\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "foo() { echo -n he; echo llo } >/tmp/shtest",
        PROMPT
    );

    vt_send_str("foo\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "foo",
        PROMPT
    );

    vt_send_str("cat /tmp/shtest\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "cat /tmp/shtest",
        "hello",
        PROMPT
    );
}

TEST(shell, run_builtin_with_too_many_arguments) {
    vt_send_str("set foo bar bee; echo $?; echo -n $foo\n");
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "set foo bar bee; echo $?; echo -n $foo",
        "set: too many arguments",
        "1",
        PROMPT
    );
}

TEST(shell, brace_group_runs_in_main_shell) {
    vt_send_str("{ set foo bar }; echo $foo\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "{ set foo bar }; echo $foo",
        "bar",
        PROMPT
    );
}

TEST(shell, brace_group_running_in_subshell) {
    vt_send_str("{ set foo bar } | true; echo $foo\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "{ set foo bar } | true; echo $foo",
        "",
        PROMPT
    );
}

TEST(shell, redirecting_brace_group_output) {
    vt_send_str("{ echo -n hello' '; echo 'world!' } >/tmp/shtest\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "{ echo -n hello' '; echo 'world!' } >/tmp/shtest",
        PROMPT
    );

    vt_send_str("cat /tmp/shtest\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "cat /tmp/shtest",
        "hello world!",
        PROMPT
    );
}

TEST(shell, brace_group_with_trailing_semi_colon) {
    vt_send_str("{ echo foo; };\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "{ echo foo; };",
        "foo",
        PROMPT
    );
}

TEST(shell, redirecting_output_of_source_builtin) {
    vt_send_str("echo \"echo -n hello' '; echo world!\" >/tmp/shtest\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "echo \"echo -n hello' '; echo world!\" >/tmp/shtest",
        PROMPT
    );

    vt_send_str("source /tmp/shtest >/tmp/shtest2; cat /tmp/shtest2\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "source /tmp/shtest >/tmp/shtest2; cat /tmp/shtest2",
        "hello world!",
        PROMPT
    );
}

TEST(shell, redirectiong_output_of_sea_prompt_function) {
    vt_send_str("sea_prompt() { echo hi } >/tmp/shtest\n");
    assert_term_clear(1, 0,
        PROMPT "sea_prompt() { echo hi } >/tmp/shtest",
        ""
    );

    vt_send_str("cat /tmp/shtest\n");
    assert_term_clear(2, 0,
        "cat /tmp/shtest",
        "hi",
        ""
    );
}

TEST(shell, exit_status_is_restored_after_prompt_function) {
    vt_send_str("sea_prompt() { echo '> '; false }\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "sea_prompt() { echo '> '; false }",
        PROMPT
    );

    vt_send_str("echo $?\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "echo $?",
        "0",
        PROMPT
    );
}

TEST(shell, alias_sea_prompt_function) {
    vt_send_str("sea_prompt() { echo '$ ' }\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "sea_prompt() { echo '$ ' }",
        "$ "
    );

    vt_send_str("alias sea_prompt 'echo \"foo \"'\n");
    assert_term_clear(1, 4,
        "$ alias sea_prompt 'echo \"foo \"'",
        "foo "
    );

    vt_send_str("sea_prompt\n");
    assert_term_clear(2, 4,
        "foo sea_prompt",
        "foo ",
        "foo "
    );
}

TEST(shell, function_with_persistent_and_active_redirects) {
    vt_send_str("foo() { echo foo; echo bar >&2 } 2>/tmp/shtest-err\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "foo() { echo foo; echo bar >&2 } 2>/tmp/shtest-err",
        PROMPT
    );

    vt_send_str("foo >/tmp/shtest\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "foo >/tmp/shtest",
        PROMPT
    );

    vt_send_str("cat /tmp/shtest; cat /tmp/shtest-err\n");
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "cat /tmp/shtest; cat /tmp/shtest-err",
        "foo",
        "bar",
        PROMPT
    );
}

TEST(shell, positional_parameters_in_function) {
    vt_send_str("foo() { echo $0; echo $1; echo $2 }; foo bar bee\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "foo() { echo $0; echo $1; echo $2 }; foo bar bee",
        "foo",
        "bar",
        "bee",
        PROMPT
    );

    vt_send_str("echo -n $0; echo -n $1; echo -n $2\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "echo -n $0; echo -n $1; echo -n $2",
        PROMPT
    );
}

TEST(shell, nested_positional_parameters) {
    vt_send_str("bar() { echo $0 }\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "bar() { echo $0 }",
        PROMPT
    );

    vt_send_str("foo() { echo $0; bar; echo $0 }\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "foo() { echo $0; bar; echo $0 }",
        PROMPT
    );

    vt_send_str("foo\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "foo",
        "foo",
        "bar",
        "foo",
        PROMPT
    );

    vt_send_str("echo -n $0\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "echo -n $0",
        PROMPT
    );
}

TEST(shell, recursive_function_stack) {
    vt_send_str("foo() { echo $1; $1 $2; echo $1 }; foo foo true\n");
    assert_term_clear(5, PROMPT_LEN,
        PROMPT "foo() { echo $1; $1 $2; echo $1 }; foo foo true",
        "foo",
        "true",
        "true",
        "foo",
        PROMPT
    );
}

TEST(shell, nested_function_call_early_return_restores_params){
    vt_send_str("foo() { bar; echo $0 }; bar() { return; echo bad }\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "foo() { bar; echo $0 }; bar() { return; echo bad }",
        PROMPT
    );

    vt_send_str("foo; echo -n $0\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "foo; echo -n $0",
        "foo",
        PROMPT
    );
}

TEST(shell, higher_numbered_params_are_deleted) {
    vt_send_str("bar() { echo $1 }; foo() { bar }\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "bar() { echo $1 }; foo() { bar }",
        PROMPT
    );

    vt_send_str("foo a b\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "foo a b",
        "",
        PROMPT
    );
}

TEST(shell, redirect_with_positional_parameter) {
    vt_send_str("foo() { echo hi } >$1; foo /tmp/shtest\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "foo() { echo hi } >$1; foo /tmp/shtest",
        PROMPT
    );

    vt_send_str("cat /tmp/shtest\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "cat /tmp/shtest",
        "hi",
        PROMPT
    );
}

TEST(shell, if_statement_return_zero_when_no_body_runs) {
    vt_send_str("if (false) { false }; echo $?\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "if (false) { false }; echo $?",
        "0",
        PROMPT
    );
}

TEST(shell, while_statement_return_zero_when_no_body_runs) {
    vt_send_str("while (false) { false }; echo $?\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "while (false) { false }; echo $?",
        "0",
        PROMPT
    );
}

TEST(shell, returning_from_inside_a_loop) {
    vt_send_str("foo() { for i in a b c { return 37 } };\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "foo() { for i in a b c { return 37 } };",
        PROMPT
    );

    vt_send_str("foo; echo $?; echo $i\n");
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "foo; echo $?; echo $i",
        "37",
        "a",
        PROMPT
    );
}

TEST(shell, source_builtin_sets_positional_parameters) {
    vt_send_str("echo 'echo $0; echo $1' >/tmp/shtest\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "echo 'echo $0; echo $1' >/tmp/shtest",
        PROMPT
    );

    vt_send_str("source /tmp/shtest foo\n");
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "source /tmp/shtest foo",
        "/tmp/shtest",
        "foo",
        PROMPT
    );
}

TEST(shell, source_builtin_params_restored_after_function) {
    vt_send_str("foo() { echo $0 }\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "foo() { echo $0 }",
        PROMPT
    );

    vt_send_str("echo 'echo $0; foo; echo $0' >/tmp/shtest\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "echo 'echo $0; foo; echo $0' >/tmp/shtest",
        PROMPT
    );

    vt_send_str("source /tmp/shtest\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "source /tmp/shtest",
        "/tmp/shtest",
        "foo",
        "/tmp/shtest",
        PROMPT
    );
}

TEST(shell, builtin_bad_argument_count) {
    vt_send_str("set a; echo $?; set a b c; echo $?\n");
    assert_term_clear(5, PROMPT_LEN,
        PROMPT "set a; echo $?; set a b c; echo $?",
        "set: not enough arguments",
        "1",
        "set: too many arguments",
        "1",
        PROMPT
    );
}

TEST(shell, interrupting_wait_builtin) {
    vt_send_str("sleep 100 &; while true { wait %1 }\n");
    assert_term(2, 0,
        PROMPT "sleep 100 &; while true { wait %%1 }",
        JOB_START(1)
    );

    test_pump_ms(3);

    vt_send_ch('c', VTERM_MOD_CTRL);
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "sleep 100 &; while true { wait %%1 }",
        JOB_START(1),
        "^C",
        PROMPT
    );

    vt_send_str("jobs\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "jobs",
        JOB_RUNNING(1, "sleep 100"),
        PROMPT
    );
}

TEST(shell, job_stops_while_waiting_on_it) {
    vt_send_str("sleep 100 &; wait %1\n");
    assert_term(2, 0,
        PROMPT "sleep 100 &; wait %%1",
        JOB_START(1)
    );

    test_pump_ms(3);

    assert_kill(SIGSTOP, "sleep");
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "sleep 100 &; wait %%1",
        JOB_START(1),
        JOB_STOP(1, "sleep 100"),
        PROMPT
    );

    vt_send_str("jobs\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "jobs",
        JOB_STOP(1, "sleep 100"),
        PROMPT
    );
}

TEST(shell, wait_on_job_that_is_already_stopped) {
    vt_send_str("sleep 100\n");
    assert_term(1, 0,
        PROMPT "sleep 100"
    );

    assert_pstate("sleep", PSTATE_SLEEPING);

    vt_send_ch('z', VTERM_MOD_CTRL);
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "sleep 100",
        "^Z",
        JOB_TSTP(1, "sleep 100"),
        PROMPT
    );

    vt_send_str("wait %1\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "wait %%1",
        "wait: Job is stopped.",
        PROMPT
    );
}

TEST(shell, wait_in_script_does_not_print_job_launch) {
    vt_send_str("echo 'sleep 100 &; echo running; wait %1' >/tmp/shtest\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "echo 'sleep 100 &; echo running; wait %%1' >/tmp/shtest",
        PROMPT
    );

    vt_send_str("source /tmp/shtest\n");
    assert_term(2, 0,
        PROMPT "source /tmp/shtest",
        "running"
    );

    test_pump_ms(3);

    vt_send_ch('c', VTERM_MOD_CTRL);
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "source /tmp/shtest",
        "running",
        "^C",
        PROMPT
    );

    vt_send_str("jobs\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "jobs",
        JOB_RUNNING(1, "sleep 100"),
        PROMPT
    );
}

TEST(shell, return_from_while_condition_propagates_status) {
    vt_send_str("foo() { while return 42 { true } }; foo; echo $?\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "foo() { while return 42 { true } }; foo; echo $?",
        "42",
        PROMPT
    );
}

TEST(shell, command_sub_interrupt_inside_function_redirection) {
    vt_send_str("foo() { echo foo } >$(sleep 100); foo\n");
    assert_term(1, 0,
        PROMPT "foo() { echo foo } >$(sleep 100); foo"
    );

    test_pump_ms(3);

    vt_send_ch('c', VTERM_MOD_CTRL);
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "foo() { echo foo } >$(sleep 100); foo",
        "^C%s",
        PROMPT
    );

    vt_send_str("echo $?\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "echo $?",
        "130",
        PROMPT
    );
}

TEST(shell, breaking_multiple_times) {
    char *str = PROMPT
        "for i in first second { "
            "echo $i; "
            "while true { "
                "while true { "
                    "break 2 "
                "} "
            "} "
        "}; echo $?";

    vt_send_str(&str[2]);
    vt_send_str("\n");

    assert_term(4, PROMPT_LEN,
        str,
        "first",
        "second",
        "0",
        PROMPT
    );
}

TEST(shell, stopping_loop_body_breaks_out_of_loop) {
    vt_send_str("while true { sleep 100; echo bad }\n");
    assert_term(1, 0,
        PROMPT "while true { sleep 100; echo bad }"
    );

    assert_pstate("sleep", PSTATE_SLEEPING);

    vt_send_ch('z', VTERM_MOD_CTRL);
    assert_term(3, PROMPT_LEN,
        PROMPT "while true { sleep 100; echo bad }",
        "^Z",
        JOB_TSTP(1, "sleep 100"),
        PROMPT
    );
}

TEST(shell, stopping_loop_body_breaks_out_of_nested_loops) {
    vt_send_str("while true { for i in foo { sleep 100; echo bad } }\n");
    assert_term(1, 0,
        PROMPT "while true { for i in foo { sleep 100; echo bad } }"
    );

    assert_pstate("sleep", PSTATE_SLEEPING);

    vt_send_ch('z', VTERM_MOD_CTRL);
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "while true { for i in foo { sleep 100; echo bad } }",
        "^Z",
        JOB_TSTP(1, "sleep 100"),
        PROMPT
    );


    vt_send_str("echo $?\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "echo $?",
        "148",
        PROMPT
    );
}

TEST(shell, break_number_is_capped_to_loop_level) {
    vt_send_str("while true { break 100 }; echo good\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "while true { break 100 }; echo good",
        "good",
        PROMPT
    );
}

TEST(shell, negating_pipeline) {
    vt_send_str("! true; echo $?; ! ! true; echo $?\n");
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "! true; echo $?; ! ! true; echo $?",
        "1",
        "0",
        PROMPT
    );

    vt_send_str("! (exit 42); echo $?; ! ! (exit 42); echo $?\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "! (exit 42); echo $?; ! ! (exit 42); echo $?",
        "0",
        "42",
        PROMPT
    );
}

TEST(shell, negation_after_first_command) {
    vt_send_str("echo | ! echo\n");
    assert_term(4, PROMPT_LEN,
        PROMPT "echo | ! echo",
        "sea: parse error near '!'",
        "echo | ! echo",
        "       ^",
        PROMPT
    );
}

TEST(shell, case_statement) {
    vt_send_str("switch foo { case bar; echo bar; case foo; echo foo }\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "switch foo { case bar; echo bar; case foo; echo foo }",
        "foo",
        PROMPT
    );
}

TEST(shell, case_statement_with_no_pattern) {
    vt_send_str("switch foo { case; echo bad; }; echo $?\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "switch foo { case; echo bad; }; echo $?",
        "0",
        PROMPT
    );
}

TEST(shell, case_statement_with_multiple_patterns) {
    vt_send_str("switch foo { case bar foo; echo good; }; echo $?\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "switch foo { case bar foo; echo good; }; echo $?",
        "good",
        "0",
        PROMPT
    );
}

TEST(shell, case_statement_with_cmd_substitution) {
    vt_send_str("switch foo { case $(echo bar foo); echo good; }; echo $?\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "switch foo { case $(echo bar foo); echo good; }; echo $?",
        "good",
        "0",
        PROMPT
    );
}

TEST(shell, switch_statement_with_no_matches_return_success) {
    char *str = PROMPT
        "switch foo { "
        "case fbar; "
            "echo bar; "
        "case baz; "
            "echo baz; "
        "case fop; "
            "echo fop; "
        "}; "
        "echo $?";

    vt_send_str(&str[2]);
    vt_send_str("\n");

    assert_term(2, PROMPT_LEN,
        str,
        "0",
        PROMPT
    );
}

TEST(shell, case_statement_with_glob) {
    char *str = PROMPT
        "switch file.txt { "
        "case '*.md'; "
            "echo markdown; "
        "case '*.txt'; "
            "echo text; "
        "}; "
        "echo $?";

    vt_send_str(&str[2]);
    vt_send_str("\n");

    assert_term(3, PROMPT_LEN,
        str,
        "text",
        "0",
        PROMPT
    );
}

TEST(shell, case_statement_default_catcher) {
    char *str = PROMPT
        "switch file.sea { "
        "case '*.txt'; "
            "echo text; "
        "case '*'; "
            "echo unknown; "
        "}; "
        "echo $?";

    vt_send_str(&str[2]);
    vt_send_str("\n");

    assert_term(3, PROMPT_LEN,
        str,
        "unknown",
        "0",
        PROMPT
    );
}

TEST(shell, multiple_switch_expressions_are_rejected) {
    char *str = PROMPT
        "switch $(echo a b) { "
        "case '*.txt'; "
            "echo text; "
        "}; "
        "echo $?";

    vt_send_str(&str[2]);
    vt_send_str("\n");

    assert_term(3, PROMPT_LEN,
        str,
        "sea: ambiguous switch expression",
        "1",
        PROMPT
    );
}

TEST(shell, command_expansion_into_pipe) {
    vt_send_str("echo $(echo hi) | cat\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "echo $(echo hi) | cat",
        "hi",
        PROMPT
    );
}

TEST(shell, async_andor_multiple_times_in_function) {
    vt_send_str("foo() { sleep 100 && true & }; foo; foo\n");
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "foo() { sleep 100 && true & }; foo; foo",
        JOB_START(1),
        JOB_START(2),
        PROMPT
    );

    vt_send_str("jobs\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "jobs",
        JOB_RUNNING(1, "(sleep 100 && true &)"),
        JOB_RUNNING(2, "(sleep 100 && true &)"),
        PROMPT
    );
}

TEST(shell, duplicating_fd_onto_cmd_sub_target) {
    vt_send_str("echo foo 2>/tmp/shtest >&$(echo 2)\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "echo foo 2>/tmp/shtest >&$(echo 2)",
        PROMPT
    );

    vt_send_str("cat /tmp/shtest\n");
    assert_term(2, PROMPT_LEN,
        PROMPT "cat /tmp/shtest",
        "foo",
        PROMPT
    );
}

TEST(shell, duplicating_fd_onto_word_fails) {
    vt_send_str("echo foo >&$(echo bad); echo $?\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "echo foo >&$(echo bad); echo $?",
        "sea: invalid fd duplication target: 'bad'",
        "1",
        PROMPT
    );
}

TEST(shell, duplicating_fd_onto_empty_word_fails) {
    vt_send_str("echo foo >&\"\"; echo $?\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "echo foo >&\"\"; echo $?",
        "sea: invalid fd duplication target: ''",
        "1",
        PROMPT
    );
}

TEST(shell, exclusive_redirect) {
    vt_send_str("echo foo >/tmp/shtest; echo bar >?/tmp/shtest\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "echo foo >/tmp/shtest; echo bar >?/tmp/shtest",
        "sea: redirect failed: File exists",
        PROMPT
    );

    vt_send_str("cat /tmp/shtest; rm /tmp/shtest; echo bee >?/tmp/shtest\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "cat /tmp/shtest; rm /tmp/shtest; echo bee >?/tmp/shtest",
        "foo",
        PROMPT
    );

    vt_send_str("cat /tmp/shtest\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "cat /tmp/shtest",
        "bee",
        PROMPT
    );
}

TEST(shell, in_out_redirect) {
    /* if the fd was really opened with O_RDWR then cat should
     * hang. echo exits and cat still has the read-write fd so
     * the pipe never reports eof. */
    vt_send_str("cat <><(echo foo)\n");
    assert_term(2, 0,
        PROMPT "cat <><(echo foo)",
        "foo"
    );

    vt_send_ch('c', VTERM_MOD_CTRL);
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "cat <><(echo foo)",
        "foo",
        "^C%s",
        PROMPT
    );
}

TEST(shell, circular_in_out_redirect) {
    vt_send_str("echo foo >/tmp/shtest; head -c 4 <>/tmp/shtest >&0\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "echo foo >/tmp/shtest; head -c 4 <>/tmp/shtest >&0",
        PROMPT
    );

    vt_send_str("cat /tmp/shtest\n");
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "cat /tmp/shtest",
        "foo",
        "foo",
        PROMPT
    );
}

TEST(shell, pass_custom_name_to_exec_then_fail) {
    vt_send_str("exec -n foo /non/existant\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "exec -n foo /non/existant",
        "exec: No such file or directory: /non/existant",
        PROMPT
    );
}

TEST(shell, nested_source_builtins) {
    char *str = PROMPT
        "echo 'source <(echo echo foo); return' >/tmp/shtest; "
        "source /tmp/shtest; ";

    vt_send_str(&str[2]);
    vt_send_str("\n");
    assert_term_clear(2, PROMPT_LEN,
        str,
        "foo",
        PROMPT
    );
}

TEST(shell, interrupting_after_partial_ast_parsing) {
    vt_send_str("sh -c 'kill -INT $$' && echo bad; echo bad\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "sh -c 'kill -INT $$' && echo bad; echo bad",
        PROMPT
    );
}

TEST(shell, aliases_can_expand_on_same_line) {
    vt_send_str("alias p 'echo foo'; p\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "alias p 'echo foo'; p",
        "foo",
        PROMPT
    );
}

TEST(shell, command_before_parse_error_does_not_execute) {
    vt_send_str("echo foo; &&\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "echo foo; &&",
        "sea: parse error near '&&'",
        "echo foo; &&",
        "          ^^",
        PROMPT
    );
}

TEST(shell, syntax_error_in_cmdsub_cancels_ast) {
    vt_send_str("echo $(echo bad; if)\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "echo $(echo bad; if)",
        "sea: expected a command, but found ')'",
        "echo $(echo bad; if)",
        "                   ^",
        PROMPT
    );
}

TEST(shell, syntax_error_in_procsub_cancels_ast) {
    vt_send_str("cat <(echo bad; if)\n");
    assert_term_clear(4, PROMPT_LEN,
        PROMPT "cat <(echo bad; if)",
        "sea: expected a command, but found ')'",
        "cat <(echo bad; if)",
        "                  ^",
        PROMPT
    );
}

TEST(shell, interrupt_prompt_function) {
    vt_send_str("sea_prompt() { echo foo; sleep 100; echo bar; }\n");
    assert_term(1, 0,
        PROMPT "sea_prompt() { echo foo; sleep 100; echo bar; }"
    );

    assert_pstate("sleep", PSTATE_SLEEPING);

    vt_send_ch('c', VTERM_MOD_CTRL);
    assert_term_clear(2, 3,
        PROMPT "sea_prompt() { echo foo; sleep 100; echo bar; }",
        "^C",
        "foo"
    );
}

TEST(shell, status_var_is_preserved_after_prompt_function) {
    vt_send_str("sea_prompt() { echo foo }; false\n");
    assert_term_clear(1, 3,
        PROMPT "sea_prompt() { echo foo }; false",
        "foo"
    );

    vt_send_str("echo $?\n");
    assert_term(2, 3,
        "fooecho $?",
        "1",
        "foo"
    );
}

TEST(shell, bad_tokens_after_semicolon) {
    char *str = PROMPT
        "{ echo x; if }";

    vt_send_str(&str[2]);
    vt_send_str("\n");
    assert_term_clear(4, PROMPT_LEN,
        str,
        "sea: expected a command, but found '}'",
        "{ echo x; if }",
        "             ^",
        PROMPT
    );
}

TEST(shell, semi_colon_after_condition) {
    char *str = PROMPT
        "if true; { echo good }";

    vt_send_str(&str[2]);
    vt_send_str("\n");
    assert_term_clear(2, PROMPT_LEN,
        str,
        "good",
        PROMPT
    );
}

TEST(shell, invalid_trailing_tokens) {
    char *str = PROMPT
        "echo hi )";

    vt_send_str(&str[2]);
    vt_send_str("\n");
    assert_term_clear(4, PROMPT_LEN,
        str,
        "sea: expected a chain separator, but found ')'",
        "echo hi )",
        "        ^",
        PROMPT
    );
}

TEST(shell, nested_commands_with_missing_separators) {
    char *str = PROMPT
        "{ echo A (echo B) }";

    vt_send_str(&str[2]);
    vt_send_str("\n");
    assert_term_clear(4, PROMPT_LEN,
        str,
        "sea: expected a chain separator, but found '('",
        "{ echo A (echo B) }",
        "         ^",
        PROMPT
    );
}

TEST(shell, contiguous_semi_colons_are_rejected) {
    char *str = PROMPT
        "{ echo foo;;echo bar }";

    vt_send_str(&str[2]);
    vt_send_str("\n");
    assert_term_clear(4, PROMPT_LEN,
        str,
        "sea: expected a command, but found ';'",
        "{ echo foo;;echo bar }",
        "           ^",
        PROMPT
    );
}

TEST(shell, last_letter_in_double_quotes_is_escaped) {
    char *str = PROMPT
        "echo \"fo\\o\"";

    vt_send_str(&str[2]);
    vt_send_str("\n");
    assert_term_clear(2, PROMPT_LEN,
        str,
        "foo",
        PROMPT
    );
}

TEST(shell, hdoc_in_interactive_source_does_not_request_lines) {
    vt_send_str("printf 'cat <<EOF1\\nfoo\\nEOF1\\n' >/tmp/shtest\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "printf 'cat <<EOF1\\nfoo\\nEOF1\\n' >/tmp/shtest",
        PROMPT
    );

    vt_send_str("source /tmp/shtest\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "source /tmp/shtest",
        "foo",
        PROMPT
    );
}

TEST(shell, function_that_redefines_itself) {
    char *str = PROMPT
        "foo() { "
            "echo a; "
            "foo() { "
                "echo b "
            "}; "
            "echo c "
        "}";

    vt_send_str(&str[2]);
    vt_send_str("\n");
    assert_term_clear(1, PROMPT_LEN,
        str,
        PROMPT
    );

    vt_send_str("foo; foo; foo; foo; unset -f foo; foo\n");
    assert_term_clear(7, PROMPT_LEN,
        PROMPT "foo; foo; foo; foo; unset -f foo; foo",
        "a",
        "c",
        "b",
        "b",
        "b",
        "sea: command not found: foo",
        PROMPT
    );
}

TEST(shell, simple_procsub_fd_leak_check) {
    if (memcheck) /* Valgrind allocates fds */
        return;

    vt_send_str("sea_prompt() { echo '" PROMPT "'; true <(true); } 2><(true)\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "sea_prompt() { echo '" PROMPT "'; true <(true); } 2><(true)",
        PROMPT
    );

    for (size_t i = 0; i < 10; ++i) {
        vt_send_str("echo <(echo a) <(echo b) <(echo c)\n");
        assert_term_clear(2, PROMPT_LEN,
            PROMPT "echo <(echo a) <(echo b) <(echo c)",
            "/dev/fd/64 /dev/fd/65 /dev/fd/66",
            PROMPT
        );
    }
}

TEST(shell, syntax_error_in_quoted_cmdsub) {
    vt_send_str("echo \"$(|)\"foo\n");
    assert_term(4, PROMPT_LEN,
        PROMPT "echo \"$(|)\"foo",
        "sea: expected a command, but found '|'",
        "echo \"$(|)\"foo",
        "        ^",
        PROMPT
    );
}

// NOLINTEND(bugprone-suspicious-missing-comma)

/************ Test runner ************/

TEST_GROUP_RUNNER(shell) {
    RUN_TEST_CASE(shell, prompt_after_reclaim_tty);
    RUN_TEST_CASE(shell, prompt_after_launch_bg_cmd);
    RUN_TEST_CASE(shell, prompt_after_bg_job_done);
    RUN_TEST_CASE(shell, interupt_foreground_job);
    RUN_TEST_CASE(shell, stop_fg_job);
    RUN_TEST_CASE(shell, bg_jobs_pid_state);
    RUN_TEST_CASE(shell, unknown_cmd);
    RUN_TEST_CASE(shell, pipeline);
    RUN_TEST_CASE(shell, bg_job_done_with_fg_job);
    RUN_TEST_CASE(shell, pipeline_of_builtins_does_not_duplicate_prompt);
    RUN_TEST_CASE(shell, simple_andor);
    RUN_TEST_CASE(shell, simple_bg_andor);
    RUN_TEST_CASE(shell, and_if_logic);
    RUN_TEST_CASE(shell, or_if_logic);
    RUN_TEST_CASE(shell, and_if_logic_bg);
    RUN_TEST_CASE(shell, or_if_logic_bg);
    RUN_TEST_CASE(shell, and_or_chain_with_builtins);
    RUN_TEST_CASE(shell, prompt_after_launch_fg_builtin);
    RUN_TEST_CASE(shell, jobs_builtin);
    RUN_TEST_CASE(shell, builtin_and_or_logic);
    RUN_TEST_CASE(shell, kill_builtin_works_on_bg_jobs);
    RUN_TEST_CASE(shell, bg_on_stopped_job_resumes_it);
    RUN_TEST_CASE(shell, kill_multiple_proc_job);
    RUN_TEST_CASE(shell, sigint_on_non_final_proc_prints_newline);
    RUN_TEST_CASE(shell, sigint_on_final_proc);
    RUN_TEST_CASE(shell, fg_process_signaled);
    RUN_TEST_CASE(shell, fg_process_stopped);
    RUN_TEST_CASE(shell, fg_process_stopped_interactively);
    RUN_TEST_CASE(shell, send_sigint_to_process_that_catches_it);
    RUN_TEST_CASE(shell, stopped_process_then_kill_builtin);
    RUN_TEST_CASE(shell, stop_pline_with_plines_left);
    RUN_TEST_CASE(shell, cancel_andor_with_interupt);
    RUN_TEST_CASE(shell, cancel_andor_with_signal);
    RUN_TEST_CASE(shell, job_id_creation_after_unordered);
    RUN_TEST_CASE(shell, set_builtin_affects_plines_in_andor);
    RUN_TEST_CASE(shell, async_andor_message);
    RUN_TEST_CASE(shell, async_andor_stop_message_all_plines_execed);
    RUN_TEST_CASE(shell, async_andor_stop_message_unexeced_plines);
    RUN_TEST_CASE(shell, async_andor_with_builtin);
    RUN_TEST_CASE(shell, async_andor_with_multi_cmd_pline);
    RUN_TEST_CASE(shell, async_andor_message_after_skipped_commands);
    RUN_TEST_CASE(shell, async_andor_with_builtin_in_subshell);
    RUN_TEST_CASE(shell, fg_resumed_job_stopped_again);
    RUN_TEST_CASE(shell, fg_builtin_part_of_job_plan);
    RUN_TEST_CASE(shell, fg_bg_kill_regression);
    RUN_TEST_CASE(shell, multiple_fg_builtins_in_andor);
    RUN_TEST_CASE(shell, main_shell_andor_interactive_stop);
    RUN_TEST_CASE(shell, multiple_nested_subshells);
    RUN_TEST_CASE(shell, pipeline_captures_all_subshell_output);
    RUN_TEST_CASE(shell, builtins_affect_subshell_only);
    RUN_TEST_CASE(shell, setting_stdin_for_a_subshell);
    RUN_TEST_CASE(shell, background_subshell_should_exit_immediately);
    RUN_TEST_CASE(shell, subshell_background_single_pipeline);
    RUN_TEST_CASE(shell, subshell_background_andif_chain);
    RUN_TEST_CASE(shell, redirect_out_on_io_number_zero);
    RUN_TEST_CASE(shell, duplicate_stdout_onto_stderr);
    RUN_TEST_CASE(shell, duplicating_fd_in_subshell);
    RUN_TEST_CASE(shell, jobs_after_duplicating_fd_in_subshell);
    RUN_TEST_CASE(shell, job_control_message_with_redirect);
    RUN_TEST_CASE(shell, job_control_message_with_redirect_in_subshell);
    RUN_TEST_CASE(shell, job_control_message_with_complex_ast_in_subshell);
    RUN_TEST_CASE(shell, job_control_message_subshell_with_redirect);
    RUN_TEST_CASE(shell, job_control_message_subshell_with_append_redirection);
    RUN_TEST_CASE(shell, main_shell_builtin_with_redirections);
    RUN_TEST_CASE(shell, main_shell_redirections_preserve_previous_fd_state);
    RUN_TEST_CASE(shell, main_shell_redirections_above_two_are_rejected);
    RUN_TEST_CASE(shell, running_multi_chain_list);
    RUN_TEST_CASE(shell, ending_ast_with_semicolon);
    RUN_TEST_CASE(shell, redirections_in_cmd_position);
    RUN_TEST_CASE(shell, simple_if_statement);
    RUN_TEST_CASE(shell, simple_while_statement);
    RUN_TEST_CASE(shell, async_if_statement);
    RUN_TEST_CASE(shell, async_while_statement);
    RUN_TEST_CASE(shell, stream_control_structure_output_to_pipe);
    RUN_TEST_CASE(shell, stream_control_structure_output_to_file);
    RUN_TEST_CASE(shell, if_statement_running_in_main_shell);
    RUN_TEST_CASE(shell, while_statement_running_in_main_shell);
    RUN_TEST_CASE(shell, interrupt_control_statements);
    RUN_TEST_CASE(shell, redirects_within_control_structure_body);
    RUN_TEST_CASE(shell, redirects_within_control_structure_body_in_subsh);
    RUN_TEST_CASE(shell, empty_double_quote_argument);
    RUN_TEST_CASE(shell, empty_variable_redirect_target);
    RUN_TEST_CASE(shell, simple_for_loop);
    RUN_TEST_CASE(shell, for_loop_with_cmd_sub_vals);
    RUN_TEST_CASE(shell, for_loop_with_break_statement);
    RUN_TEST_CASE(shell, for_loop_with_continue_statement);
    RUN_TEST_CASE(shell, arbitrary_fd_inheritance);
    RUN_TEST_CASE(shell, running_empty_script_file);
    RUN_TEST_CASE(shell, running_simple_script_file);
    RUN_TEST_CASE(shell, running_script_file_propagates_exit_status);
    RUN_TEST_CASE(shell, function_running_in_main_shell);
    RUN_TEST_CASE(shell, overwriting_a_registered_function);
    RUN_TEST_CASE(shell, unsetting_a_function);
    RUN_TEST_CASE(shell, break_statement_not_in_loop);
    RUN_TEST_CASE(shell, continue_statement_not_in_loop);
    RUN_TEST_CASE(shell, returning_from_a_function);
    RUN_TEST_CASE(shell, returning_from_a_nested_function);
    RUN_TEST_CASE(shell, function_exit_status_is_last_command);
    RUN_TEST_CASE(shell, if_else_execution);
    RUN_TEST_CASE(shell, if_else_if_execution);
    RUN_TEST_CASE(shell, if_condition_is_skipped_on_short_circuit);
    RUN_TEST_CASE(shell, interrupting_else_if_chain);
    RUN_TEST_CASE(shell, if_immediately_after_if_body_is_not_consumed);
    RUN_TEST_CASE(shell, multiple_else_only_blocks_are_rejected);
    RUN_TEST_CASE(shell, functions_can_have_persistent_redirects);
    RUN_TEST_CASE(shell, run_builtin_with_too_many_arguments);
    RUN_TEST_CASE(shell, brace_group_runs_in_main_shell);
    RUN_TEST_CASE(shell, brace_group_running_in_subshell);
    RUN_TEST_CASE(shell, redirecting_brace_group_output);
    RUN_TEST_CASE(shell, brace_group_with_trailing_semi_colon);
    RUN_TEST_CASE(shell, redirecting_output_of_source_builtin);
    RUN_TEST_CASE(shell, redirectiong_output_of_sea_prompt_function);
    RUN_TEST_CASE(shell, exit_status_is_restored_after_prompt_function);
    RUN_TEST_CASE(shell, alias_sea_prompt_function);
    RUN_TEST_CASE(shell, function_with_persistent_and_active_redirects);
    RUN_TEST_CASE(shell, positional_parameters_in_function);
    RUN_TEST_CASE(shell, nested_positional_parameters);
    RUN_TEST_CASE(shell, recursive_function_stack);
    RUN_TEST_CASE(shell, nested_function_call_early_return_restores_params);
    RUN_TEST_CASE(shell, higher_numbered_params_are_deleted);
    RUN_TEST_CASE(shell, redirect_with_positional_parameter);
    RUN_TEST_CASE(shell, if_statement_return_zero_when_no_body_runs);
    RUN_TEST_CASE(shell, while_statement_return_zero_when_no_body_runs);
    RUN_TEST_CASE(shell, returning_from_inside_a_loop);
    RUN_TEST_CASE(shell, source_builtin_sets_positional_parameters);
    RUN_TEST_CASE(shell, source_builtin_params_restored_after_function);
    RUN_TEST_CASE(shell, builtin_bad_argument_count);
    RUN_TEST_CASE(shell, interrupting_wait_builtin);
    RUN_TEST_CASE(shell, job_stops_while_waiting_on_it);
    RUN_TEST_CASE(shell, wait_on_job_that_is_already_stopped);
    RUN_TEST_CASE(shell, wait_in_script_does_not_print_job_launch);
    RUN_TEST_CASE(shell, return_from_while_condition_propagates_status);
    RUN_TEST_CASE(shell, command_sub_interrupt_inside_function_redirection);
    RUN_TEST_CASE(shell, breaking_multiple_times);
    RUN_TEST_CASE(shell, stopping_loop_body_breaks_out_of_loop);
    RUN_TEST_CASE(shell, stopping_loop_body_breaks_out_of_nested_loops);
    RUN_TEST_CASE(shell, break_number_is_capped_to_loop_level);
    RUN_TEST_CASE(shell, negating_pipeline);
    RUN_TEST_CASE(shell, negation_after_first_command);
    RUN_TEST_CASE(shell, case_statement);
    RUN_TEST_CASE(shell, case_statement_with_no_pattern);
    RUN_TEST_CASE(shell, case_statement_with_multiple_patterns);
    RUN_TEST_CASE(shell, case_statement_with_cmd_substitution);
    RUN_TEST_CASE(shell, switch_statement_with_no_matches_return_success);
    RUN_TEST_CASE(shell, case_statement_with_glob);
    RUN_TEST_CASE(shell, case_statement_default_catcher);
    RUN_TEST_CASE(shell, multiple_switch_expressions_are_rejected);
    RUN_TEST_CASE(shell, command_expansion_into_pipe);
    RUN_TEST_CASE(shell, async_andor_multiple_times_in_function);
    RUN_TEST_CASE(shell, duplicating_fd_onto_cmd_sub_target);
    RUN_TEST_CASE(shell, duplicating_fd_onto_word_fails);
    RUN_TEST_CASE(shell, duplicating_fd_onto_empty_word_fails);
    RUN_TEST_CASE(shell, exclusive_redirect);
    RUN_TEST_CASE(shell, in_out_redirect);
    RUN_TEST_CASE(shell, circular_in_out_redirect);
    RUN_TEST_CASE(shell, pass_custom_name_to_exec_then_fail);
    RUN_TEST_CASE(shell, nested_source_builtins);
    RUN_TEST_CASE(shell, interrupting_after_partial_ast_parsing);
    RUN_TEST_CASE(shell, aliases_can_expand_on_same_line);
    RUN_TEST_CASE(shell, command_before_parse_error_does_not_execute);
    RUN_TEST_CASE(shell, syntax_error_in_cmdsub_cancels_ast);
    RUN_TEST_CASE(shell, syntax_error_in_procsub_cancels_ast);
    RUN_TEST_CASE(shell, interrupt_prompt_function);
    RUN_TEST_CASE(shell, status_var_is_preserved_after_prompt_function);
    RUN_TEST_CASE(shell, bad_tokens_after_semicolon);
    RUN_TEST_CASE(shell, semi_colon_after_condition);
    RUN_TEST_CASE(shell, invalid_trailing_tokens);
    RUN_TEST_CASE(shell, nested_commands_with_missing_separators);
    RUN_TEST_CASE(shell, contiguous_semi_colons_are_rejected);
    RUN_TEST_CASE(shell, last_letter_in_double_quotes_is_escaped);
    RUN_TEST_CASE(shell, hdoc_in_interactive_source_does_not_request_lines);
    RUN_TEST_CASE(shell, function_that_redefines_itself);
    RUN_TEST_CASE(shell, simple_procsub_fd_leak_check);
    RUN_TEST_CASE(shell, syntax_error_in_quoted_cmdsub);
}
