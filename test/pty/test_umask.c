#include "t_harness.h" // IWYU pragma: keep
#include "t_fixture.h"
#include "unity_fixture.h"
#include "t_assert.h"

TEST_GROUP(umask);

/************ Fixture ************/

TEST_SETUP(umask) {
    test_setup("./sea", "--clean");
    assert_term(0, 2, PROMPT);
}

TEST_TEAR_DOWN(umask) {
    test_teardown();
}

/************ Tests ************/

// NOLINTBEGIN(bugprone-suspicious-missing-comma)

TEST(umask, setting_and_displaying_umask) {
    vt_send_str("umask 0122 && umask; echo $?\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "umask 0122 && umask; echo $?",
        "0122",
        "0",
        PROMPT
    );
}

TEST(umask, setting_umask_with_leading_zeros) {
    vt_send_str("umask 000120 && umask; echo $?\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "umask 000120 && umask; echo $?",
        "0120",
        "0",
        PROMPT
    );
}

TEST(umask, printing_umask_symbolically) {
    vt_send_str("umask 605 && umask -S; echo $?\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "umask 605 && umask -S; echo $?",
        "u=x,g=rwx,o=w",
        "0",
        PROMPT
    );
}

TEST(umask, setting_umask_and_printing_symbolically) {
    vt_send_str("umask -S 713; echo $?\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "umask -S 713; echo $?",
        "u=,g=rw,o=r",
        "0",
        PROMPT
    );
}

TEST(umask, passing_bad_options) {
    vt_send_str("umask hello || umask -x || umask -S 123foo; echo $?\n");
    assert_term(5, PROMPT_LEN,
        PROMPT "umask hello || umask -x || umask -S 123foo; echo $?",
        "umask: invalid mode: hello",
        "umask: invalid option -- 'x'",
        "umask: invalid mode: 123foo",
        "1",
        PROMPT
    );
}

TEST(umask, invalid_mode_arg_does_not_change_umask) {
    vt_send_str("umask 0111 && umask foo || umask\n");
    assert_term(3, PROMPT_LEN,
        PROMPT "umask 0111 && umask foo || umask",
        "umask: invalid mode: foo",
        "0111",
        PROMPT
    );
}

// NOLINTEND(bugprone-suspicious-missing-comma)

/************ Test runner ************/

TEST_GROUP_RUNNER(umask) {
    RUN_TEST_CASE(umask, setting_and_displaying_umask);
    RUN_TEST_CASE(umask, setting_umask_with_leading_zeros);
    RUN_TEST_CASE(umask, printing_umask_symbolically);
    RUN_TEST_CASE(umask, setting_umask_and_printing_symbolically);
    RUN_TEST_CASE(umask, passing_bad_options);
    RUN_TEST_CASE(umask, invalid_mode_arg_does_not_change_umask);
}
