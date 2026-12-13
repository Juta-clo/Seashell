#include <unistd.h>
#include <time.h>
#include <stdlib.h>

#include "unity_fixture.h"
#include "lexer.h"

TEST_GROUP(lexer);

/************ Shared utils ************/

#define I(_i) _i
#define N(_n) _n
#define IO(_io) _io

#define EXP_DA(DA_T, ELEM_T, ...) \
    ((DA_T){ \
        .data = (ELEM_T[]) { __VA_ARGS__ }, \
        .size = sizeof((ELEM_T[]) { __VA_ARGS__ }) / sizeof(ELEM_T) \
     })

#define PART(_raw, _quote, _i, _n) \
    ((lx_part){ \
        .raw = _raw, \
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

#define WORD_SP(_i, _n, _spec, _raw) \
    ((lx_tok){ \
        .kind = LX_TOK_WORD, \
        .spec = _spec, \
        .i = _i, \
        .n = _n, \
        .parts = PARTS(PART(_raw, LX_Q_NONE, _i, _n)), \
    })

#define WORD_SP_SIMPLE(_i, _n, _raw) \
    ((lx_tok){ \
        .kind = LX_TOK_WORD, \
        .spec = LX_SP_SIMPLE, \
        .i = _i, \
        .n = _n, \
        .parts = PARTS(PART(_raw, LX_Q_NONE, _i, _n)), \
    })

#define WORD(_i, _n, ...) \
    ((lx_tok){ \
        .kind = LX_TOK_WORD, \
        .spec = LX_SP_NONE, \
        .i = _i, \
        .n = _n, \
        .parts = PARTS(__VA_ARGS__), \
    })

#define WORD_SIMPLE(_raw, _i, _n) \
    WORD_SP_SIMPLE(_i, _n, _raw)

#define WORD_DOUBLE(_raw, _i, _n) \
    WORD(_i, _n, PART(_raw, LX_Q_DOUBLE, _i + 1, _n - 1))

#define WORD_SINGLE(_raw, _i, _n) \
    WORD(_i, _n, PART(_raw, LX_Q_SINGLE, _i + 1, _n - 1))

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

da_tok actual_tokens;

void validate_part(const lx_part *exp, const lx_part *act) {
    TEST_ASSERT_EQUAL(exp->quote, act->quote);
    TEST_ASSERT_EQUAL_size_t(exp->n, SPANLEN(act));
    TEST_ASSERT_EQUAL_STRING_LEN(exp->raw, act->start, exp->n);

    TEST_ASSERT_EQUAL_STRING(exp->raw, act->raw);
    TEST_ASSERT_EQUAL_INT(exp->i, act->i);
    TEST_ASSERT_EQUAL_INT(exp->n, act->n);
}

void validate_tok(const lx_tok *exp, const lx_tok *act) {
    TEST_ASSERT_EQUAL(exp->kind, act->kind);
    TEST_ASSERT_EQUAL(exp->i, act->i);
    TEST_ASSERT_EQUAL(exp->n, act->n);

    if (exp->kind == LX_TOK_WORD) {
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

void validate_toks(const da_tok *exp, const da_tok *act) {
    TEST_ASSERT_EQUAL_size_t(exp->size, act->size);

    for (size_t i = 0; i < exp->size; ++i) {
        const lx_tok *exp_tok = &exp->data[i];
        const lx_tok *act_tok = &act->data[i];

        validate_tok(exp_tok, act_tok);
    }
}

static lx_tok tok;

void validate(const char *cmd, const da_tok *exp, int status) {
    lx_lex l;
    lx_init(&l, cmd, strlen(cmd));

    for (size_t i = 0; i < exp->size; ++i) {
        int act_status = lx_next(&l, &tok);

        if (i == exp->size - 1) {
            TEST_ASSERT_EQUAL_INT(status, act_status);
        } else {
            TEST_ASSERT_EQUAL_INT(LX_OK, act_status);
        }

        TEST_ASSERT_NOT_EQUAL_INT(LX_TOK_EOF, tok.kind);

        validate_tok(&exp->data[i], &tok);
        lx_free_tok(&tok);
    }

    lx_free_tok(&tok);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_next(&l, &tok));
    TEST_ASSERT_EQUAL_INT(LX_TOK_EOF, tok.kind);
}

void validate_ok(const char *cmd, const da_tok *exp) {
    validate(cmd, exp, LX_OK);
}

void validate_fail(const char *cmd, const da_tok *exp, int status) {
    validate(cmd, exp, status);
}

/************ Fixture ************/

TEST_SETUP(lexer) {
    tok = (lx_tok){0};
}

TEST_TEAR_DOWN(lexer) {
    lx_free_tok(&tok);
}

/************ Tests ************/

TEST(lexer, failure_cases) {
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

TEST(lexer, all_operators) {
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

TEST(lexer, shell_usage) {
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

TEST(lexer, quotes_galore) {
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

TEST(lexer, whitespace_only) {
    da_tok exp = TOKS();

    validate_ok(" ", &exp);
}

TEST(lexer, operator_single) {
    da_tok exp = TOKS(
        OP(LX_TOK_PIPE, I(0), N(1)),
    );

    validate_ok("|", &exp);
}

TEST(lexer, operator_multiple) {
    da_tok exp = TOKS(
        OP(LX_TOK_PIPE, I(0), N(1)),
        OP(LX_TOK_AMPER, I(1), N(1)),
    );

    validate_ok("|&", &exp);
}

TEST(lexer, operator_before_word) {
    da_tok exp = TOKS(
        OP(LX_TOK_PIPE, I(0), N(1)),
        WORD_SIMPLE("a", I(1), N(1)),
    );

    validate_ok("|a", &exp);
}

TEST(lexer, operator_before_space) {
    da_tok exp = TOKS(
        OP(LX_TOK_PIPE, I(0), N(1)),
    );

    validate_ok("| ", &exp);
}

TEST(lexer, operator_after_space) {
    da_tok exp = TOKS(
        OP(LX_TOK_PIPE, I(1), N(1)),
    );

    validate_ok(" |", &exp);
}

TEST(lexer, operator_two_char_op) {
    da_tok exp = TOKS(
        OP(LX_TOK_APPEND, I(0), N(2)),
    );

    validate_ok(">>", &exp);
}

TEST(lexer, operator_two_char_op_before_word) {
    da_tok exp = TOKS(
        OP(LX_TOK_APPEND, I(0), N(2)),
        WORD_SIMPLE("a", I(2), N(1)),
    );

    validate_ok(">>a", &exp);
}

TEST(lexer, operator_two_char_op_after_word) {
    da_tok exp = TOKS(
        WORD_SIMPLE("a", I(0), N(1)),
        OP(LX_TOK_APPEND, I(1), N(2)),
    );

    validate_ok("a>>", &exp);
}

TEST(lexer, operator_two_char_op_before_op) {
    da_tok exp = TOKS(
        OP(LX_TOK_APPEND, I(0), N(2)),
        OP(LX_TOK_PIPE, I(2), N(1)),
    );

    validate_ok(">>|", &exp);
}

TEST(lexer, operator_two_char_op_after_op) {
    da_tok exp = TOKS(
        OP(LX_TOK_PIPE, I(0), N(1)),
        OP(LX_TOK_APPEND, I(1), N(2)),
    );

    validate_ok("|>>", &exp);
}

TEST(lexer, operator_two_char_op_before_whitespace) {
    da_tok exp = TOKS(
        OP(LX_TOK_APPEND, I(0), N(2)),
    );

    validate_ok(">> ", &exp);
}

TEST(lexer, operator_two_char_op_after_whitespace) {
    da_tok exp = TOKS(
        OP(LX_TOK_APPEND, I(1), N(2)),
    );

    validate_ok(" >>", &exp);
}

TEST(lexer, operator_left_and_right_paren) {
    da_tok exp = TOKS(
        OP(LX_TOK_LPAREN, I(0), N(1)),
        OP(LX_TOK_RPAREN, I(1), N(1)),
        OP(LX_TOK_RPAREN, I(2), N(1)),
        OP(LX_TOK_LPAREN, I(3), N(1)),
    );

    validate_ok("())(", &exp);
}

TEST(lexer, word_single_letter) {
    da_tok exp = TOKS(
        WORD_SIMPLE("a", I(0), N(1)),
    );

    validate_ok("a", &exp);
}

TEST(lexer, word_multiple_letter) {
    da_tok exp = TOKS(
        WORD_SIMPLE("ab", I(0), N(2)),
    );

    validate_ok("ab", &exp);
}

TEST(lexer, word_before_operator) {
    da_tok exp = TOKS(
        WORD_SIMPLE("a", I(0), N(1)),
        OP(LX_TOK_PIPE, I(1), N(1)),
    );

    validate_ok("a|", &exp);
}

TEST(lexer, word_before_space) {
    da_tok exp = TOKS(
        WORD_SIMPLE("a", I(0), N(1)),
    );

    validate_ok("a ", &exp);
}

TEST(lexer, word_after_space) {
    da_tok exp = TOKS(
        WORD_SIMPLE("a", I(1), N(1)),
    );

    validate_ok(" a", &exp);
}

TEST(lexer, backslash_after_backslash) {
    da_tok exp = TOKS(
        WORD_SIMPLE("\\\\", I(0), N(2)),
    );

    validate_ok("\\\\", &exp);
}

TEST(lexer, backslash_before_operator) {
    da_tok exp = TOKS(
        WORD_SIMPLE("\\|", I(0), N(2)),
    );

    validate_ok("\\|", &exp);
}

TEST(lexer, backslash_before_whitespace) {
    da_tok exp = TOKS(
        WORD_SIMPLE("\\ ", I(0), N(2)),
    );

    validate_ok("\\ ", &exp);
}

TEST(lexer, backslash_before_word) {
    da_tok exp = TOKS(
        WORD_SIMPLE("\\a", I(0), N(2)),
    );

    validate_ok("\\a", &exp);
}

TEST(lexer, double_quote_empty) {
    da_tok exp = TOKS(
        WORD(I(0), N(2), PART("", LX_Q_DOUBLE, I(1), N(0))),
    );

    validate_ok("\"\"", &exp);
}

TEST(lexer, double_quote_word) {
    da_tok exp = TOKS(
        WORD(I(0), N(3), PART("a", LX_Q_DOUBLE, I(1), N(1))),
    );

    validate_ok("\"a\"", &exp);
}

TEST(lexer, double_quote_operator) {
    da_tok exp = TOKS(
        WORD(I(0), N(3), PART("|", LX_Q_DOUBLE, I(1), N(1))),
    );

    validate_ok("\"|\"", &exp);
}

TEST(lexer, double_quote_whitespace) {
    da_tok exp = TOKS(
        WORD(I(0), N(3), PART(" ", LX_Q_DOUBLE, I(1), N(1))),
    );

    validate_ok("\" \"", &exp);
}

TEST(lexer, double_quote_escaped_quote) {
    da_tok exp = TOKS(
        WORD(I(0), N(4),
            PART("\\\"", LX_Q_DOUBLE, I(1), N(2))
        ),
    );

    validate_ok("\"\\\"\"", &exp);
}

TEST(lexer, single_quote_empty) {
    da_tok exp = TOKS(
        WORD(I(0), N(2), PART("", LX_Q_SINGLE, I(1), N(0))),
    );

    validate_ok("''", &exp);
}

TEST(lexer, single_quote_word) {
    da_tok exp = TOKS(
        WORD(I(0), N(3), PART("a", LX_Q_SINGLE, I(1), N(1))),
    );

    validate_ok("'a'", &exp);
}

TEST(lexer, single_quote_operator) {
    da_tok exp = TOKS(
        WORD(I(0), N(3), PART("|", LX_Q_SINGLE, I(1), N(1))),
    );

    validate_ok("'|'", &exp);
}

TEST(lexer, single_quote_whitespace) {
    da_tok exp = TOKS(
        WORD(I(0), N(3), PART(" ", LX_Q_SINGLE, I(1), N(1))),
    );

    validate_ok("' '", &exp);
}

TEST(lexer, single_quote_backslash) {
    da_tok exp = TOKS(
        WORD(I(0), N(3), PART("\\", LX_Q_SINGLE, I(1), N(1))),
    );

    validate_ok("'\\'", &exp);
}

TEST(lexer, part_none_then_double) {
    da_tok exp = TOKS(
        WORD(I(0), N(4),
            PART("a", LX_Q_NONE, I(0), N(1)),
            PART("b", LX_Q_DOUBLE, I(2), N(1)),
        ),
    );

    validate_ok("a\"b\"", &exp);
}

TEST(lexer, part_double_then_none) {
    da_tok exp = TOKS(
        WORD(I(0), N(4),
            PART("a", LX_Q_DOUBLE, I(1), N(1)),
            PART("b", LX_Q_NONE, I(3), N(1)),
        ),
    );

    validate_ok("\"a\"b", &exp);
}

TEST(lexer, part_double_then_double) {
    da_tok exp = TOKS(
        WORD(I(0), N(6),
            PART("a", LX_Q_DOUBLE, I(1), N(1)),
            PART("b", LX_Q_DOUBLE, I(4), N(1)),
        ),
    );

    validate_ok("\"a\"\"b\"", &exp);
}

TEST(lexer, part_none_then_single) {
    da_tok exp = TOKS(
        WORD(I(0), N(4),
            PART("a", LX_Q_NONE, I(0), N(1)),
            PART("b", LX_Q_SINGLE, I(2), N(1)),
        ),
    );

    validate_ok("a'b'", &exp);
}

TEST(lexer, part_single_then_none) {
    da_tok exp = TOKS(
        WORD(I(0), N(4),
            PART("a", LX_Q_SINGLE, I(1), N(1)),
            PART("b", LX_Q_NONE, I(3), N(1)),
        ),
    );

    validate_ok("'a'b", &exp);
}

TEST(lexer, part_single_then_single) {
    da_tok exp = TOKS(
        WORD(I(0), N(6),
            PART("a", LX_Q_SINGLE, I(1), N(1)),
            PART("b", LX_Q_SINGLE, I(4), N(1)),
        ),
    );

    validate_ok("'a''b'", &exp);
}

TEST(lexer, part_double_then_single) {
    da_tok exp = TOKS(
        WORD(I(0), N(6),
            PART("a", LX_Q_DOUBLE, I(1), N(1)),
            PART("b", LX_Q_SINGLE, I(4), N(1)),
        ),
    );

    validate_ok("\"a\"'b'", &exp);
}

TEST(lexer, part_single_then_double) {
    da_tok exp = TOKS(
        WORD(I(0), N(6),
            PART("a", LX_Q_SINGLE, I(1), N(1)),
            PART("b", LX_Q_DOUBLE, I(4), N(1)),
        ),
    );

    validate_ok("'a'\"b\"", &exp);
}

TEST(lexer, io_number_tokens_only_created_before_redirect) {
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

TEST(lexer, io_number_that_overflows_integer) {
    da_tok exp = TOKS(
        WORD_SIMPLE("2147483648", I(0), N(10)),
        OP(LX_TOK_RDR_OUT, I(10), N(1)),
    );

    validate_ok("2147483648>", &exp);
}

TEST(lexer, signed_io_numbers_are_rejected) {
    da_tok exp = TOKS(
        WORD_SIMPLE("-1", I(0), N(2)),
        OP(LX_TOK_RDR_OUT, I(2), N(1)),
        WORD_SIMPLE("+1", I(4), N(2)),
        OP(LX_TOK_RDR_OUT, I(6), N(1)),
    );

    validate_ok("-1> +1>", &exp);
}

TEST(lexer, redirect_in_with_arbitrary_io_numbers) {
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

TEST(lexer, fd_duplication) {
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

TEST(lexer, word_after_fd_duplication_token) {
    da_tok exp = TOKS(
        OP(LX_TOK_FD_OUT, I(0), N(2)),
        WORD_SIMPLE("hello", I(2), N(5))
    );

    validate_ok(">&hello", &exp);
}

TEST(lexer, white_space_between_fd_out_and_io_number) {
    da_tok exp = TOKS(
        OP(LX_TOK_FD_OUT, I(0), N(2)),
        WORD_SIMPLE("123", I(5), N(3))
    );

    validate_ok(">&   123", &exp);
}

TEST(lexer, operator_token_spans_are_preserved) {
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

TEST(lexer, word_token_span_is_preserved) {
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

TEST(lexer, mixed_operators_and_tokens_span_preservation) {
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

TEST(lexer, unfinished_parts_are_completed) {
    da_tok exp = TOKS(
        WORD_DOUBLE("abc", I(0), N(4)),
    );

    validate_fail("\"abc", &exp, LX_ERRNOENDQUOTE);
}

TEST(lexer, command_substitution_recognized) {
    da_tok exp = TOKS(
        WORD_SIMPLE("$(abc)", I(0), N(6)),
    );

    validate_ok("$(abc)", &exp);
}

TEST(lexer, command_substitution_after_word) {
    da_tok exp = TOKS(
        WORD_SIMPLE("echo", I(0), N(4)),
        WORD_SIMPLE("$(abc)", I(5), N(6)),
    );

    validate_ok("echo $(abc)", &exp);
}

TEST(lexer, command_substitution_incomplete) {
    da_tok exp = TOKS(
        WORD_SIMPLE("$(abc", I(0), N(5)),
    );

    validate_fail("$(abc", &exp, LX_ERRMISSINGDLIM);
}

TEST(lexer, command_substitution_after_string) {
    da_tok exp = TOKS(
        WORD(I(0), N(11),
            PART("foo", LX_Q_SINGLE, I(1), N(3)),
            PART("$(bar)", LX_Q_NONE, I(5), N(6)),
        ),
    );

    validate_ok("'foo'$(bar)", &exp);
}

TEST(lexer, command_substitution_before_string) {
    da_tok exp = TOKS(
        WORD(I(0), N(11),
            PART("$(bar)", LX_Q_NONE, I(0), N(6)),
            PART("foo", LX_Q_SINGLE, I(7), N(3)),
        ),
    );

    validate_ok("$(bar)'foo'", &exp);
}

TEST(lexer, command_substitution_after_command_substitution) {
    da_tok exp = TOKS(
        WORD_SIMPLE("$(foo)$(bar)", I(0), N(12)),
    );

    validate_ok("$(foo)$(bar)", &exp);
}

TEST(lexer, quoted_cmdsub_with_nested_quotes) {
    da_tok exp = TOKS(
        WORD(I(0), N(23),
            PART("foo", LX_Q_SINGLE, I(1), N(3)),
            PART("$(echo \"baz\")", LX_Q_DOUBLE, I(6), N(13)),
            PART("bee", LX_Q_NONE, I(20), N(3)),
        ),
    );

    validate_ok("'foo'\"$(echo \"baz\")\"bee", &exp);
}

TEST(lexer, command_substitution_in_double_quotes) {
    da_tok exp = TOKS(
        WORD(I(0), N(8),
            PART("$(abc)", LX_Q_DOUBLE, I(1), N(6)),
        ),
    );

    validate_ok("\"$(abc)\"", &exp);
}

TEST(lexer, process_substitution_recognized) {
    da_tok exp = TOKS(
        WORD_SIMPLE("<(abc)", I(0), N(6)),
    );

    validate_ok("<(abc)", &exp);
}

TEST(lexer, process_substitution_after_word) {
    da_tok exp = TOKS(
        WORD_SIMPLE("echo", I(0), N(4)),
        WORD_SIMPLE("<(abc)", I(5), N(6)),
    );

    validate_ok("echo <(abc)", &exp);
}

TEST(lexer, process_substitution_incomplete) {
    da_tok exp = TOKS(
        WORD_SIMPLE("<(abc", I(0), N(5)),
    );

    validate_fail("<(abc", &exp, LX_ERRMISSINGDLIM);
}

TEST(lexer, process_substitution_after_string) {
    da_tok exp = TOKS(
        WORD(I(0), N(11),
            PART("foo", LX_Q_SINGLE, I(1), N(3)),
            PART("<(bar)", LX_Q_NONE, I(5), N(6)),
        ),
    );

    validate_ok("'foo'<(bar)", &exp);
}

TEST(lexer, process_substitution_before_string) {
    da_tok exp = TOKS(
        WORD(I(0), N(11),
            PART("<(bar)", LX_Q_NONE, I(0), N(6)),
            PART("foo", LX_Q_SINGLE, I(7), N(3)),
        ),
    );

    validate_ok("<(bar)'foo'", &exp);
}

TEST(lexer, process_substitution_after_process_substitution) {
    da_tok exp = TOKS(
        WORD_SIMPLE("<(foo)<(bar)", I(0), N(12)),
    );

    validate_ok("<(foo)<(bar)", &exp);
}

TEST(lexer, process_substitution_in_double_quotes) {
    da_tok exp = TOKS(
        WORD(I(0), N(8),
            PART("<(abc)", LX_Q_DOUBLE, I(1), N(6)),
        ),
    );

    validate_ok("\"<(abc)\"", &exp);
}

TEST(lexer, process_substitution_and_command_substitution) {
    da_tok exp = TOKS(
        WORD_SIMPLE("<(abc)$(def)", I(0), N(12)),
    );

    validate_ok("<(abc)$(def)", &exp);
}

TEST(lexer, semi_colon_operator) {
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

TEST(lexer, left_and_right_brace_operators) {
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

TEST(lexer, special_words_are_is_classified) {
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

TEST(lexer, special_word_not_classified_if_multiple_parts) {
    da_tok exp = TOKS(
        WORD(I(0), N(4),
            PART("i", LX_Q_NONE, I(0), N(1)),
            PART("f", LX_Q_SINGLE, I(2), N(1))
        ),
    );

    validate_ok("i'f'", &exp);
}

TEST(lexer, newline_ending_comment_is_preserved) {
    da_tok exp = TOKS(
        OP(LX_TOK_PIPE, I(0), N(1)),
        OP(LX_TOK_NL,   I(11), N(1)),
        OP(LX_TOK_PIPE, I(12), N(1)),
    );

    validate_ok("| # comment\n|", &exp);
}

TEST(lexer, leading_and_trailing_newlines_are_preserved) {
    da_tok exp = TOKS(
        OP(LX_TOK_NL,   I(0), N(1)),
        OP(LX_TOK_NL,   I(1), N(1)),
        OP(LX_TOK_PIPE, I(2), N(1)),
        OP(LX_TOK_NL,   I(3), N(1)),
        OP(LX_TOK_NL,   I(4), N(1)),
    );

    validate_ok("\n\n|\n\n", &exp);
}

TEST(lexer, token_peeking) {
    lx_lex l;
    lx_kind type;

    lx_init(&l, "|&>>||", 6);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_peek(&l, 1, &type));
    TEST_ASSERT_EQUAL_INT(LX_TOK_PIPE, type);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_peek(&l, 2, &type));
    TEST_ASSERT_EQUAL_INT(LX_TOK_AMPER, type);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_peek(&l, 1, &type));
    TEST_ASSERT_EQUAL_INT(LX_TOK_PIPE, type);

    TEST_ASSERT_EQUAL_INT(LX_OK, lx_next(&l, &tok));
    TEST_ASSERT_EQUAL_INT(LX_TOK_PIPE, tok.kind);
    lx_free_tok(&tok);

    lx_init(&l, "|", 1);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_peek(&l, 1, &type));
    TEST_ASSERT_EQUAL_INT(LX_TOK_PIPE, type);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_peek(&l, 2, &type));
    TEST_ASSERT_EQUAL_INT(LX_TOK_EOF, type);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_peek(&l, 1, &type));
    TEST_ASSERT_EQUAL_INT(LX_TOK_PIPE, type);

    lx_init(&l, "|", 1);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_next(&l, &tok));
    TEST_ASSERT_EQUAL_INT(LX_TOK_PIPE, tok.kind);
    lx_free_tok(&tok);

    TEST_ASSERT_EQUAL_INT(LX_OK, lx_peek(&l, 1, &type));
    TEST_ASSERT_EQUAL_INT(LX_TOK_EOF, type);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_peek(&l, 2, &type));
    TEST_ASSERT_EQUAL_INT(LX_TOK_EOF, type);
    TEST_ASSERT_EQUAL_INT(LX_OK, lx_peek(&l, 1, &type));
    TEST_ASSERT_EQUAL_INT(LX_TOK_EOF, type);
}

/************ Test runner ************/

TEST_GROUP_RUNNER(lexer) {
    RUN_TEST_CASE(lexer, failure_cases);
    RUN_TEST_CASE(lexer, all_operators);
    RUN_TEST_CASE(lexer, shell_usage);
    RUN_TEST_CASE(lexer, quotes_galore);
    RUN_TEST_CASE(lexer, whitespace_only);
    RUN_TEST_CASE(lexer, operator_single);
    RUN_TEST_CASE(lexer, operator_multiple);
    RUN_TEST_CASE(lexer, operator_before_word);
    RUN_TEST_CASE(lexer, operator_before_space);
    RUN_TEST_CASE(lexer, operator_after_space);
    RUN_TEST_CASE(lexer, operator_two_char_op);
    RUN_TEST_CASE(lexer, operator_two_char_op_before_word);
    RUN_TEST_CASE(lexer, operator_two_char_op_after_word);
    RUN_TEST_CASE(lexer, operator_two_char_op_before_op);
    RUN_TEST_CASE(lexer, operator_two_char_op_after_op);
    RUN_TEST_CASE(lexer, operator_two_char_op_before_whitespace);
    RUN_TEST_CASE(lexer, operator_two_char_op_after_whitespace);
    RUN_TEST_CASE(lexer, operator_left_and_right_paren);
    RUN_TEST_CASE(lexer, word_single_letter);
    RUN_TEST_CASE(lexer, word_multiple_letter);
    RUN_TEST_CASE(lexer, word_before_operator);
    RUN_TEST_CASE(lexer, word_before_space);
    RUN_TEST_CASE(lexer, word_after_space);
    RUN_TEST_CASE(lexer, backslash_after_backslash);
    RUN_TEST_CASE(lexer, backslash_before_operator);
    RUN_TEST_CASE(lexer, backslash_before_whitespace);
    RUN_TEST_CASE(lexer, backslash_before_word);
    RUN_TEST_CASE(lexer, double_quote_empty);
    RUN_TEST_CASE(lexer, double_quote_word);
    RUN_TEST_CASE(lexer, double_quote_operator);
    RUN_TEST_CASE(lexer, double_quote_whitespace);
    RUN_TEST_CASE(lexer, double_quote_escaped_quote);
    RUN_TEST_CASE(lexer, single_quote_empty);
    RUN_TEST_CASE(lexer, single_quote_word);
    RUN_TEST_CASE(lexer, single_quote_operator);
    RUN_TEST_CASE(lexer, single_quote_whitespace);
    RUN_TEST_CASE(lexer, single_quote_backslash);
    RUN_TEST_CASE(lexer, part_none_then_double);
    RUN_TEST_CASE(lexer, part_double_then_none);
    RUN_TEST_CASE(lexer, part_double_then_double);
    RUN_TEST_CASE(lexer, part_none_then_single);
    RUN_TEST_CASE(lexer, part_single_then_none);
    RUN_TEST_CASE(lexer, part_single_then_single);
    RUN_TEST_CASE(lexer, part_double_then_single);
    RUN_TEST_CASE(lexer, part_single_then_double);
    RUN_TEST_CASE(lexer, io_number_tokens_only_created_before_redirect);
    RUN_TEST_CASE(lexer, io_number_that_overflows_integer);
    RUN_TEST_CASE(lexer, signed_io_numbers_are_rejected);
    RUN_TEST_CASE(lexer, redirect_in_with_arbitrary_io_numbers);
    RUN_TEST_CASE(lexer, fd_duplication);
    RUN_TEST_CASE(lexer, word_after_fd_duplication_token);
    RUN_TEST_CASE(lexer, white_space_between_fd_out_and_io_number);
    RUN_TEST_CASE(lexer, operator_token_spans_are_preserved);
    RUN_TEST_CASE(lexer, word_token_span_is_preserved);
    RUN_TEST_CASE(lexer, mixed_operators_and_tokens_span_preservation);
    RUN_TEST_CASE(lexer, unfinished_parts_are_completed);
    RUN_TEST_CASE(lexer, command_substitution_recognized);
    RUN_TEST_CASE(lexer, command_substitution_after_word);
    RUN_TEST_CASE(lexer, command_substitution_incomplete);
    RUN_TEST_CASE(lexer, command_substitution_after_string);
    RUN_TEST_CASE(lexer, command_substitution_before_string);
    RUN_TEST_CASE(lexer, command_substitution_after_command_substitution);
    RUN_TEST_CASE(lexer, quoted_cmdsub_with_nested_quotes);
    RUN_TEST_CASE(lexer, command_substitution_in_double_quotes);
    RUN_TEST_CASE(lexer, process_substitution_recognized);
    RUN_TEST_CASE(lexer, process_substitution_after_word);
    RUN_TEST_CASE(lexer, process_substitution_incomplete);
    RUN_TEST_CASE(lexer, process_substitution_after_string);
    RUN_TEST_CASE(lexer, process_substitution_before_string);
    RUN_TEST_CASE(lexer, process_substitution_after_process_substitution);
    RUN_TEST_CASE(lexer, process_substitution_in_double_quotes);
    RUN_TEST_CASE(lexer, process_substitution_and_command_substitution);
    RUN_TEST_CASE(lexer, semi_colon_operator);
    RUN_TEST_CASE(lexer, left_and_right_brace_operators);
    RUN_TEST_CASE(lexer, special_words_are_is_classified);
    RUN_TEST_CASE(lexer, special_word_not_classified_if_multiple_parts);
    RUN_TEST_CASE(lexer, newline_ending_comment_is_preserved);
    RUN_TEST_CASE(lexer, leading_and_trailing_newlines_are_preserved);
    RUN_TEST_CASE(lexer, token_peeking);
}
