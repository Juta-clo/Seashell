#include "t_harness.h" // IWYU pragma: keep
#include "t_fixture.h"
#include "unity_fixture.h"
#include "t_assert.h"

TEST_GROUP(ulimit);

/************ Fixture ************/

TEST_SETUP(ulimit) {
    test_setup("./sea", "--clean");
    assert_term(0, 2, PROMPT);
}

TEST_TEAR_DOWN(ulimit) {
    test_teardown();
}

/************ Tests ************/

// NOLINTBEGIN(bugprone-suspicious-missing-comma)

TEST(ulimit, displaying_and_setting_a_limit) {
    vt_send_str("ulimit -c 10000\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "ulimit -c 10000",
        PROMPT
    );

    vt_send_str("ulimit -c\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "ulimit -c",
        "10000",
        PROMPT
    );
}

TEST(ulimit, attempt_to_increase_hard_limit) {
    vt_send_str("ulimit -H -e 0; echo $?\n"); /* make sure its less */
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "ulimit -H -e 0; echo $?",
        "0",
        PROMPT
    );

    vt_send_str("ulimit -H -e 1; echo $?\n"); /* make sure its less */
    assert_term_clear(3, PROMPT_LEN,
        PROMPT "ulimit -H -e 1; echo $?",
        "ulimit: setting limit: nice priority ceiling: Operation not permitted",
        "1",
        PROMPT
    );
}

TEST(ulimit, passing_no_args_prints_fsize_limit) {
    vt_send_str("ulimit -f 67108864\n");
    assert_term_clear(1, PROMPT_LEN,
        PROMPT "ulimit -f 67108864",
        PROMPT
    );

    vt_send_str("ulimit\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "ulimit",
        "67108864",
        PROMPT
    );
}

TEST(ulimit, passing_bad_argument_combinations) {
    char *str = PROMPT
        "ulimit -a -n || ulimit -a 1000 || ulimit -n -c || "
        "ulimit -n -a || ulimit -n 1000 1000 || " "ulimit -S -H || "
        "ulimit -n 100000000000000000000"
        "; echo $?";

    vt_send_str(&str[2]);
    vt_send_str("\n");
    assert_term_clear(9, PROMPT_LEN,
        str,
        "ulimit: conflicting options: -a and -n",
        "ulimit: unexpected arguments found",
        "ulimit: conflicting options: -c and -n",
        "ulimit: conflicting options: -a and -n",
        "ulimit: unexpected arguments found",
        "ulimit: conflicting options: -H and -S",
        "ulimit: invalid number: 100000000000000000000",
        "1",
        PROMPT
    );
}

TEST(ulimit, setting_unlimited_resource_limit) {
    vt_send_str("ulimit 67108864; ulimit\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "ulimit 67108864; ulimit",
        "67108864",
        PROMPT
    );

    vt_send_str("ulimit -f unlimited; ulimit\n");
    assert_term_clear(2, PROMPT_LEN,
        PROMPT "ulimit -f unlimited; ulimit",
        "unlimited",
        PROMPT
    );
}

// NOLINTEND(bugprone-suspicious-missing-comma)

/************ Test runner ************/

TEST_GROUP_RUNNER(ulimit) {
    RUN_TEST_CASE(ulimit, displaying_and_setting_a_limit);
    RUN_TEST_CASE(ulimit, attempt_to_increase_hard_limit);
    RUN_TEST_CASE(ulimit, passing_no_args_prints_fsize_limit);
    RUN_TEST_CASE(ulimit, passing_bad_argument_combinations);
    RUN_TEST_CASE(ulimit, setting_unlimited_resource_limit);
}
