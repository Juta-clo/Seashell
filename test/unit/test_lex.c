#include "unity.h"
#include "lexer.h"

/************ Shared utils ************/

#define I(_i) _i
#define N(_n) _n
#define IO(_io) _io

#define EXP_DA(DA_T, ELEM_T, ...) \
    ((DA_T){ \
        .data = (ELEM_T[]) { __VA_ARGS__ }, \
        .size = sizeof((ELEM_T[]) { __VA_ARGS__ }) / sizeof(ELEM_T) \
     })

#define PART(_start, _quote, _i, _n) \
    ((lx_part){ \
        .start = _start, \
        .quote = _quote, \
        .i = _i, \
        .n = _n, \
    })

#define PARTS(...) \
    EXP_DA(da_part, lx_part, __VA_ARGS__)

#define OP(_kind, _i, _n) \
    ((lx_tok){ \
        .kind = _kind, \
        .i = _i, \
        .n = _n, \
    })

#define IO_NUM(_io_num, _i, _n) \
    ((lx_tok){ \
        .kind = LX_TOK_IO_NUM, \
        .i = _i, \
        .n = _n, \
        .io_num = _io_num \
    })

#define WORD_SP(_i, _n, _spec, _start) \
    ((lx_tok){ \
        .kind = LX_TOK_TEXT, \
        .spec = _spec, \
        .i = _i, \
        .n = _n, \
        .parts = PARTS(PART(_start, LX_Q_NONE, _i, _n)), \
    })

#define WORD_SP_SIMPLE(_i, _n, _start) \
    ((lx_tok){ \
        .kind = LX_TOK_TEXT, \
        .spec = LX_SP_SIMPLE, \
        .i = _i, \
        .n = _n, \
        .parts = PARTS(PART(_start, LX_Q_NONE, _i, _n)), \
    })

#define WORD(_i, _n, ...) \
    ((lx_tok){ \
        .kind = LX_TOK_TEXT, \
        .spec = LX_SP_NONE, \
        .i = _i, \
        .n = _n, \
        .parts = PARTS(__VA_ARGS__), \
    })

#define WORD_SIMPLE(_start, _i, _n) \
    WORD_SP_SIMPLE(_i, _n, _start)

#define WORD_DOUBLE(_start, _i, _n) \
    WORD(_i, _n, PART(_start, LX_Q_DOUBLE, _i + 1, _n - 1))

#define WORD_SINGLE(_start, _i, _n) \
    WORD(_i, _n, PART(_start, LX_Q_SINGLE, _i + 1, _n - 1))

#define SPEC_IF(_i, _n) \
    WORD_SP(_i, _n, LX_SP_IF, "if")

#define SPEC_ELSE(_i, _n) \
    WORD_SP(_i, _n, LX_SP_ELSE, "else")

#define SPEC_WHILE(_i, _n) \
    WORD_SP(_i, _n, LX_SP_WHILE, "while")

#define SPEC_FOR(_i, _n) \
    WORD_SP(_i, _n, LX_SP_FOR, "for")

#define SPEC_NEGATE(_i, _n) \
    WORD_SP(_i, _n, LX_SP_NEGATE, "!")

#define SPEC_SWITCH(_i, _n) \
    WORD_SP(_i, _n, LX_SP_SWITCH, "switch")

#define SPEC_CASE(_i, _n) \
    WORD_SP(_i, _n, LX_SP_CASE, "case")

#define SPEC_IN(_i, _n) \
    WORD_SP(_i, _n, LX_SP_IN, "in")

#define TOKS(...) \
    EXP_DA(da_tok, lx_tok, __VA_ARGS__)

#define STRINGIFY(str) #str

static void validate_part(const lx_part *exp, const lx_part *act) {
    TEST_ASSERT_EQUAL(exp->quote, act->quote);
    TEST_ASSERT_EQUAL_size_t(exp->n, SPANLEN(act));
    TEST_ASSERT_EQUAL_STRING_LEN(exp->start, act->start, exp->n);

    TEST_ASSERT_EQUAL_INT(exp->i, act->i);
    TEST_ASSERT_EQUAL_INT(exp->n, act->n);
}

