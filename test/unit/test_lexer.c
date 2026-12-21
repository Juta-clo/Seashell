#include "unity.h"
#include "lexer.h"
#include "linc/array.h"
#include "utils.h"

typedef struct {
    lx_tok tok;
    lx_mode mode;
} tok_exp;
LINC_ARRAY_TYPE(da_tok_exp, tok_exp);

#define EXP_DA(DA_T, ELEM_T, ...) \
    ((DA_T){ \
        .data = (ELEM_T[]) { __VA_ARGS__ }, \
        .size = sizeof((ELEM_T[]) { __VA_ARGS__ }) / sizeof(ELEM_T) \
     })

#define TOK(_kind, _mode, _i, _n) \
    ({ \
        TEST_ASSERT_NOT_NULL(src); \
        TEST_ASSERT_LESS_OR_EQUAL(strlen(src), _i + _n); \
        ((tok_exp){ \
            .tok = { \
                .kind = _kind, \
                .start = &src[_i], \
                .end = &src[_i + _n], \
            }, \
            .mode = _mode, \
        }); \
    })

#define TOKS(...) \
    EXP_DA(da_tok_exp, tok_exp, __VA_ARGS__)

static lx_lex l;
static const char *src;

static void set(const char *s) {
    src = s;
    l = lx_create(s, strlen(s));
    lx_set_mode(&l, LX_M_NOQ);
}

static void assert_tok(lx_tok exp, lx_tok act) {
    TEST_ASSERT_EQUAL_INT(exp.kind, act.kind);
    TEST_ASSERT_EQUAL_PTR(exp.start, act.start);
    TEST_ASSERT_EQUAL_PTR(exp.end, act.end);
}

static void expect(da_tok_exp *toks) {
    for (size_t i = 0; i < toks->size; ++i) {
        lx_tok exp = toks->data[i].tok;
        lx_tok act = lx_lex_next(&l);

        assert_tok(exp, act);

        if ((int)toks->data[i].mode != -1)
            lx_set_mode(&l, toks->data[i].mode);
    }

    tok_exp eof = TOK(LX_TOK_EOF, -1, strlen(src), 0);
    lx_tok act = lx_lex_next(&l);
    assert_tok(eof.tok, act);
}

/************ Fixture ************/

void setUp(void) {
    src = nullptr;
    l = (lx_lex){0};
}

void tearDown(void) {
}

/************ Tests ************/

static void test_all_token_types(void) {
    for (int mode = 0; mode <= LX_M_LAST; ++mode) {
        for (int tok = LX_TOK_FIRST; tok <= LX_TOK_LAST; ++tok) {
            if (tok >= LX_TOK_SYN_FIRST && tok <= LX_TOK_SYN_LAST)
                continue;

            const char *tok_str = lx_tok_str(tok);
            size_t tok_len = strlen(tok_str);
            lx_kind exp_kind = (lx_tok_modes(tok) & BITFL(mode))
                ? tok : LX_TOK_TEXT;

            set(lx_tok_str(tok));
            lx_set_mode(&l, mode);
            expect(&TOKS(
                TOK(exp_kind, -1, 0, tok_len)
            ));
        }
    }
}

static void test_single_token(void) {
    set("|");
    expect(&TOKS(
        TOK(LX_TOK_PIPE, -1, 0, 1),
    ));
}

static void test_lex_multiple_tokens(void) {
    set("|>");
    expect(&TOKS(
        TOK(LX_TOK_PIPE, -1, 0, 1),
        TOK(LX_TOK_RDR_OUT, -1, 1, 1),
    ));
}

static void test_maximal_munch_lexing(void) {
    set(">>> <>>");
    expect(&TOKS(
        TOK(LX_TOK_APPEND, -1, 0, 2),
        TOK(LX_TOK_RDR_OUT, -1, 2, 1),
        TOK(LX_TOK_SPACE, -1, 3, 1),
        TOK(LX_TOK_RDR_IO, -1, 4, 2),
        TOK(LX_TOK_RDR_OUT, -1, 6, 1),
    ));
}

