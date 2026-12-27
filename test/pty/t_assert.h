#ifndef T_ASSERT_H
#define T_ASSERT_H

#include <termios.h>

#include <linc/array.h>

#include "t_fixture.h" // IWYU pragma: keep
#include "t_vterm.h" // IWYU pragma: keep
#include "t_harness.h" // IWYU pragma: keep

#define PSTATE_ZOMBIE   "Z"
#define PSTATE_RUNNING  "R"
#define PSTATE_SLEEPING "S"
#define PSTATE_STOPPED  "T"

#define PROMPT "> "
#define PROMPT_LEN 2

#define HL_COL(_col, _str) "%[" #_col "]" #_str "%[]"
#define HL_COL_RAW(_col, _str) "%[" _col "]" _str "%[]"

#define HL_CMD(_cmd) HL_COL(g, _cmd)
#define HL_CMD_RAW(_cmd) HL_COL_RAW("g", _cmd)
#define HL_STR(_str) HL_COL_RAW("G", _str)
#define HL_STR_PATH(_str) HL_COL_RAW("G,,u", _str)

#define HL_OPT(_opt) HL_COL(c, _opt)
#define HL_OPT_LONG(_opt) HL_COL(x, _opt)

#define HL_IO(_io) HL_COL(c, _io)
#define HL_RDR_OUT HL_COL(c, >)
#define HL_RDR_IN HL_COL(c, <)
#define HL_APPEND HL_COL(c, >>)
#define HL_FD_OUT HL_COL(c, >&)
#define HL_FD_IN HL_COL(c, <&)

#define HL_PIPE HL_COL(y, |)
#define HL_AND_IF HL_COL(y, &&)
#define HL_OR_IF HL_COL(y, ||)
#define HL_AMPER HL_COL_RAW("c,,b", "&")

#define HL_CMDSUB HL_COL_RAW("m", "$(")
#define HL_LPAREN HL_COL_RAW("m", "(")
#define HL_RPAREN HL_COL_RAW("m", ")")

#define HL_LBRACE HL_COL_RAW("m", "{")
#define HL_RBRACE HL_COL_RAW("m", "}")

#define HL_PATH(_path) HL_COL_RAW(",,u", #_path)

#define HL_INVAL "%[b,r,b]?%[]"
#define HL_SYNTAX(_str) HL_COL_RAW("r,,b", #_str)
#define HL_SYNTAX_RAW(_str) HL_COL_RAW("r,,b", _str)
#define HL_NO_CMD(_cmd) HL_COL_RAW("r,,b", #_cmd)
#define HL_NO_CMD_RAW(_cmd) HL_COL_RAW("r,,b", _cmd)

#define HL_SHADOW(_str) HL_COL_RAW("B", #_str)
#define HL_SHADOW_RAW(_str) HL_COL_RAW("B", _str)

#define HL_SPEC(_str) HL_COL_RAW("y", #_str)

#define JOB_STATUS_RUNNING 0

#define JOB_START(_jid) \
    job_jid_str(_jid, false, "%d")
#define JOB_RUNNING(_jid, _job, ...) \
    job_status_str(_jid, JOB_STATUS_RUNNING, _job, (bool){__VA_ARGS__})

#define JOB_DONE(_jid, _job, ...) \
    job_exit_str(_jid, EXIT_SUCCESS, _job, (bool){__VA_ARGS__})
#define JOB_FAIL(_jid, _job, ...) \
    job_exit_str(_jid, EXIT_FAILURE, _job, (bool){__VA_ARGS__})
#define JOB_STOP(_jid, _job, ...) \
    job_sig_str(_jid, SIGSTOP, _job, (bool){__VA_ARGS__})
#define JOB_TERM(_jid, _job, ...) \
    job_sig_str(_jid, SIGTERM, _job, (bool){__VA_ARGS__})
#define JOB_TSTP(_jid, _job, ...) \
    job_sig_str(_jid, SIGTSTP, _job, (bool){__VA_ARGS__})
#define JOB_TTIN(_jid, _job, ...) \
    job_sig_str(_jid, SIGTTIN, _job, (bool){__VA_ARGS__})
#define JOB_INT(_jid, _job, ...) \
    job_sig_str(_jid, SIGINT, _job, (bool){__VA_ARGS__})

char *assert_fail_msg(bool hl);

char *job_jid_str(int jid, bool no_jid, char *status);
char *job_status_str(int jid, int type, char *job, bool print_jid);
char *job_sig_str(int jid, int signo, char *job, bool print_jid);
char *job_exit_str(int jid, int signo, char *job, bool print_jid);

bool verify_bytes(const char *str);
bool verify_kill(int sig, const char *name);
bool verify_pstate(const char *name, const char *state);
bool verify_termios(struct termios exp);
bool verify_term(char **lines, int crow, int ccol, bool attr);

#define PTY_TEST_FAIL(header, fmt, ...) \
    do { \
        test_push_err(fmt __VA_OPT__(,) __VA_ARGS__); \
        test->fail_line = __LINE__; \
        test_log(header, "%s:%d:%s", test->test_file, test->fail_line, \
            test->fail_msg.cstr); \
        TEST_FAIL(); \
    } while (false)

#define LN(...) (char *[]){ __VA_ARGS__, NULL }

#define do_assert_term(_row, _col, _attr, ...) \
    do { \
        test_log("ASSERT", "starting\n"); \
        if (!verify_term(LN(__VA_ARGS__), _row, _col, _attr)) { \
            test_log("ASSERT", "timeout: %s", assert_fail_msg(_attr)); \
            PTY_TEST_FAIL("ASSERT", "assertion timed out",); \
        } \
        vt_take_snap(); \
    } while (false)

#define assert_term(_row, _col, ...) \
    do { \
        do_assert_term(_row, _col, false, __VA_ARGS__); \
    } while (false)

#define assert_term_attr(_row, _col, ...) \
    do { \
        do_assert_term(_row, _col, true, __VA_ARGS__); \
    } while (false)

#define assert_term_attr_clear(_row, _col, ...) \
    do { \
        do_assert_term(_row, _col, true, __VA_ARGS__); \
        vt_send_ch('l', VTERM_MOD_CTRL); \
    } while (false)

#define assert_term_clear(_row, _col, ...) \
    do { \
        do_assert_term(_row, _col, false, __VA_ARGS__); \
        vt_send_ch('l', VTERM_MOD_CTRL); \
    } while (false)

#define assert_bytes(str) \
    do { \
        if (!verify_bytes(str)) \
            PTY_TEST_FAIL("ASSERT", "verify_bytes: failed to find " #str); \
    } while (false)

#define assert_kill(_sig, _name) \
    do { \
        if (!verify_kill(_sig, _name)) \
            PTY_TEST_FAIL("ASSERT", "verify_kill: failed to kill " #_name); \
    } while (false)

#define assert_pstate(name, state) \
    do { \
        if (!verify_pstate(name, state)) \
            PTY_TEST_FAIL("ASSERT", "verify_pstate: " #name " not in " #state); \
    } while (false)

#define assert_termios(exp) \
    do { \
        if (!verify_termios(exp)) \
            PTY_TEST_FAIL("ASSERT", "verify_termios: timed out"); \
    } while (false)

#endif