static void validate_tok(const lx_tok *exp, const lx_tok *act) {
    TEST_ASSERT_EQUAL(exp->kind, act->kind);
    TEST_ASSERT_EQUAL(exp->i, act->i);
    TEST_ASSERT_EQUAL(exp->n, act->n);

    if (exp->kind == LX_TOK_TEXT) {
        TEST_ASSERT_EQUAL_size_t(exp->parts.size, act->parts.size);
        TEST_ASSERT_EQUAL(exp->spec, act->spec);

        for (size_t i = 0; i < exp->parts.size; ++i) {
            const lx_part *exp_part = &exp->parts.data[i];
            const lx_part *act_part = &act->parts.data[i];

            validate_part(exp_part, act_part);
        }
    } else if (exp->kind == LX_TOK_IO_NUM) {
        TEST_ASSERT_EQUAL_INT(exp->io_num, act->io_num);
    }
}

static lx_tok tok;

static void validate(const char *cmd, const da_tok *exp, int status) {
    lx_lex l = lx_create(cmd, strlen(cmd));

    for (size_t i = 0; i < exp->size; ++i) {
        int act_status = lx_next(&l, &tok);

        if (i == exp->size - 1) {
            TEST_ASSERT_EQUAL_INT(status, act_status);
        } else {
            TEST_ASSERT_EQUAL_INT(LX_OK, act_status);
        }

        TEST_ASSERT_NOT_EQUAL_INT(LX_TOK_EOF, tok.kind);

        validate_tok(&exp->data[i], &tok);
        lx_tok_free(&tok);
    }

    lx_tok_free(&tok);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_next(&l, &tok));
    TEST_ASSERT_EQUAL_INT(LX_TOK_EOF, tok.kind);
}

static void validate_ok(const char *cmd, const da_tok *exp) {
    validate(cmd, exp, LX_OK);
}

static void validate_fail(const char *cmd, const da_tok *exp, int status) {
    validate(cmd, exp, status);
}

void setUp(void) {
    tok = (lx_tok){0};
}

void tearDown(void) {
    lx_tok_free(&tok);
}

void test_failure_cases(void) {
    da_tok exp = TOKS(WORD_SIMPLE("\\", I(0), N(1)));
    validate_fail("\\", &exp, LX_ERREMPTYESC);

    exp = TOKS(
        OP(LX_TOK_PIPE, I(0), N(1)),
        WORD_SIMPLE("\\", I(1), N(1))
    );
    validate_fail("|\\", &exp, LX_ERREMPTYESC);

    exp = TOKS(WORD_SIMPLE("\\", I(1), N(1)));
    validate_fail(" \\", &exp, LX_ERREMPTYESC);

    exp = TOKS(WORD_SIMPLE("a\\", I(0), N(2)));
    validate_fail("a\\", &exp, LX_ERREMPTYESC);

    exp = TOKS(
        WORD(I(0), N(1), PART("", LX_Q_DOUBLE, I(1), N(0)))
    );
    validate_fail("\"", &exp, LX_ERRNOENDQUOTE);

    exp = TOKS(
        WORD(I(0), N(1), PART("", LX_Q_SINGLE, I(1), N(0)))
    );
    validate_fail("'", &exp, LX_ERRNOENDQUOTE);
}

void test_all_operators(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_AND_IF,   I(0), N(2)),
        OP(LX_TOK_OR_IF,    I(2), N(2)),
        OP(LX_TOK_PIPE,     I(4), N(1)),
        OP(LX_TOK_AMPER,    I(5), N(1)),
        OP(LX_TOK_RDR_IN,   I(6), N(1)),
        OP(LX_TOK_APPEND,   I(8), N(2)),
        OP(LX_TOK_RDR_OUT,  I(10), N(1)),
        OP(LX_TOK_FD_IN,    I(11), N(2)),
        OP(LX_TOK_FD_OUT,   I(13), N(2)),
        OP(LX_TOK_RDR_EXCL, I(15), N(2)),
        OP(LX_TOK_RDR_IO,   I(17), N(2)),
    );

    validate_ok("&&|||&< >>><&>&>?<>", &exp);
}

void test_shell_usage(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("solaar", I(0), N(6)),
        WORD_SIMPLE("show", I(7), N(4)),
        OP(LX_TOK_RDR_OUT, I(12), N(1)),
        WORD(I(14), N(13),
            PART("weird file", LX_Q_DOUBLE, I(15), N(10)),
            PART("3", LX_Q_NONE, I(26), N(1)),
        ),
        OP(LX_TOK_AMPER, I(27), N(1)),
        WORD_SIMPLE("cat", I(29), N(3)),
        WORD_SIMPLE("./file.txt", I(33), N(10)),
    );

    validate_ok("solaar show > \"weird file\"3& cat ./file.txt", &exp);
}