static void test_tokens_separated_by_whitespace(void) {
    set("| &");
    expect(&TOKS(
        TOK(LX_TOK_PIPE, -1, 0, 1),
        TOK(LX_TOK_SPACE, -1, 1, 1),
        TOK(LX_TOK_AMPER, -1, 2, 1),
    ));
}

static void test_leading_whitespace_then_token(void) {
    set(" |");
    expect(&TOKS(
        TOK(LX_TOK_SPACE, -1, 0, 1),
        TOK(LX_TOK_PIPE, -1, 1, 1),
    ));
}

static void test_multi_byte_tokens(void) {
    set(">>|&& ||>&");
    expect(&TOKS(
        TOK(LX_TOK_APPEND, -1, 0, 2),
        TOK(LX_TOK_PIPE, -1, 2, 1),
        TOK(LX_TOK_AND_IF, -1, 3, 2),
        TOK(LX_TOK_SPACE, -1, 5, 1),
        TOK(LX_TOK_OR_IF, -1, 6, 2),
        TOK(LX_TOK_FD_OUT, -1, 8, 2),
    ));
}

static void test_text_tokens(void) {
    set("foo boom");
    expect(&TOKS(
        TOK(LX_TOK_TEXT, -1, 0, 3),
        TOK(LX_TOK_SPACE, -1, 3, 1),
        TOK(LX_TOK_TEXT, -1, 4, 4),
    ));
}

static void test_text_tokens_with_shell_tokens(void) {
    set("foo | bar&bee");
    expect(&TOKS(
        TOK(LX_TOK_TEXT, -1, 0, 3),
        TOK(LX_TOK_SPACE, -1, 3, 1),
        TOK(LX_TOK_PIPE, -1, 4, 1),
        TOK(LX_TOK_SPACE, -1, 5, 1),
        TOK(LX_TOK_TEXT, -1, 6, 3),
        TOK(LX_TOK_AMPER, -1, 9, 1),
        TOK(LX_TOK_TEXT, -1, 10, 3),
    ));
}

static void test_shell_tokens_not_returned_in_qoutes(void) {
    set("'foo | &'\"&&\"");
    expect(&TOKS(
        TOK(LX_TOK_SGLQ, LX_M_SGLQ, 0, 1),
        TOK(LX_TOK_TEXT, -1, 1, 7),
        TOK(LX_TOK_SGLQ, LX_M_NOQ, 8, 1),
        TOK(LX_TOK_DBLQ, LX_M_DBLQ, 9, 1),
        TOK(LX_TOK_TEXT, -1, 10, 2),
        TOK(LX_TOK_DBLQ, LX_M_NOQ, 12, 1),
    ));
}

static void test_word_tokens_are_recognized_in_noq(void) {
    set("$(true");
    expect(&TOKS(
        TOK(LX_TOK_CMDSUB, -1, 0, 2),
        TOK(LX_TOK_TEXT, -1, 2, 4),
    ));
}

static void test_word_tokens_are_recognized_in_dblq(void) {
    set("\"foo$(bar) boo\"");
    expect(&TOKS(
        TOK(LX_TOK_DBLQ, LX_M_DBLQ, 0, 1),
        TOK(LX_TOK_TEXT, -1, 1, 3),
        TOK(LX_TOK_CMDSUB, -1, 4, 2),
        TOK(LX_TOK_TEXT, -1, 6, 8),
        TOK(LX_TOK_DBLQ, LX_M_NOQ, 14, 1),
    ));
}

static void test_escaping_character_with_backslash(void) {
    set("\\a");
    expect(&TOKS(
        TOK(LX_TOK_BACKSL, -1, 0, 2),
    ));
}

