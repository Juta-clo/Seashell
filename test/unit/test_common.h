#ifndef TEST_COMMON_H
#define TEST_COMMON_H

#include "lexer.h"
#include "unity.h"

typedef struct {
    lx_tok tok;
    lx_mode mode;
} tok_exp;
LINC_ARRAY_TYPE(da_tok_exp, tok_exp);

#define TEST_NARG_IMPL(_1, _2, _3, _4, _5, _6, _7, _8, \
                       _9, _10, _11, _12, _13, _14, _15, _16, N, ...) N

#define TEST_NARG(...) \
    TEST_NARG_IMPL(__VA_ARGS__ __VA_OPT__(,) \
                  16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0)

#define EXP_DA(DA_T, ELEM_T, ...) \
    ((DA_T){ \
        .data = (ELEM_T[]){ __VA_ARGS__ }, \
        .size = TEST_NARG(__VA_ARGS__) \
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

static inline void assert_tok(lx_tok exp, lx_tok act) {
    TEST_ASSERT_EQUAL_INT(exp.kind, act.kind);
    TEST_ASSERT_EQUAL_PTR(exp.start, act.start);
    TEST_ASSERT_EQUAL_PTR(exp.end, act.end);
}

#endif