void test_quotes_galore(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("echo", I(0), N(4)),
        WORD(I(5), N(2), PART("", LX_Q_SINGLE, I(6), N(0))),
        WORD(I(8), N(2), PART("", LX_Q_DOUBLE, I(9), N(0))),
        WORD(I(11), N(4),
            PART("a", LX_Q_NONE, I(11), N(1)),
            PART("", LX_Q_SINGLE, I(13), N(0)),
            PART("b", LX_Q_NONE, I(14), N(1)),
        ),
        WORD(I(16), N(4),
            PART("c", LX_Q_NONE, I(16), N(1)),
            PART("", LX_Q_DOUBLE, I(18), N(0)),
            PART("d", LX_Q_NONE, I(19), N(1)),
        ),
    );

    validate_ok("echo '' \"\" a''b c\"\"d", &exp);
}

void test_whitespace_only(void) {
    da_tok exp = TOKS();

    validate_ok(" ", &exp);
}

void test_operator_single(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_PIPE, I(0), N(1)),
    );

    validate_ok("|", &exp);
}

void test_operator_multiple(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_PIPE, I(0), N(1)),
        OP(LX_TOK_AMPER, I(1), N(1)),
    );

    validate_ok("|&", &exp);
}

void test_operator_before_word(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_PIPE, I(0), N(1)),
        WORD_SIMPLE("a", I(1), N(1)),
    );

    validate_ok("|a", &exp);
}

void test_operator_before_space(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_PIPE, I(0), N(1)),
    );

    validate_ok("| ", &exp);
}

void test_operator_after_space(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_PIPE, I(1), N(1)),
    );

    validate_ok(" |", &exp);
}

void test_operator_two_char_op(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_APPEND, I(0), N(2)),
    );

    validate_ok(">>", &exp);
}

void test_operator_two_char_op_before_word(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_APPEND, I(0), N(2)),
        WORD_SIMPLE("a", I(2), N(1)),
    );

    validate_ok(">>a", &exp);
}

void test_operator_two_char_op_after_word(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("a", I(0), N(1)),
        OP(LX_TOK_APPEND, I(1), N(2)),
    );

    validate_ok("a>>", &exp);
}

void test_operator_two_char_op_before_op(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_APPEND, I(0), N(2)),
        OP(LX_TOK_PIPE, I(2), N(1)),
    );

    validate_ok(">>|", &exp);
}

void test_operator_two_char_op_after_op(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_PIPE, I(0), N(1)),
        OP(LX_TOK_APPEND, I(1), N(2)),
    );

    validate_ok("|>>", &exp);
}

void test_operator_two_char_op_before_whitespace(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_APPEND, I(0), N(2)),
    );

    validate_ok(">> ", &exp);
}

void test_operator_two_char_op_after_whitespace(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_APPEND, I(1), N(2)),
    );

    validate_ok(" >>", &exp);
}

void test_operator_left_and_right_paren(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_LPAREN, I(0), N(1)),
        OP(LX_TOK_RPAREN, I(1), N(1)),
        OP(LX_TOK_RPAREN, I(2), N(1)),
        OP(LX_TOK_LPAREN, I(3), N(1)),
    );

    validate_ok("())(", &exp);
}

void test_word_single_letter(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("a", I(0), N(1)),
    );

    validate_ok("a", &exp);
}

void test_word_multiple_letter(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("ab", I(0), N(2)),
    );

    validate_ok("ab", &exp);
}

void test_word_before_operator(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("a", I(0), N(1)),
        OP(LX_TOK_PIPE, I(1), N(1)),
    );

    validate_ok("a|", &exp);
}

void test_word_before_space(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("a", I(0), N(1)),
    );

    validate_ok("a ", &exp);
}

void test_word_after_space(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("a", I(1), N(1)),
    );

    validate_ok(" a", &exp);
}

void test_backslash_after_backslash(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("\\\\", I(0), N(2)),
    );

    validate_ok("\\\\", &exp);
}

void test_backslash_before_operator(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("\\|", I(0), N(2)),
    );

    validate_ok("\\|", &exp);
}