static void test_escape_in_the_middle_of_word(void) {
    set("foo\\bar");
    expect(&TOKS(
        TOK(LX_TOK_TEXT, -1, 0, 3),
        TOK(LX_TOK_BACKSL, -1, 3, 2),
        TOK(LX_TOK_TEXT, -1, 5, 2),
    ));
}

static void test_escaping_nested_quotes(void) {
    set("\"\\\"\" '\\'");
    expect(&TOKS(
        TOK(LX_TOK_DBLQ, LX_M_DBLQ, 0, 1),
        TOK(LX_TOK_BACKSL, -1, 1, 2),
        TOK(LX_TOK_DBLQ, LX_M_NOQ, 3, 1),
        TOK(LX_TOK_SPACE, LX_M_NOQ, 4, 1),
        TOK(LX_TOK_SGLQ, LX_M_SGLQ, 5, 1),
        TOK(LX_TOK_TEXT, -1, 6, 1),
        TOK(LX_TOK_SGLQ, LX_M_NOQ, 7, 1),
    ));
}

static void test_escaping_operators(void) {
    set("\\| \"\\$(\" '\\|'");
    expect(&TOKS(
        TOK(LX_TOK_BACKSL, -1, 0, 2),
        TOK(LX_TOK_SPACE, -1, 2, 1),
        TOK(LX_TOK_DBLQ, LX_M_DBLQ, 3, 1),
        TOK(LX_TOK_BACKSL, -1, 4, 2),
        TOK(LX_TOK_TEXT, -1, 6, 1),
        TOK(LX_TOK_DBLQ, LX_M_NOQ, 7, 1),
        TOK(LX_TOK_SPACE, -1, 8, 1),
        TOK(LX_TOK_SGLQ, LX_M_SGLQ, 9, 1),
        TOK(LX_TOK_TEXT, -1, 10, 2),
        TOK(LX_TOK_SGLQ, LX_M_NOQ, 12, 1),
    ));
}

static void test_parsing_cmdsub_within_quotes(void) {
    set("echo \"$(foo | '$(')|\"|");
    expect(&TOKS(
        TOK(LX_TOK_TEXT, -1, 0, 4),
        TOK(LX_TOK_SPACE, -1, 4, 1),
        TOK(LX_TOK_DBLQ, LX_M_DBLQ, 5, 1),
        TOK(LX_TOK_CMDSUB, LX_M_NOQ, 6, 2),
        TOK(LX_TOK_TEXT, -1, 8, 3),
        TOK(LX_TOK_SPACE, -1, 11, 1),
        TOK(LX_TOK_PIPE, -1, 12, 1),
        TOK(LX_TOK_SPACE, -1, 13, 1),
        TOK(LX_TOK_SGLQ, LX_M_SGLQ, 14, 1),
        TOK(LX_TOK_TEXT, -1, 15, 2),
        TOK(LX_TOK_SGLQ, LX_M_NOQ, 17, 1),
        TOK(LX_TOK_RPAREN, LX_M_DBLQ, 18, 1),
        TOK(LX_TOK_TEXT, -1, 19, 1),
        TOK(LX_TOK_DBLQ, LX_M_NOQ, 20, 1),
        TOK(LX_TOK_PIPE, -1, 21, 1),
    ));
}

static void test_comment_is_skipped(void) {
    set("foo #foo\nbar");
    expect(&TOKS(
        TOK(LX_TOK_TEXT, -1, 0, 3),
        TOK(LX_TOK_SPACE, -1, 3, 1),
        TOK(LX_TOK_NL, -1, 8, 1),
        TOK(LX_TOK_TEXT, -1, 9, 3),
    ));
}

static void test_comment_not_recognized_in_word(void) {
    set("foo#bar");
    expect(&TOKS(
        TOK(LX_TOK_TEXT, -1, 0, 7),
    ));
}