void test_backslash_before_whitespace(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("\\ ", I(0), N(2)),
    );

    validate_ok("\\ ", &exp);
}

void test_backslash_before_word(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("\\a", I(0), N(2)),
    );

    validate_ok("\\a", &exp);
}

void test_double_quote_empty(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(2), PART("", LX_Q_DOUBLE, I(1), N(0))),
    );

    validate_ok("\"\"", &exp);
}

void test_double_quote_word(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(3), PART("a", LX_Q_DOUBLE, I(1), N(1))),
    );

    validate_ok("\"a\"", &exp);
}

void test_double_quote_operator(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(3), PART("|", LX_Q_DOUBLE, I(1), N(1))),
    );

    validate_ok("\"|\"", &exp);
}

void test_double_quote_whitespace(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(3), PART(" ", LX_Q_DOUBLE, I(1), N(1))),
    );

    validate_ok("\" \"", &exp);
}

void test_double_quote_escaped_quote(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(4),
            PART("\\\"", LX_Q_DOUBLE, I(1), N(2))
        ),
    );

    validate_ok("\"\\\"\"", &exp);
}

void test_single_quote_empty(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(2), PART("", LX_Q_SINGLE, I(1), N(0))),
    );

    validate_ok("''", &exp);
}

void test_single_quote_word(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(3), PART("a", LX_Q_SINGLE, I(1), N(1))),
    );

    validate_ok("'a'", &exp);
}

void test_single_quote_operator(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(3), PART("|", LX_Q_SINGLE, I(1), N(1))),
    );

    validate_ok("'|'", &exp);
}

void test_single_quote_whitespace(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(3), PART(" ", LX_Q_SINGLE, I(1), N(1))),
    );

    validate_ok("' '", &exp);
}

void test_single_quote_backslash(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(3), PART("\\", LX_Q_SINGLE, I(1), N(1))),
    );

    validate_ok("'\\'", &exp);
}

void test_part_none_then_double(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(4),
            PART("a", LX_Q_NONE, I(0), N(1)),
            PART("b", LX_Q_DOUBLE, I(2), N(1)),
        ),
    );

    validate_ok("a\"b\"", &exp);
}

void test_part_double_then_none(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(4),
            PART("a", LX_Q_DOUBLE, I(1), N(1)),
            PART("b", LX_Q_NONE, I(3), N(1)),
        ),
    );

    validate_ok("\"a\"b", &exp);
}

void test_part_double_then_double(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(6),
            PART("a", LX_Q_DOUBLE, I(1), N(1)),
            PART("b", LX_Q_DOUBLE, I(4), N(1)),
        ),
    );

    validate_ok("\"a\"\"b\"", &exp);
}

void test_part_none_then_single(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(4),
            PART("a", LX_Q_NONE, I(0), N(1)),
            PART("b", LX_Q_SINGLE, I(2), N(1)),
        ),
    );

    validate_ok("a'b'", &exp);
}

void test_part_single_then_none(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(4),
            PART("a", LX_Q_SINGLE, I(1), N(1)),
            PART("b", LX_Q_NONE, I(3), N(1)),
        ),
    );

    validate_ok("'a'b", &exp);
}

void test_part_single_then_single(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(6),
            PART("a", LX_Q_SINGLE, I(1), N(1)),
            PART("b", LX_Q_SINGLE, I(4), N(1)),
        ),
    );

    validate_ok("'a''b'", &exp);
}

void test_part_double_then_single(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(6),
            PART("a", LX_Q_DOUBLE, I(1), N(1)),
            PART("b", LX_Q_SINGLE, I(4), N(1)),
        ),
    );

    validate_ok("\"a\"'b'", &exp);
}

void test_part_single_then_double(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(6),
            PART("a", LX_Q_SINGLE, I(1), N(1)),
            PART("b", LX_Q_DOUBLE, I(4), N(1)),
        ),
    );

    validate_ok("'a'\"b\"", &exp);
}

void test_io_number_tokens_only_created_before_redirect(void) {
    da_tok exp = TOKS(
        IO_NUM(IO(123), I(0), N(3)),
        OP(LX_TOK_RDR_OUT, I(3), N(1)),
        OP(LX_TOK_RDR_OUT, I(5), N(1)),
        WORD_SIMPLE("123", I(6), N(3)),
        IO_NUM(IO(12), I(10), N(2)),
        OP(LX_TOK_RDR_OUT, I(12), N(1)),
        WORD_SIMPLE("34", I(13), N(2)),
        WORD(I(16), N(5), PART("123", LX_Q_DOUBLE, I(17), N(3))),
        OP(LX_TOK_RDR_OUT, I(21), N(1)),
        OP(LX_TOK_RDR_OUT, I(23), N(1)),
        WORD(I(24), N(5), PART("123", LX_Q_DOUBLE, I(25), N(3))),
    );

    validate_ok("123> >123 12>34 \"123\"> >\"123\"", &exp);
}

void test_io_number_that_overflows_integer(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("2147483648", I(0), N(10)),
        OP(LX_TOK_RDR_OUT, I(10), N(1)),
    );

    validate_ok("2147483648>", &exp);
}

void test_signed_io_numbers_are_rejected(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("-1", I(0), N(2)),
        OP(LX_TOK_RDR_OUT, I(2), N(1)),
        WORD_SIMPLE("+1", I(4), N(2)),
        OP(LX_TOK_RDR_OUT, I(6), N(1)),
    );

    validate_ok("-1> +1>", &exp);
}

void test_redirect_in_with_arbitrary_io_numbers(void) {
    da_tok exp = TOKS(
        IO_NUM(IO(1), I(0), N(1)),
        OP(LX_TOK_RDR_IN, I(1), N(1)),
        WORD_SIMPLE("file", I(2), N(4)),
        IO_NUM(IO(2), I(7), N(1)),
        OP(LX_TOK_RDR_IN, I(8), N(1)),
        WORD_SIMPLE("999", I(10), N(3))
    );

    validate_ok("1<file 2< 999", &exp);
}

void test_fd_duplication(void) {
    da_tok exp = TOKS(
        IO_NUM(IO(1), I(0), N(1)),
        OP(LX_TOK_FD_OUT, I(1), N(2)),
        IO_NUM(IO(25), I(3), N(2)),
        OP(LX_TOK_FD_IN, I(5), N(2)),
        IO_NUM(IO(8), I(7), N(1)),
        OP(LX_TOK_RDR_OUT, I(8), N(1)),
        IO_NUM(IO(5), I(9), N(1)),
        OP(LX_TOK_FD_IN, I(10), N(2)),
        WORD_SIMPLE("8", I(12), N(1)),
    );

    validate_ok("1>&25<&8>5<&8", &exp);
}

void test_word_after_fd_duplication_token(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_FD_OUT, I(0), N(2)),
        WORD_SIMPLE("hello", I(2), N(5))
    );

    validate_ok(">&hello", &exp);
}

void test_white_space_between_fd_out_and_io_number(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_FD_OUT, I(0), N(2)),
        WORD_SIMPLE("123", I(5), N(3))
    );

    validate_ok(">&   123", &exp);
}

void test_operator_token_spans_are_preserved(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_PIPE, I(0), N(1)),
        OP(LX_TOK_FD_IN, I(2), N(2)),
        OP(LX_TOK_AND_IF, I(5), N(2)),
        OP(LX_TOK_PIPE, I(7), N(1)),
        OP(LX_TOK_AND_IF, I(8), N(2)),
        OP(LX_TOK_OR_IF, I(10), N(2)),
    );

    validate_ok("| <& &&|&&||", &exp);
}

void test_word_token_span_is_preserved(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(7),
            PART("a", LX_Q_NONE, I(0), N(1)),
            PART("b", LX_Q_DOUBLE, I(2), N(1)),
            PART("c", LX_Q_SINGLE, I(5), N(1)),
        ),
        WORD_SIMPLE("abc", I(8), N(3))
    );

    validate_ok("a\"b\"'c' abc", &exp);
}

void test_mixed_operators_and_tokens_span_preservation(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("abc", I(0), N(3)),
        WORD_SIMPLE("123", I(4), N(3)),
        OP(LX_TOK_OR_IF, I(7), N(2)),
        WORD(I(9), N(6),
            PART("ab", LX_Q_SINGLE, I(10), N(2)),
            PART("cd", LX_Q_NONE, I(13), N(2)),
        ),
        OP(LX_TOK_AMPER, I(15), N(1))
    );

    validate_ok("abc 123||'ab'cd&", &exp);
}