static void test_comment_inside_of_quotes_is_ignored(void) {
    set("\"#\" '#'");
    expect(&TOKS(
        TOK(LX_TOK_DBLQ, LX_M_DBLQ, 0, 1),
        TOK(LX_TOK_TEXT, -1, 1, 1),
        TOK(LX_TOK_DBLQ, LX_M_NOQ, 2, 1),
        TOK(LX_TOK_SPACE, -1, 3, 1),
        TOK(LX_TOK_SGLQ, LX_M_SGLQ, 4, 1),
        TOK(LX_TOK_TEXT, -1, 5, 1),
        TOK(LX_TOK_SGLQ, LX_M_NOQ, 6, 1),
    ));
}

static void test_variable_inside_of_quotes(void) {
    set("\"$foo\" '$'");
    expect(&TOKS(
        TOK(LX_TOK_DBLQ, LX_M_DBLQ, 0, 1),
        TOK(LX_TOK_VAR, -1, 1, 4),
        TOK(LX_TOK_DBLQ, LX_M_NOQ, 5, 1),
        TOK(LX_TOK_SPACE, -1, 6, 1),
        TOK(LX_TOK_SGLQ, LX_M_SGLQ, 7, 1),
        TOK(LX_TOK_TEXT, -1, 8, 1),
        TOK(LX_TOK_SGLQ, LX_M_NOQ, 9, 1),
    ));
}

static void test_variable_with_no_name(void) {
    set("\"$\" $");
    expect(&TOKS(
        TOK(LX_TOK_DBLQ, LX_M_DBLQ, 0, 1),
        TOK(LX_TOK_VAR, -1, 1, 1),
        TOK(LX_TOK_DBLQ, LX_M_NOQ, 2, 1),
        TOK(LX_TOK_SPACE, -1, 3, 1),
        TOK(LX_TOK_VAR, -1, 4, 1),
    ));
}

static void test_multiple_whitespace_in_a_row(void) {
    set("   a   '  '   b");
    expect(&TOKS(
        TOK(LX_TOK_SPACE, -1, 0, 3),
        TOK(LX_TOK_TEXT, -1, 3, 1),
        TOK(LX_TOK_SPACE, -1, 4, 3),
        TOK(LX_TOK_SGLQ, LX_M_SGLQ, 7, 1),
        TOK(LX_TOK_TEXT, -1, 8, 2),
        TOK(LX_TOK_SGLQ, LX_M_NOQ, 10, 1),
        TOK(LX_TOK_SPACE, -1, 11, 3),
        TOK(LX_TOK_TEXT, -1, 14, 1),
    ));
}

int main(void) {
    lx_init();

    UNITY_BEGIN();
    RUN_TEST(test_all_token_types);
    RUN_TEST(test_single_token);
    RUN_TEST(test_lex_multiple_tokens);
    RUN_TEST(test_maximal_munch_lexing);
    RUN_TEST(test_tokens_separated_by_whitespace);
    RUN_TEST(test_leading_whitespace_then_token);
    RUN_TEST(test_multi_byte_tokens);
    RUN_TEST(test_text_tokens);
    RUN_TEST(test_text_tokens_with_shell_tokens);
    RUN_TEST(test_shell_tokens_not_returned_in_qoutes);
    RUN_TEST(test_word_tokens_are_recognized_in_noq);
    RUN_TEST(test_word_tokens_are_recognized_in_dblq);
    RUN_TEST(test_escaping_character_with_backslash);
    RUN_TEST(test_escape_in_the_middle_of_word);
    RUN_TEST(test_escaping_nested_quotes);
    RUN_TEST(test_escaping_operators);
    RUN_TEST(test_parsing_cmdsub_within_quotes);
    RUN_TEST(test_comment_is_skipped);
    RUN_TEST(test_comment_not_recognized_in_word);
    RUN_TEST(test_comment_inside_of_quotes_is_ignored);
    RUN_TEST(test_variable_inside_of_quotes);
    RUN_TEST(test_variable_with_no_name);
    RUN_TEST(test_multiple_whitespace_in_a_row);
    return UNITY_END();
}