void test_unfinished_parts_are_completed(void) {
    da_tok exp = TOKS(
        WORD_DOUBLE("abc", I(0), N(4)),
    );

    validate_fail("\"abc", &exp, LX_ERRNOENDQUOTE);
}

void test_command_substitution_recognized(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("$(abc)", I(0), N(6)),
    );

    validate_ok("$(abc)", &exp);
}

void test_command_substitution_after_word(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("echo", I(0), N(4)),
        WORD_SIMPLE("$(abc)", I(5), N(6)),
    );

    validate_ok("echo $(abc)", &exp);
}

void test_command_substitution_incomplete(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("$(abc", I(0), N(5)),
    );

    validate_fail("$(abc", &exp, LX_ERRMISSINGDLIM);
}

void test_command_substitution_after_string(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(11),
            PART("foo", LX_Q_SINGLE, I(1), N(3)),
            PART("$(bar)", LX_Q_NONE, I(5), N(6)),
        ),
    );

    validate_ok("'foo'$(bar)", &exp);
}

void test_command_substitution_before_string(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(11),
            PART("$(bar)", LX_Q_NONE, I(0), N(6)),
            PART("foo", LX_Q_SINGLE, I(7), N(3)),
        ),
    );

    validate_ok("$(bar)'foo'", &exp);
}

void test_command_substitution_after_command_substitution(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("$(foo)$(bar)", I(0), N(12)),
    );

    validate_ok("$(foo)$(bar)", &exp);
}

void test_quoted_cmdsub_with_nested_quotes(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(23),
            PART("foo", LX_Q_SINGLE, I(1), N(3)),
            PART("$(echo \"baz\")", LX_Q_DOUBLE, I(6), N(13)),
            PART("bee", LX_Q_NONE, I(20), N(3)),
        ),
    );

    validate_ok("'foo'\"$(echo \"baz\")\"bee", &exp);
}

void test_command_substitution_in_double_quotes(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(8),
            PART("$(abc)", LX_Q_DOUBLE, I(1), N(6)),
        ),
    );

    validate_ok("\"$(abc)\"", &exp);
}

void test_process_substitution_recognized(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("<(abc)", I(0), N(6)),
    );

    validate_ok("<(abc)", &exp);
}

void test_process_substitution_after_word(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("echo", I(0), N(4)),
        WORD_SIMPLE("<(abc)", I(5), N(6)),
    );

    validate_ok("echo <(abc)", &exp);
}

void test_process_substitution_incomplete(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("<(abc", I(0), N(5)),
    );

    validate_fail("<(abc", &exp, LX_ERRMISSINGDLIM);
}

void test_process_substitution_after_string(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(11),
            PART("foo", LX_Q_SINGLE, I(1), N(3)),
            PART("<(bar)", LX_Q_NONE, I(5), N(6)),
        ),
    );

    validate_ok("'foo'<(bar)", &exp);
}

void test_process_substitution_before_string(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(11),
            PART("<(bar)", LX_Q_NONE, I(0), N(6)),
            PART("foo", LX_Q_SINGLE, I(7), N(3)),
        ),
    );

    validate_ok("<(bar)'foo'", &exp);
}

void test_process_substitution_after_process_substitution(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("<(foo)<(bar)", I(0), N(12)),
    );

    validate_ok("<(foo)<(bar)", &exp);
}

void test_process_substitution_in_double_quotes(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(8),
            PART("<(abc)", LX_Q_DOUBLE, I(1), N(6)),
        ),
    );

    validate_ok("\"<(abc)\"", &exp);
}

void test_process_substitution_and_command_substitution(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("<(abc)$(def)", I(0), N(12)),
    );

    validate_ok("<(abc)$(def)", &exp);
}

void test_semi_colon_operator(void) {
    da_tok exp = TOKS(
        WORD_SIMPLE("a", I(0), N(1)),
        OP(LX_TOK_SEMI, I(1), N(1)),
        WORD_SIMPLE("b", I(3), N(1)),
        OP(LX_TOK_SEMI, I(4), N(1)),
        OP(LX_TOK_AMPER, I(5), N(1)),
        OP(LX_TOK_SEMI, I(6), N(1)),
        OP(LX_TOK_APPEND, I(7), N(2)),
        OP(LX_TOK_SEMI, I(9), N(1)),
    );

    validate_ok("a; b;&;>>;", &exp);
}

void test_left_and_right_brace_operators(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_LBRACE, I(0), N(1)),
        WORD_SIMPLE("a", I(1), N(1)),
        OP(LX_TOK_RBRACE, I(2), N(1)),
        OP(LX_TOK_LBRACE, I(3), N(1)),
        OP(LX_TOK_RDR_OUT, I(4), N(1)),
        OP(LX_TOK_LBRACE, I(5), N(1)),
        OP(LX_TOK_RBRACE, I(6), N(1)),
        OP(LX_TOK_APPEND, I(7), N(2)),
        OP(LX_TOK_RBRACE, I(9), N(1)),
    );

    validate_ok("{a}{>{}>>}", &exp);
}

void test_special_words_are_is_classified(void) {
    da_tok exp = TOKS(
        SPEC_IF(I(0), N(2)),
        SPEC_WHILE(I(3), N(5)),
        SPEC_FOR(I(9), N(3)),
        SPEC_ELSE(I(13), N(4)),
        SPEC_NEGATE(I(18), N(1)),
        SPEC_CASE(I(20), N(4)),
        SPEC_SWITCH(I(25), N(6)),
        SPEC_IN(I(32), N(2)),
    );

    validate_ok("if while for else ! case switch in", &exp);
}

void test_special_word_not_classified_if_multiple_parts(void) {
    da_tok exp = TOKS(
        WORD(I(0), N(4),
            PART("i", LX_Q_NONE, I(0), N(1)),
            PART("f", LX_Q_SINGLE, I(2), N(1))
        ),
    );

    validate_ok("i'f'", &exp);
}

void test_newline_ending_comment_is_preserved(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_PIPE, I(0), N(1)),
        OP(LX_TOK_NL,   I(11), N(1)),
        OP(LX_TOK_PIPE, I(12), N(1)),
    );

    validate_ok("| # comment\n|", &exp);
}

void test_leading_and_trailing_newlines_are_preserved(void) {
    da_tok exp = TOKS(
        OP(LX_TOK_NL,   I(0), N(1)),
        OP(LX_TOK_NL,   I(1), N(1)),
        OP(LX_TOK_PIPE, I(2), N(1)),
        OP(LX_TOK_NL,   I(3), N(1)),
        OP(LX_TOK_NL,   I(4), N(1)),
    );

    validate_ok("\n\n|\n\n", &exp);
}

void test_token_peeking(void) {
    lx_kind type;

    lx_lex l = lx_create("|&>>||", 6);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_peek(&l, 1, &type));
    TEST_ASSERT_EQUAL_INT(LX_TOK_PIPE, type);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_peek(&l, 2, &type));
    TEST_ASSERT_EQUAL_INT(LX_TOK_AMPER, type);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_peek(&l, 1, &type));
    TEST_ASSERT_EQUAL_INT(LX_TOK_PIPE, type);

    TEST_ASSERT_EQUAL_INT(LX_OK, lx_next(&l, &tok));
    TEST_ASSERT_EQUAL_INT(LX_TOK_PIPE, tok.kind);
    lx_tok_free(&tok);

    l = lx_create("|", 1);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_peek(&l, 1, &type));
    TEST_ASSERT_EQUAL_INT(LX_TOK_PIPE, type);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_peek(&l, 2, &type));
    TEST_ASSERT_EQUAL_INT(LX_TOK_EOF, type);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_peek(&l, 1, &type));
    TEST_ASSERT_EQUAL_INT(LX_TOK_PIPE, type);

    l = lx_create("|", 1);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_next(&l, &tok));
    TEST_ASSERT_EQUAL_INT(LX_TOK_PIPE, tok.kind);
    lx_tok_free(&tok);

    TEST_ASSERT_EQUAL_INT(LX_OK, lx_peek(&l, 1, &type));
    TEST_ASSERT_EQUAL_INT(LX_TOK_EOF, type);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_peek(&l, 2, &type));
    TEST_ASSERT_EQUAL_INT(LX_TOK_EOF, type);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_peek(&l, 1, &type));
    TEST_ASSERT_EQUAL_INT(LX_TOK_EOF, type);
}


// not needed when using generate_test_runner.rb
int main(void) {
    lx_init();

    UNITY_BEGIN();
    RUN_TEST(test_failure_cases);
    RUN_TEST(test_all_operators);
    RUN_TEST(test_shell_usage);
    RUN_TEST(test_quotes_galore);
    RUN_TEST(test_whitespace_only);
    RUN_TEST(test_operator_single);
    RUN_TEST(test_operator_multiple);
    RUN_TEST(test_operator_before_word);
    RUN_TEST(test_operator_before_space);
    RUN_TEST(test_operator_after_space);
    RUN_TEST(test_operator_two_char_op);
    RUN_TEST(test_operator_two_char_op_before_word);
    RUN_TEST(test_operator_two_char_op_after_word);
    RUN_TEST(test_operator_two_char_op_before_op);
    RUN_TEST(test_operator_two_char_op_after_op);
    RUN_TEST(test_operator_two_char_op_before_whitespace);
    RUN_TEST(test_operator_two_char_op_after_whitespace);
    RUN_TEST(test_operator_left_and_right_paren);
    RUN_TEST(test_word_single_letter);
    RUN_TEST(test_word_multiple_letter);
    RUN_TEST(test_word_before_operator);
    RUN_TEST(test_word_before_space);
    RUN_TEST(test_word_after_space);
    RUN_TEST(test_backslash_after_backslash);
    RUN_TEST(test_backslash_before_operator);
    RUN_TEST(test_backslash_before_whitespace);
    RUN_TEST(test_backslash_before_word);
    RUN_TEST(test_double_quote_empty);
    RUN_TEST(test_double_quote_word);
    RUN_TEST(test_double_quote_operator);
    RUN_TEST(test_double_quote_whitespace);
    RUN_TEST(test_double_quote_escaped_quote);
    RUN_TEST(test_single_quote_empty);
    RUN_TEST(test_single_quote_word);
    RUN_TEST(test_single_quote_operator);
    RUN_TEST(test_single_quote_whitespace);
    RUN_TEST(test_single_quote_backslash);
    RUN_TEST(test_part_none_then_double);
    RUN_TEST(test_part_double_then_none);
    RUN_TEST(test_part_double_then_double);
    RUN_TEST(test_part_none_then_single);
    RUN_TEST(test_part_single_then_none);
    RUN_TEST(test_part_single_then_single);
    RUN_TEST(test_part_double_then_single);
    RUN_TEST(test_part_single_then_double);
    RUN_TEST(test_io_number_tokens_only_created_before_redirect);
    RUN_TEST(test_io_number_that_overflows_integer);
    RUN_TEST(test_signed_io_numbers_are_rejected);
    RUN_TEST(test_redirect_in_with_arbitrary_io_numbers);
    RUN_TEST(test_fd_duplication);
    RUN_TEST(test_word_after_fd_duplication_token);
    RUN_TEST(test_white_space_between_fd_out_and_io_number);
    RUN_TEST(test_operator_token_spans_are_preserved);
    RUN_TEST(test_word_token_span_is_preserved);
    RUN_TEST(test_mixed_operators_and_tokens_span_preservation);
    RUN_TEST(test_unfinished_parts_are_completed);
    RUN_TEST(test_command_substitution_recognized);
    RUN_TEST(test_command_substitution_after_word);
    RUN_TEST(test_command_substitution_incomplete);
    RUN_TEST(test_command_substitution_after_string);
    RUN_TEST(test_command_substitution_before_string);
    RUN_TEST(test_command_substitution_after_command_substitution);
    RUN_TEST(test_quoted_cmdsub_with_nested_quotes);
    RUN_TEST(test_command_substitution_in_double_quotes);
    RUN_TEST(test_process_substitution_recognized);
    RUN_TEST(test_process_substitution_after_word);
    RUN_TEST(test_process_substitution_incomplete);
    RUN_TEST(test_process_substitution_after_string);
    RUN_TEST(test_process_substitution_before_string);
    RUN_TEST(test_process_substitution_after_process_substitution);
    RUN_TEST(test_process_substitution_in_double_quotes);
    RUN_TEST(test_process_substitution_and_command_substitution);
    RUN_TEST(test_semi_colon_operator);
    RUN_TEST(test_left_and_right_brace_operators);
    RUN_TEST(test_special_words_are_is_classified);
    RUN_TEST(test_special_word_not_classified_if_multiple_parts);
    RUN_TEST(test_newline_ending_comment_is_preserved);
    RUN_TEST(test_leading_and_trailing_newlines_are_preserved);
    RUN_TEST(test_token_peeking);
    return UNITY_END();
}
