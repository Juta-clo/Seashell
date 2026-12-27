#include "unity.h"
#include "parser.h"
#include "test_common.h"

#define IO(num) num
#define APPEND_ON  1
#define APPEND_OFF 0

#define RDR_OUT false
#define RDR_IN true

#define I(_i) _i
#define N(_n) _n

#define SYNC  0
#define ASYNC 1

#define ATOMS(...)    EXP_DA(da_atom, ps_atom, __VA_ARGS__)
#define PARTS(...)    EXP_DA(da_part, ps_part, __VA_ARGS__)
#define WORDS(...)    EXP_DA(da_word, ps_word, __VA_ARGS__)
#define REDIRS(...)   EXP_DA(da_redir, ps_redir, __VA_ARGS__)
#define CMDS(...)     EXP_DA(da_cmd, ps_cmd, __VA_ARGS__)
#define ANDORS(...)   EXP_DA(da_andor, ps_andor, __VA_ARGS__)
#define CHAINS(...)   EXP_DA(da_chain, ps_chain, __VA_ARGS__)
#define IF_PARTS(...) EXP_DA(da_if_part, ps_if_part, __VA_ARGS__)
#define CASES(...)    EXP_DA(da_case, ps_case, __VA_ARGS__)

/******************** ATOMS ********************/

#define ATOM_TEXT(_text) \
    ((ps_atom){ .type = PS_ATOM_TEXT, .text = _text })

#define ATOM_ESC(_text) \
    ((ps_atom){ .type = PS_ATOM_ESCAPE, .text = _text })

#define ATOM_VAR(_name) \
    ((ps_atom){ .type = PS_ATOM_VAR, .var.name = _name })

#define ATOM_HOME() \
    ((ps_atom){ .type = PS_ATOM_HOME })

#define ATOM_CMDSUB(_ast) \
    ((ps_atom){ .type = PS_ATOM_CMDSUB, .cmdsub = _ast })

#define ATOM_PROCSUB(_ast) \
    ((ps_atom){ .type = PS_ATOM_PROCSUB, .procsub = _ast })

/******************** PARTS ********************/

#define PART_IMP(_i, _n, _quote, ...) \
    ((ps_part){ \
         .i = _i, .n = _n, .quote = _quote, .atoms = ATOMS(__VA_ARGS__) \
    })

#define PART(_i, _n, _quote, ...) \
    PART_IMP(_i, _n, _quote, __VA_ARGS__)

#define PART_SMPL(_i, _n, _raw, _quote, ...) \
    PART_IMP(_i, _n, _quote, ATOM_TEXT(_raw))

#define WORD(_i, _n, ...) \
    ((ps_word){ .i = _i, .n = _n, .parts = PARTS(__VA_ARGS__) })

#define WORD_SMPL(_i, _n, _raw) \
    WORD(_i, _n, PART_SMPL(_i, _n, _raw, PS_Q_NONE))

#define WORD_DBLQ(_i, _n, _raw) \
    WORD(_i, _n, PART_SMPL(_i, _n, _raw, PS_Q_DOUBLE))

#define WORD_SGLQ(_i, _n, _raw) \
    WORD(_i, _n, PART_SMPL(_i, _n, _raw, PS_Q_SINGLE))

#define HDOC(_body, _delim) \
    ((ps_hdoc){ \
        .body = _body, \
        .delim = _delim, \
    })

#define REDIR_IMP(_target, _hdoc, _is_hdoc, \
        _io_num, _append, _rdr_in, _fd_dup) \
    ((ps_redir){ \
        .target  = _target, \
        .hdoc    = _hdoc, \
        .is_hdoc = _is_hdoc, \
        .io_num  = _io_num, \
        .append  = _append, \
        .rdr_in  = _rdr_in, \
        .fd_dup  = _fd_dup, \
    })

#define REDIR(_target, _io_num, _append, _rdr_in) \
    REDIR_IMP(_target, &(ps_hdoc){0}, false,  _io_num, _append, _rdr_in, false)

#define REDIR_FD(_target, _io_num, _append, _rdr_in) \
    REDIR_IMP(_target, &(ps_hdoc){0}, false, _io_num, _append, _rdr_in, true)

#define REDIR_HDOC(_delim, _body, _io_num) \
    REDIR_IMP( \
        (ps_word){0}, \
        &HDOC(_delim, _body), \
        true, \
        _io_num, \
        false, \
        true, \
        false \
    )

#define REDIR_SMPL_FD(_i, _n, _io, _append, _raw) \
    REDIR_FD( \
        WORD_SMPL(_i, _n, _raw), \
        _io, \
        _append, \
        (_io == 0) ? RDR_IN : RDR_OUT \
    )

#define REDIR_SMPL(_i, _n, _io, _append, _raw) \
    REDIR( \
        WORD_SMPL(_i, _n, _raw), \
        _io, \
        _append, \
        (_io == 0) ? RDR_IN : RDR_OUT \
    )

#define CMD_R(_i, _words, ...) \
    ((ps_cmd){ \
        .i = _i, \
        .kind = PS_CMD_SIMPLE, \
        .simple.words = _words, \
        .redirs = REDIRS(__VA_ARGS__) \
     })

#define CMD_SMPL_R(_i, _n, _raw, ...) \
    CMD_R(_i, WORDS(WORD_SMPL(_i, _n, _raw)), __VA_ARGS__)

#define CMD(_i, ...) \
    CMD_R(_i, WORDS(__VA_ARGS__))

#define CMD_SMPL(_i, _n, _raw) \
    CMD_R(_i, WORDS(WORD_SMPL(_i, _n, _raw)))

#define CMD_FUNC(_i, _name, _body, ...) \
    ((ps_cmd){ \
        .i = _i, \
        .kind = PS_CMD_FUNC, \
        .func = (ps_func){ \
            .name = _name, \
            .body = _body \
        }, \
        .redirs = (REDIRS(__VA_ARGS__)), \
    })

#define CMD_FOR(_i, _ind, _vals, _body, ...) \
    ((ps_cmd){ \
        .i = _i, \
        .kind = PS_CMD_FOR, \
        .for_st = (ps_for){ \
            .ind = _ind, \
            .vals = WORDS(_vals), \
            .body = _body \
        }, \
        .redirs = (REDIRS(__VA_ARGS__)), \
    })

#define CASE(_body, ...) \
    ((ps_case){ \
        .body = _body, \
        .patterns = WORDS(__VA_ARGS__), \
    })

#define CMD_SWITCH(_i, _expr, ...) \
    ((ps_cmd) { \
        .i = _i, \
        .kind = PS_CMD_SWITCH, \
        .switch_st = (ps_switch){ \
            .expr = _expr, \
            .cases = CASES(__VA_ARGS__), \
        }, \
    })

#define ELSE_PART(_body) \
    ((ps_if_part){ \
        .has_cond = false, \
        .body = _body, \
    })

#define IF_PART(_cond, _body) \
    ((ps_if_part){ \
        .has_cond = true, \
        .cond = _cond, \
        .body = _body, \
    })

#define CMD_IF(_i, _parts, ...) \
    ((ps_cmd){ \
        .i = _i, \
        .kind = PS_CMD_IF, \
        .if_st = (ps_if){ .parts = _parts }, \
        .redirs = (REDIRS(__VA_ARGS__)), \
    })

#define CMD_WHILE(_i, _cond, _body, ...) \
    ((ps_cmd){ \
        .i = _i, \
        .kind = PS_CMD_WHILE, \
        .while_st = (ps_while){ .cond = _cond, .body = _body }, \
        .redirs = (REDIRS(__VA_ARGS__)), \
    })

#define SUBSH_R(_i, _ast, ...) \
    ((ps_cmd){ \
        .i = _i, \
        .kind = PS_CMD_SUBSH, \
        .subsh = (_ast), \
        .redirs = REDIRS(__VA_ARGS__), \
    })

#define SUBSH(_i, _ast) \
    SUBSH_R(_i, _ast)

#define BGROUP(_i, _ast, ...) \
    ((ps_cmd){ \
        .i = _i, \
        .kind = PS_CMD_BGROUP, \
        .subsh = (_ast), \
        .redirs = (REDIRS(__VA_ARGS__)), \
    })

#define PIPELINE(_i, _negated, ...) \
    ((ps_pline){ \
        .i = _i, .negated = _negated, \
        .cmds = CMDS(__VA_ARGS__) \
    })

#define ANDOR_IMP(_i, _op, _negated, ...) \
    ((ps_andor){ \
        .i = _i, \
        .op = _op, \
        .pline = PIPELINE(_i, _negated, __VA_ARGS__), \
    })

#define NEGATED(_i, ...) \
    ANDOR_IMP(_i, PS_NO_IF, true, __VA_ARGS__)

#define NOIF(_i, ...) \
    ANDOR_IMP(_i, PS_NO_IF, false, __VA_ARGS__)

#define ANDIF(_i, ...) \
    ANDOR_IMP(_i, PS_AND_IF, false, __VA_ARGS__)

#define ORIF(_i, ...) \
    ANDOR_IMP(_i, PS_OR_IF, false, __VA_ARGS__)

#define CHAIN(_i, _bg, ...) \
    ((ps_chain){ \
        .i = _i, .bg = _bg, \
        .andors = ANDORS(__VA_ARGS__) \
    })

#define CHAIN_SMPL(_i, _bg, ...) \
    CHAIN(_i, _bg, NOIF(_i, __VA_ARGS__))

#define AST(...) \
    ((ps_ast){ .chains = CHAINS(__VA_ARGS__) })

#define AST_SMPL(_i, _bg, ...) \
    AST(CHAIN_SMPL(_i, _bg, __VA_ARGS__))

#define add_alias(_alias, _value) \
    do { \
        char *add_alias_value = strdup(_value); \
        if (!add_alias_value) \
            TEST_FAIL_MESSAGE("strdup() failed"); \
        \
        mp_add(&aliases, _alias, strlen(_alias), add_alias_value, true); \
    } while (false)

static map_t aliases;
static ps_parse p;

static void validate_ast(const ps_ast *exp, const ps_ast *act);

static void validate_atom(const ps_atom *exp, const ps_atom *act) {
    TEST_ASSERT_EQUAL_INT(exp->type, act->type);

    if (exp->type == PS_ATOM_TEXT) {
        TEST_ASSERT_EQUAL_STRING(exp->text, act->text);
    } else if (exp->type == PS_ATOM_ESCAPE) {
        TEST_ASSERT_EQUAL_STRING(exp->text, act->text);
    } else if (exp->type == PS_ATOM_VAR) {
        TEST_ASSERT_EQUAL_STRING(exp->var.name, act->var.name);
    } else if (exp->type == PS_ATOM_CMDSUB) {
        validate_ast(&exp->cmdsub, &act->cmdsub);
    } else if (exp->type == PS_ATOM_PROCSUB) {
        validate_ast(&exp->procsub, &act->procsub);
    }
}

static void validate_atoms(const da_atom *exp, const da_atom *act) {
    TEST_ASSERT_EQUAL_size_t(exp->size, act->size);

    for (size_t i = 0; i < act->size; ++i) {
        const ps_atom *exp_atom = &exp->data[i];
        const ps_atom *atom = &act->data[i];
        validate_atom(exp_atom, atom);
    }
}

static void validate_part(const ps_part *exp, const ps_part *act) {
    TEST_ASSERT_EQUAL_INT(exp->i, act->i);
    TEST_ASSERT_EQUAL_INT(exp->n, act->n);
    TEST_ASSERT_EQUAL(exp->quote, act->quote);
    validate_atoms(&exp->atoms, &act->atoms);
}

static void validate_parts(const da_part *exp, const da_part *act) {
    TEST_ASSERT_EQUAL_size_t(exp->size, act->size);

    for (size_t i = 0; i < act->size; ++i) {
        const ps_part *exp_part = &exp->data[i];
        const ps_part *part = &act->data[i];
        validate_part(exp_part, part);
    }
}

static void validate_word(const ps_word *exp, const ps_word *act) {
    TEST_ASSERT_EQUAL_INT(exp->i, act->i);
    TEST_ASSERT_EQUAL_INT(exp->n, act->n);

    validate_parts(&exp->parts, &act->parts);
}

static void validate_redir(const ps_redir *exp, const ps_redir *act) {
    TEST_ASSERT_EQUAL_INT(exp->io_num, act->io_num);
    TEST_ASSERT_EQUAL_INT(exp->append, act->append);
    TEST_ASSERT_EQUAL_INT(exp->rdr_in, act->rdr_in);
    TEST_ASSERT_EQUAL_INT(exp->fd_dup, act->fd_dup);
    TEST_ASSERT_EQUAL(exp->is_hdoc, act->is_hdoc);

    if (exp->is_hdoc) {
        validate_word(&exp->hdoc->delim, &act->hdoc->delim);
        TEST_ASSERT_EQUAL_STRING(exp->hdoc->body, act->hdoc->body);
    }

    validate_word(&exp->target, &act->target);
}

static void validate_redirs(const da_redir *exp, const da_redir *act) {
    TEST_ASSERT_EQUAL_size_t(exp->size, act->size);

    for (size_t i = 0; i < act->size; ++i) {
        const ps_redir *exp_redir = &exp->data[i];
        const ps_redir *redir = &act->data[i];
        validate_redir(exp_redir, redir);
    }
}

static void validate_words(const da_word *exp, const da_word *act) {
    TEST_ASSERT_EQUAL_size_t(exp->size, act->size);

    for (size_t i = 0; i < act->size; ++i) {
        const ps_word *exp_tok = &exp->data[i];
        const ps_word *word = &act->data[i];
        validate_word(exp_tok, word);
    }
}

static void validate_if_parts(const da_if_part *exp, const da_if_part *act) {
    TEST_ASSERT_EQUAL_size_t(exp->size, act->size);

    for (size_t i = 0; i < act->size; ++i) {
        const ps_if_part *exp_if_part = &exp->data[i];
        const ps_if_part *act_if_part = &act->data[i];

        if (exp_if_part->has_cond) {
            TEST_ASSERT(act_if_part->has_cond);
            validate_ast(&exp_if_part->cond, &act_if_part->cond);
        }

        validate_ast(&exp_if_part->body, &act_if_part->body);
    }
}

static void validate_case(const ps_case *exp, const ps_case *act) {
    validate_words(&exp->patterns, &act->patterns);
    validate_ast(&exp->body, &act->body);
}

static void validate_cases(const da_case *exp, const da_case *act) {
    TEST_ASSERT_EQUAL_size_t(exp->size, act->size);

    for (size_t i = 0; i < act->size; ++i) {
        const ps_case *exp_case = &exp->data[i];
        const ps_case *case_st = &act->data[i];
        validate_case(exp_case, case_st);
    }
}

static void validate_cmd(const ps_cmd *exp, const ps_cmd *act) {
    TEST_ASSERT_EQUAL_INT(exp->i, act->i);
    validate_redirs(&exp->redirs, &act->redirs);

    if (exp->kind == PS_CMD_SIMPLE) {
        TEST_ASSERT_EQUAL(PS_CMD_SIMPLE, act->kind);
        validate_words(&exp->simple.words, &act->simple.words);
    } else if (exp->kind == PS_CMD_IF) {
        TEST_ASSERT_EQUAL(PS_CMD_IF, act->kind);
        validate_if_parts(&exp->if_st.parts, &act->if_st.parts);
    } else if (exp->kind == PS_CMD_WHILE) {
        TEST_ASSERT_EQUAL(PS_CMD_WHILE, act->kind);
        validate_ast(&exp->while_st.cond, &act->while_st.cond);
        validate_ast(&exp->while_st.body, &act->while_st.body);
    } else if (exp->kind == PS_CMD_SUBSH) {
        TEST_ASSERT_EQUAL(PS_CMD_SUBSH, act->kind);
        validate_ast(&exp->subsh, &act->subsh);
    } else if (exp->kind == PS_CMD_BGROUP) {
        TEST_ASSERT_EQUAL(PS_CMD_BGROUP, act->kind);
        validate_ast(&exp->bgroup, &act->bgroup);
    } else if (exp->kind == PS_CMD_FOR) {
        TEST_ASSERT_EQUAL(PS_CMD_FOR, act->kind);
        validate_ast(&exp->for_st.body, &act->for_st.body);
        validate_word(&exp->for_st.ind, &act->for_st.ind);
        validate_words(&exp->for_st.vals, &act->for_st.vals);
    } else if (exp->kind == PS_CMD_FUNC) {
        TEST_ASSERT_EQUAL(PS_CMD_FUNC, act->kind);
        TEST_ASSERT_EQUAL_STRING(exp->func.name, act->func.name);
        validate_ast(&exp->func.body, &act->func.body);
    } else if (exp->kind == PS_CMD_SWITCH) {
        TEST_ASSERT_EQUAL(PS_CMD_SWITCH, act->kind);
        validate_word(&exp->switch_st.expr, &act->switch_st.expr);
        validate_cases(&exp->switch_st.cases, &act->switch_st.cases);
    } else {
        TEST_FAIL_MESSAGE("unexpected command type");
    }
}

static void validate_cmds(const da_cmd *exp, const da_cmd *act) {
    TEST_ASSERT_EQUAL_size_t(exp->size, act->size);

    for (size_t i = 0; i < act->size; ++i) {
        const ps_cmd *exp_cmd = &exp->data[i];
        const ps_cmd *cmd = &act->data[i];
        validate_cmd(exp_cmd, cmd);
    }
}

static void validate_pipeline(const ps_pline *exp, const ps_pline *act) {
    TEST_ASSERT_EQUAL_INT(exp->i, act->i);
    TEST_ASSERT_EQUAL_INT(exp->negated, act->negated);

    validate_cmds(&exp->cmds, &act->cmds);
}

static void validate_andor(const ps_andor *exp, const ps_andor *act) {
    TEST_ASSERT_EQUAL_INT(exp->i, act->i);
    TEST_ASSERT_EQUAL(exp->op, act->op);
    validate_pipeline(&exp->pline, &act->pline);
}

static void validate_andors(const da_andor *exp, const da_andor *act) {
    TEST_ASSERT_EQUAL_size_t(exp->size, act->size);

    for (size_t i = 0; i < act->size; ++i) {
        const ps_andor *exp_andor = &exp->data[i];
        const ps_andor *andor = &act->data[i];
        validate_andor(exp_andor, andor);
    }
}

static void validate_chain(const ps_chain *exp, const ps_chain *act) {
    TEST_ASSERT_EQUAL_INT(exp->i, act->i);
    TEST_ASSERT_EQUAL_INT(exp->bg, act->bg);
    validate_andors(&exp->andors, &act->andors);
}

static void validate_chains(const da_chain *exp, const da_chain *act) {
    TEST_ASSERT_EQUAL_size_t(exp->size, act->size);

    for (size_t i = 0; i < act->size; ++i) {
        const ps_chain *exp_chain = &exp->data[i];
        const ps_chain *chain = &act->data[i];
        validate_chain(exp_chain, chain);
    }
}

static void validate_ast(const ps_ast *exp, const ps_ast *act) {
    validate_chains(&exp->chains, &act->chains);
}

static int validate(const char *src, ps_ast *exp[], size_t n,
        ps_opt opts, int status, bool verify_ast, da_tok err_toks) {
    p = ps_create(src, strlen(src), opts);

    ps_ast *ast;

    for (size_t i = 0; i < n; ++i) {
        int ps_rv = ps_next(&p, &ast);

        TEST_ASSERT_EQUAL_INT(status, ps_rv);

        if (ps_rv == PS_NONE) {
            TEST_ASSERT_EQUAL_INT(n, i + 1);
            break;
        }

        if (ast) {
            size_t err_tok_n = 0;

            for (size_t ai = 0, ei = 0; ai < ast->toks.size; ++ai) {
                if (ast->toks.data[ai].err_tok) {
                    if (ei < err_toks.size)
                        assert_tok(err_toks.data[ei++], ast->toks.data[ai].tok);
                    ++err_tok_n;
                }
            }

            TEST_ASSERT_EQUAL_size_t(err_toks.size, err_tok_n);

            if (verify_ast) {
                validate_ast(exp[i], ast);
                ast_release(ast);
            }
        }
    }

    return 0;
}

static void validate_all(const char *src, ps_ast *exp) {
    ps_ast *asts[] = { exp };

    int rv = validate(src, asts, 1,
            (ps_opt){ .print_err = true, .parse_all = true },
            PS_OK, true, (da_tok){0});

    TEST_ASSERT_EQUAL_INT(0, rv);
}

static void validate_ok(const char *src, ps_ast *exp) {
    ps_ast *asts[] = { exp };

    int rv = validate(src, asts, 1,
            (ps_opt){ .print_err = true }, PS_OK, true, (da_tok){0});

    TEST_ASSERT_EQUAL_INT(0, rv);
}

static void validate_list(const char *src, ps_ast *exp[], size_t n) {
    int rv = validate(src, exp, n,
            (ps_opt){ .print_err = true }, PS_OK, true, (da_tok){0});

    TEST_ASSERT_EQUAL_INT(0, rv);
}

static void validate_alias(const char *src, ps_ast *exp) {
    ps_ast *asts[] = { exp };

    int rv = validate(src, asts, 1,
            (ps_opt){ .print_err = true, .aliases = &aliases },
            PS_OK, true, (da_tok){0});

    TEST_ASSERT_EQUAL_INT(0, rv);
}

static void validate_after_err(const char *src, ps_ast *exp, da_tok err_toks) {
    ps_ast *asts[] = { exp };

    TEST_ASSERT_EQUAL_INT(0,
        validate(src, asts, 1, (ps_opt){ .cont_on_err = true },
            PS_OK, exp, err_toks)
    );

    p = (ps_parse){0};
}

static void validate_fail(const char *src, ps_ast *exp) {
    ps_ast *asts[] = { exp };

    TEST_ASSERT_EQUAL_INT(0,
        validate(src, asts, 1, (ps_opt){0}, -1, exp, (da_tok){0})
    );

    p = (ps_parse){0};
}

/************ Fixture ************/

void setUp(void) {
    p = (ps_parse){0};
    aliases = (map_t){0};
}

void tearDown(void) {
    mp_free(&aliases, true);
}

/************ Tests ************/

void test_general_fail_rejections(void) {
    validate_fail("a & b", nullptr);
    validate_fail("echo hi >", nullptr);
    validate_fail("cmd |", nullptr);
    validate_fail("cmd &&", nullptr);
    validate_fail("cmd ||", nullptr);
    validate_fail("echo > |", nullptr);
    validate_fail("$(", nullptr);
    validate_fail("\"$(", nullptr);
}

void test_bg_is_final_token_should_pass(void) {
    ps_ast exp = AST_SMPL(I(0), ASYNC,
        CMD_SMPL(I(0), N(1), "a")
    );

    validate_ok("a &", &exp);
}

void test_cmd_one_word(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL(I(0), N(1), "a")
    );

    validate_ok("a", &exp);
}

void test_cmd_two_word(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD_SMPL(I(0), N(1), "a"),
            WORD_SMPL(I(2), N(1), "b")
        )
    );

    validate_ok("a b", &exp);
}

void test_cmd_many_word(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD_SMPL(I(0), N(3), "cmd"),
            WORD_SMPL(I(4), N(4), "arg1"),
            WORD_SMPL(I(9), N(4), "arg2"),
            WORD_SMPL(I(14), N(4), "arg3"),
            WORD_SMPL(I(19), N(4), "arg4")
        )
    );

    validate_ok("cmd arg1 arg2 arg3 arg4", &exp);
}

void test_two_cmd_pipeline(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL(I(0), N(1), "a"),
        CMD_SMPL(I(4), N(1), "b")
    );

    validate_ok("a | b", &exp);
}

void test_three_cmd_pipeline(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL(I(0), N(1), "a"),
        CMD_SMPL(I(4), N(1), "b"),
        CMD_SMPL(I(8), N(1), "c")
    );

    validate_ok("a | b | c", &exp);
}

void test_two_pipeline_and_if(void) {
    ps_ast exp = AST(CHAIN(I(0), SYNC,
        NOIF(I(0),
            CMD_SMPL(I(0), N(1), "a")
        ),
        ANDIF(I(5),
            CMD_SMPL(I(5), N(1), "b")
        )
    ));

    validate_ok("a && b", &exp);
}

void test_two_pipeline_or_if(void) {
    ps_ast exp = AST(CHAIN(I(0), SYNC,
        NOIF(I(0),
            CMD_SMPL(I(0), N(1), "a")
        ),
        ORIF(I(5),
            CMD_SMPL(I(5), N(1), "b")
        )
    ));

    validate_ok("a || b", &exp);
}

void test_container_control_flow(void) {
    ps_ast exp = AST(CHAIN(I(0), SYNC,
        NOIF(I(0),
            CMD(I(0),
                WORD_SMPL(I(0), N(2), "wc"),
                WORD_SMPL(I(3), N(2), "-l"),
                WORD_SMPL(I(6), N(8), "file.txt")
            ),
            CMD(I(17),
                WORD_SMPL(I(17), N(4), "grep"),
                WORD_SMPL(I(22), N(1), "3")
            )
        ),
        ANDIF(I(27),
            CMD(I(27),
                WORD_SMPL(I(27), N(4), "echo"),
                WORD(I(32), N(36),
                    PART_SMPL(I(32), N(36),
                        "there are three lines in file.txt!",
                        PS_Q_DOUBLE
                    )
                )
            )
        )
    ));

    validate_ok("wc -l file.txt | grep 3 && echo \"there are three "
            "lines in file.txt!\"", &exp);
}

void test_and_if_with_redirects(void) {
    ps_ast exp = AST(CHAIN(I(0), SYNC,
        NOIF(I(0),
            CMD_SMPL(I(0), N(1), "a")
        ),
        ANDIF(I(5),
            CMD_SMPL_R(I(5), N(1), "b",
                REDIR_SMPL(I(10), N(4), IO(1), APPEND_ON, "file")
            )
        )
    ));

    validate_ok("a && b >> file", &exp);
}

void test_or_if_then_and_if(void) {
    ps_ast exp = AST(CHAIN(I(0), SYNC,
        NOIF(I(0),
            CMD_SMPL(I(0), N(1), "a")
        ),
        ORIF(I(5),
            CMD_SMPL(I(5), N(1), "b")
        ),
        ANDIF(I(10),
            CMD_SMPL(I(10), N(1), "c")
        )
    ));

    validate_ok("a || b && c", &exp);
}

void test_redir_in(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL_R(I(0), N(3), "cat",
            REDIR_SMPL(I(6), N(9), IO(0), APPEND_OFF, "input.txt")
        )
    );

    validate_ok("cat < input.txt", &exp);
}

void test_redir_out(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL_R(I(0), N(2), "ls",
            REDIR_SMPL(I(5), N(8), IO(1), APPEND_OFF, "file.txt")
        )
    );

    validate_ok("ls > file.txt", &exp);
}

void test_redir_err(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_R(I(0),
            WORDS(
                WORD_SMPL(I(0), N(6), "solaar"),
                WORD_SMPL(I(7), N(4), "show")
            ),
            REDIR_SMPL(I(15), N(9), IO(2), APPEND_OFF, "/dev/null")
        )
    );

    validate_ok("solaar show 2> /dev/null", &exp);
}

void test_redir_append(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_R(I(0),
            WORDS(
                WORD_SMPL(I(0), N(4), "ping"),
                WORD_SMPL(I(5), N(7), "1.1.1.1")
            ),
            REDIR_SMPL(I(16), N(7), IO(1), APPEND_ON, "log.txt")
        )
    );

    validate_ok("ping 1.1.1.1 >> log.txt", &exp);
}

void test_multiple_redirects(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL_R(I(0), N(6), "syslog",
            REDIR_SMPL(I(9), N(6), IO(1), APPEND_OFF, "output"),
            REDIR_SMPL(I(18), N(7), IO(1), APPEND_OFF, "output2"),
            REDIR_SMPL(I(29), N(6), IO(2), APPEND_OFF, "errors")
        )
    );

    validate_ok("syslog > output > output2 2> errors", &exp);
}

void test_subshell_fail_rejections(void) {
    validate_fail("a > (b && c)", nullptr);
    validate_fail("(a |)", nullptr);
}

void test_subshell_simple_command(void) {
    ps_ast subsh = AST_SMPL(I(1), SYNC,
        CMD(I(1),
            WORD_SMPL(I(1), N(4), "echo"),
            WORD_SMPL(I(6), N(1), "x")
        )
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), subsh)
    );

    validate_ok("(echo x)", &exp);
}

void test_subshell_with_pipeline(void) {
    ps_ast subsh = AST_SMPL(I(1), SYNC,
        CMD_SMPL(I(1), N(1), "a"),
        CMD_SMPL(I(5), N(1), "b")
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), subsh)
    );

    validate_ok("(a | b)", &exp);
}

void test_subshell_with_andors(void) {
    ps_ast subsh = AST(CHAIN(I(1), SYNC,
        NOIF(I(1),
            CMD_SMPL(I(1), N(1), "a")
        ),
        ANDIF(I(6),
            CMD_SMPL(I(6), N(1), "b")
        )
    ));

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), subsh)
    );

    validate_ok("(a && b)", &exp);
}

void test_subshell_in_end_of_pipeline(void) {
    ps_ast subsh = AST_SMPL(I(5), SYNC,
        CMD_SMPL(I(5), N(1), "b")
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL(I(0), N(1), "a"),
        SUBSH(I(4), subsh)
    );

    validate_ok("a | (b)", &exp);
}

void test_subshell_in_beginning_of_pipeline(void) {
    ps_ast subsh = AST_SMPL(I(1), SYNC,
        CMD_SMPL(I(1), N(1), "a")
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), subsh),
        CMD_SMPL(I(6), N(1), "b")
    );

    validate_ok("(a) | b", &exp);
}

void test_subshell_in_end_of_andor(void) {
    ps_ast subsh = AST_SMPL(I(6), SYNC,
        CMD_SMPL(I(6), N(1), "b")
    );

    ps_ast exp = AST(CHAIN(I(0), SYNC,
        NOIF(I(0),
            CMD_SMPL(I(0), N(1), "a")
        ),
        ANDIF(I(5),
            SUBSH(I(5), subsh)
        )
    ));

    validate_ok("a && (b)", &exp);
}

void test_subshell_in_beginning_of_andor(void) {
    ps_ast subsh = AST_SMPL(I(1), SYNC,
        CMD_SMPL(I(1), N(1), "a")
    );

    ps_ast exp = AST(CHAIN(I(0), SYNC,
        NOIF(I(0),
            SUBSH(I(0), subsh)
        ),
        ANDIF(I(7),
            CMD_SMPL(I(7), N(1), "b")
        )
    ));

    validate_ok("(a) && b", &exp);
}

void test_subshell_with_complex_command(void) {
    ps_ast subsh = AST(CHAIN(I(1), ASYNC,
        NOIF(I(1),
            CMD_SMPL(I(1), N(1), "a")
        ),
        ANDIF(I(6),
            CMD_SMPL(I(6), N(1), "b"),
            CMD_SMPL(I(10), N(1), "c")
        ),
        ORIF(I(15),
            CMD_SMPL_R(I(15), N(1), "d",
                REDIR_SMPL(I(19), N(1), IO(1), APPEND_OFF, "e")
            )
        )
    ));

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), subsh)
    );

    validate_ok("(a && b | c || d > e &)", &exp);
}

void test_subshell_within_a_subshell(void) {
    ps_ast inner = AST_SMPL(I(2), SYNC,
        CMD_SMPL(I(2), N(1), "a")
    );

    ps_ast outer = AST_SMPL(I(1), SYNC,
        SUBSH(I(1), inner)
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), outer)
    );

    validate_ok("((a))", &exp);
}

void test_subshell_within_a_pipeline_in_a_subshell(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(
            I(0),
            AST_SMPL(I(1), SYNC,
                SUBSH(
                    I(1),
                    AST_SMPL(I(2), SYNC,
                        CMD_SMPL(I(2), N(1), "a")
                    )
                ),
                CMD_SMPL(I(7), N(1), "b")
            )
        )
    );

    validate_ok("((a) | b)", &exp);
}

void test_subshell_with_redirect(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH_R(I(0),
            AST_SMPL(I(1), SYNC,
                CMD_SMPL(I(1), N(1), "a")
            ),
            REDIR_SMPL(I(6), N(1), IO(1), APPEND_OFF, "b")
        )
    );

    validate_ok("(a) > b", &exp);
}

void test_subshell_with_multiple_redirects(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH_R(I(0),
            AST_SMPL(I(1), SYNC,
                CMD_SMPL(I(1), N(1), "a")
            ),
            REDIR_SMPL(I(6), N(1), IO(1), APPEND_OFF, "b"),
            REDIR_SMPL(I(11), N(1), IO(2), APPEND_OFF, "c"),
            REDIR_SMPL(I(16), N(1), IO(1), APPEND_ON, "d")
        )
    );

    validate_ok("(a) > b 2> c >> d", &exp);
}

void test_subshell_with_alias_expansion(void) {
    add_alias("p", "echo hello");

    ps_ast subsh = AST_SMPL(I(1), SYNC,
        CMD(I(1),
            WORD_SMPL(I(0), N(4), "echo"),
            WORD_SMPL(I(5), N(5), "hello")
        )
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), subsh)
    );

    validate_alias("(p)", &exp);
}

void test_subshell_with_complex_alias_expansion(void) {
    add_alias("bar", "baboom");

    ps_ast subsh = AST_SMPL(I(1), SYNC,
        CMD_SMPL(I(1), N(3), "foo"),
        CMD(I(7),
            WORD_SMPL(I(0), N(6), "baboom")
        ),
        CMD_SMPL(I(13), N(3), "bot")
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), subsh)
    );

    validate_alias("(foo | bar | bot)", &exp);
}

void test_subshell_with_quoted_alias_expansion(void) {
    add_alias("foo", "\"boom\"");

    ps_ast subsh = AST_SMPL(I(1), SYNC,
        CMD(I(1),
            WORD(I(0), N(6), PART_SMPL(I(0), N(6), "boom", PS_Q_DOUBLE))
        )
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), subsh),
        CMD_SMPL(I(8), N(3), "bar")
    );

    validate_alias("(foo) | bar", &exp);
}

void test_subshell_with_leading_white_space_alias(void) {
    add_alias("foo", "    boom");

    ps_ast subsh = AST_SMPL(I(1), SYNC,
        CMD(I(1),
            WORD_SMPL(I(4), N(4), "boom")
        )
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), subsh),
        CMD_SMPL(I(8), N(3), "bar")
    );

    validate_alias("(foo) | bar", &exp);
}

void test_double_nested_subshell_leading_white_space(void) {
    add_alias("foo", "    boom");

    ps_ast subsh_second = AST_SMPL(I(2), SYNC,
        CMD(I(2),
            WORD_SMPL(I(4), N(4), "boom")
        )
    );

    ps_ast subsh_first = AST_SMPL(I(1), SYNC,
        SUBSH(I(1), subsh_second)
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), subsh_first),
        CMD_SMPL(I(10), N(3), "bar")
    );

    validate_alias("((foo)) | bar", &exp);
}

void test_alias_spans_are_reflected_in_ast(void) {
    add_alias("bar", "baboom");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL(I(0), N(3), "foo"),
        CMD(I(6),
            WORD_SMPL(I(0), N(6), "baboom")
        ),
        CMD_SMPL(I(12), N(3), "bot")
    );

    validate_alias("foo | bar | bot", &exp);
}

void test_alias_simple_word(void) {
    add_alias("foo", "bar");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL(I(0), N(3), "bar")
    );

    validate_alias("foo", &exp);
}

void test_alias_multiple_words(void) {
    add_alias("foo", "bar bee boo");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD_SMPL(I(0), N(3), "bar"),
            WORD_SMPL(I(4), N(3), "bee"),
            WORD_SMPL(I(8), N(3), "boo")
        )
    );

    validate_alias("foo", &exp);
}

void test_alias_with_redirection(void) {
    add_alias("foo", "bar > bee");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL_R(I(0), N(3), "bar",
            REDIR_SMPL(I(6), N(3), IO(1), APPEND_OFF, "bee")
        )
    );
    validate_alias("foo", &exp);
}

void test_alias_with_multiple_redirections(void) {
    add_alias("foo", "bar > bee 2> boo");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL_R(I(0), N(3), "bar",
            REDIR_SMPL(I(6), N(3), IO(1), APPEND_OFF, "bee"),
            REDIR_SMPL(I(13), N(3), IO(2), APPEND_OFF, "boo")
        )
    );

    validate_alias("foo", &exp);
}

void test_alias_with_pipeline(void) {
    add_alias("foo", "bar | bee");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL(I(0), N(3), "bar"),
        CMD_SMPL(I(6), N(3), "bee")
    );

    validate_alias("foo", &exp);
}

void test_alias_with_andor(void) {
    add_alias("foo", "bar && bee");

    ps_ast exp = AST(CHAIN(I(0), SYNC,
        NOIF(I(0),
            CMD_SMPL(I(0), N(3), "bar")
        ),
        ANDIF(I(7),
            CMD_SMPL(I(7), N(3), "bee")
        )
    ));

    validate_alias("foo", &exp);
}

void test_alias_that_expands_into_pipeline(void) {
    add_alias("bar", "| bee");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD_SMPL(I(0), N(3), "foo"),
            WORD_SMPL(I(4), N(3), "bar")
        )
    );

    validate_alias("foo bar", &exp);
}

void test_alias_with_leading_white_space(void) {
    add_alias("foo", "    boom");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD_SMPL(I(4), N(4), "boom"),
            WORD_SMPL(I(4), N(3), "bar")
        )
    );

    validate_alias("foo bar", &exp);
}

void test_append_mode_is_set(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_R(I(0),
            WORDS(
                WORD_SMPL(I(0), N(4), "echo"),
                WORD_SMPL(I(5), N(1), "x")
            ),
            REDIR_SMPL(I(13), N(4), IO(123), APPEND_ON, "file")
        )
    );

    validate_ok("echo x 123>> file", &exp);
}

void test_io_number_fail_rejections(void) {
    validate_fail("echo 123>", nullptr);
    validate_fail("echo 123>>", nullptr);
    validate_fail("echo 123>> | next", nullptr);
    validate_fail("echo 123>> && next", nullptr);
    validate_fail("echo 123>> >out", nullptr);
}

void test_arbitrary_io_numbers(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL_R(I(0), N(1), "a",
            REDIR_SMPL(I(5), N(1), IO(1), APPEND_OFF, "f")
        ),
        CMD_SMPL_R(I(9), N(1), "a",
            REDIR_SMPL(I(14), N(1), IO(2), APPEND_OFF, "f")
        ),
        CMD_SMPL_R(I(18), N(1), "a",
            REDIR_SMPL(I(23), N(1), IO(3), APPEND_OFF, "f")
        ),
        CMD_SMPL_R(I(27), N(1), "a",
            REDIR_SMPL(I(35), N(1), IO(9999), APPEND_OFF, "f")
        ),
        CMD_SMPL_R(I(38), N(1), "a",
            REDIR_SMPL(I(44), N(1), IO(1), APPEND_ON, "f")
        ),
        CMD_SMPL_R(I(48), N(1), "a",
            REDIR_SMPL(I(54), N(1), IO(2), APPEND_ON, "f")
        ),
        CMD_SMPL_R(I(58), N(1), "a",
            REDIR_SMPL(I(64), N(1), IO(3), APPEND_ON, "f")
        ),
        CMD_SMPL_R(I(68), N(1), "a",
            REDIR_SMPL(I(77), N(1), IO(9999), APPEND_ON, "f")
        )
    );

    validate_ok(
        "a 1> f | a 2> f | a 3> f | a 9999> f |"
        "a 1>> f | a 2>> f | a 3>> f | a 9999>> f",
        &exp);
}

void test_multiple_arbitrary_io_number_redirects(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL_R(I(0), N(1), "a",
            REDIR_SMPL(I(5), N(3), IO(1), APPEND_OFF, "foo"),
            REDIR_SMPL(I(12), N(3), IO(2), APPEND_OFF, "123"),
            REDIR_SMPL(I(19), N(3), IO(35), APPEND_OFF, "bar"),
            REDIR_SMPL(I(29), N(3), IO(1003), APPEND_ON, "log")
        )
    );

    validate_ok("a 1> foo 2> 123 35>bar 1003>>log", &exp);
}

void test_io_number_not_consumed_when_white_space(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_R(I(0),
            WORDS(
                WORD_SMPL(I(0), N(1), "a"),
                WORD_SMPL(I(2), N(3), "123")
            ),
            REDIR_SMPL(I(7), N(3), IO(1), APPEND_OFF, "foo")
        )
    );

    validate_ok("a 123 >foo", &exp);
}

void test_argument_after_redirect(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_R(I(0),
            WORDS(
                WORD_SMPL(I(0), N(4), "echo"),
                WORD_SMPL(I(14), N(4), "tail")
            ),
            REDIR_SMPL(I(10), N(3), IO(123), APPEND_ON, "out")
        )
    );

    validate_ok("echo 123>>out tail", &exp);

}

void test_non_append_between_io_number_appends(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL_R(I(0), N(4), "echo",
            REDIR_SMPL(I(8), N(1), IO(3), APPEND_ON, "a"),
            REDIR_SMPL(I(11), N(1), IO(1), APPEND_OFF, "b"),
            REDIR_SMPL(I(16), N(1), IO(4), APPEND_ON, "c")
        )
    );

    validate_ok("echo 3>>a >b 4>>c", &exp);
}

void test_io_numbers_inside_subshells(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(
            I(0),
            AST_SMPL(I(1), SYNC,
                CMD_SMPL_R(I(1), N(4), "echo",
                    REDIR_SMPL(I(11), N(3), IO(123), APPEND_ON, "out")
                )
            )
        )
    );

    validate_ok("(echo 123>>out)", &exp);
}

void test_io_number_redirect_subshell_output(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH_R(I(0),
            AST_SMPL(I(1), SYNC,
                CMD_SMPL(I(1), N(4), "echo")
            ),
            REDIR_SMPL(I(12), N(3), IO(123), APPEND_ON, "out")
        )
    );

    validate_ok("(echo) 123>>out", &exp);
}

void test_andor_connected_commands_after_io_number_redirect(void) {
    ps_ast exp = AST(CHAIN(I(0), SYNC,
        NOIF(I(0),
            CMD_SMPL_R(I(0), N(4), "echo",
                REDIR_SMPL(I(10), N(3), IO(123), APPEND_ON, "out")
            )
        ),
        ANDIF(I(17),
            CMD_SMPL(I(17), N(4), "next")
        )
    ));

    validate_ok("echo 123>>out && next", &exp);
}

void test_fd_duplication_fail_rejections(void) {
    validate_fail("echo 1>&", nullptr);
    validate_fail("echo 1>&>", nullptr);
    validate_fail("echo 1>&||", nullptr);
    validate_fail("echo 1>&&", nullptr);
    validate_fail("echo 1>>&1", nullptr);
}

void test_fd_duplication(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_R(I(0),
            WORDS(
                WORD_SMPL(I(0), N(4), "echo"),
                WORD_SMPL(I(5), N(1), "x")
            ),
            REDIR_SMPL_FD(I(10), N(1), IO(2), APPEND_OFF, "1")
        )
    );

    validate_ok("echo x 2>&1", &exp);
}

void test_multiple_fd_duplications(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_R(I(0),
            WORDS(
                WORD_SMPL(I(0), N(4), "echo"),
                WORD_SMPL(I(5), N(1), "x")
            ),
            REDIR_SMPL_FD(I(10), N(1), IO(1), APPEND_OFF, "2"),
            REDIR_SMPL_FD(I(15), N(1), IO(2), APPEND_OFF, "1"),
            REDIR_FD(
                WORD_SMPL(I(22), N(1), "3"),
                IO(999),
                APPEND_OFF,
                RDR_IN
            )
        )
    );

    validate_ok("echo x 1>&2 2>&1 999<&3", &exp);
}

void test_file_redirections_after_fd_duplication(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_R(I(0),
            WORDS(
                WORD_SMPL(I(0), N(4), "echo"),
                WORD_SMPL(I(5), N(1), "x")
            ),
            REDIR_SMPL_FD(I(10), N(1), IO(1), APPEND_OFF, "2"),
            REDIR_SMPL(I(13), N(3), IO(1), APPEND_OFF, "out")
        )
    );

    validate_ok("echo x 1>&2 >out", &exp);
}

void test_white_space_between_fd_target_and_ampersand(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_R(I(0),
            WORDS(
                WORD_SMPL(I(0), N(4), "echo"),
                WORD_SMPL(I(5), N(1), "x")
            ),
            REDIR_SMPL_FD(I(13), N(1), IO(1), APPEND_OFF, "2")
        )
    );

    validate_ok("echo x 1>&   2", &exp);
}

/* lists */

void test_two_chain_list(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL(I(0), N(1), "a")
    );

    ps_ast exp2 = AST_SMPL(I(3), SYNC,
        CMD_SMPL(I(3), N(1), "b")
    );

    validate_list("a\n b", (ps_ast*[]){ &exp, &exp2 }, 2);
}

void test_async_and_sync_chains(void) {
    ps_ast exp = AST_SMPL(I(0), ASYNC,
        CMD_SMPL(I(0), N(1), "a")
    );

    ps_ast exp2 = AST_SMPL(I(5), SYNC,
        CMD_SMPL(I(5), N(1), "b")
    );

    validate_list("a &\n b", (ps_ast*[]){ &exp, &exp2 }, 2);
}

void test_list_with_andor_chains(void) {
    ps_ast exp = AST(CHAIN(I(0), SYNC,
        NOIF(I(0),
            CMD_SMPL(I(0), N(1), "a")
        ),
        ANDIF(I(5),
            CMD_SMPL(I(5), N(1), "b")
        )
    ));

    ps_ast exp2 = AST(CHAIN(I(8), SYNC,
        NOIF(I(8),
            CMD_SMPL(I(8), N(1), "c")
        ),
        ORIF(I(13),
            CMD_SMPL(I(13), N(1), "d")
        )
    ));

    validate_list("a && b\n c || d", (ps_ast*[]){ &exp, &exp2 }, 2);
}

void test_should_produce_no_err_toks_on_success(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL(I(0), N(1), "a")
    );

    validate_ok("a", &exp);
}

void test_parsing_if_statement(void) {
    ps_ast condition = AST_SMPL(I(3), SYNC,
        CMD_SMPL(I(3), N(1), "a")
    );

    ps_ast body = AST_SMPL(I(7), SYNC,
        CMD_SMPL(I(7), N(1), "b")
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_IF(I(0),
            IF_PARTS(IF_PART(condition, body))
        )
    );

    validate_ok("if a { b }", &exp);
}

void test_parsing_if_else_statement(void) {
    ps_ast condition = AST_SMPL(I(3), SYNC,
        CMD_SMPL(I(3), N(1), "a")
    );
    ps_ast body = AST_SMPL(I(7), SYNC,
        CMD_SMPL(I(7), N(1), "b")
    );

    ps_ast condition2 = AST_SMPL(I(19), SYNC,
        CMD_SMPL(I(19), N(1), "a")
    );
    ps_ast body2 = AST_SMPL(I(23), SYNC,
        CMD_SMPL(I(23), N(1), "b")
    );

    ps_ast body3 = AST_SMPL(I(34), SYNC,
        CMD_SMPL(I(34), N(1), "b")
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_IF(I(0),
            IF_PARTS(
                IF_PART(condition, body),
                IF_PART(condition2, body2),
                ELSE_PART(body3)
            )
        )
    );

    validate_ok("if a { b } else if a { b } else { b }", &exp);
}


void test_parsing_while_statement(void) {
    ps_ast condition = AST_SMPL(I(6), SYNC,
        CMD_SMPL(I(6), N(1), "a")
    );

    ps_ast body = AST_SMPL(I(10), SYNC,
        CMD_SMPL(I(10), N(1), "b")
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_WHILE(I(0), condition, body)
    );

    validate_ok("while a { b }", &exp);
}

void test_parsing_for_statement(void) {
    ps_ast body = AST_SMPL(I(13), SYNC,
        CMD_SMPL(I(13), N(1), "b")
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_FOR(I(0),
            WORD_SMPL(I(4), N(1), "i"),
            WORD_SMPL(I(9), N(1), "a"),
            body
        )
    );

    validate_ok("for i in a { b }", &exp);
}

void test_parsing_function(void) {
    ps_ast body = AST_SMPL(I(8), SYNC,
        CMD_SMPL(I(8), N(1), "a")
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_FUNC(I(0), "foo", body)
    );

    validate_ok("foo() { a }", &exp);
}

void test_parsing_brace_group(void) {
    ps_ast bgroup = AST_SMPL(I(2), SYNC,
        CMD(I(2),
            WORD_SMPL(I(2), N(4), "echo"),
            WORD_SMPL(I(7), N(1), "x")
        )
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        BGROUP(I(0), bgroup)
    );

    validate_ok("{ echo x }", &exp);
}

void test_negated_pipeline(void) {
    ps_ast exp = AST(CHAIN(I(0), SYNC,
        NEGATED(I(0),
            CMD_SMPL(I(2), N(3), "foo"),
            CMD_SMPL(I(8), N(3), "bar")
        )
    ));

    validate_ok("! foo | bar", &exp);
}

void test_multiple_pipeline_negations(void) {
    ps_ast exp = AST(CHAIN(I(0), SYNC,
        NEGATED(I(0),
            CMD_SMPL(I(6), N(3), "foo")
        )
    ));

    validate_ok("! ! ! foo", &exp);
    mp_free(&aliases, true);

    exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL(I(8), N(3), "foo")
    );


    validate_ok("! ! ! ! foo", &exp);
}

void test_parse_switch_statement(void) {
    ps_ast case_body = AST_SMPL(I(23), SYNC,
        CMD_SMPL(I(23), N(4), "true")
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SWITCH(I(0),
            WORD_SMPL(I(7), N(3), "foo"),
            CASE(
                case_body,
                WORD_SMPL(I(18), N(3), "bar")
            )
        )
    );

    validate_ok("switch foo { case bar; true }", &exp);
}

void test_parse_switch_statement_with_multiple_cases(void) {
    ps_ast case_body = AST_SMPL(I(23), SYNC,
        CMD_SMPL(I(23), N(4), "true")
    );

    ps_ast case_body2 = AST_SMPL(I(39), SYNC,
        CMD_SMPL(I(39), N(5), "false")
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SWITCH(I(0),
            WORD_SMPL(I(7), N(3), "foo"),
            CASE(
                case_body,
                WORD_SMPL(I(18), N(3), "bar")
            ),
            CASE(
                case_body2,
                WORD_SMPL(I(34), N(3), "foo")
            )
        )
    );

    validate_ok("switch foo { case bar; true; case foo; false }", &exp);
}

void test_empty_single_quotes(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0), WORD(I(0), N(2), PART(I(0), N(2), PS_Q_SINGLE)))
    );

    validate_ok("''", &exp);
}

void test_whitespace_only_single_quotes(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0), WORD_SGLQ(I(0), N(5), "   "))
    );

    validate_ok("'   '", &exp);
}

void test_single_quote_backslash(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0), WORD_SGLQ(I(0), N(3), "\\"))
    );

    validate_ok("'\\'", &exp);
}

void test_empty_double_quotes(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0), WORD(I(0), N(2), PART(I(0), N(2), PS_Q_DOUBLE)))
    );

    validate_ok("\"\"", &exp);
}

void test_whitespace_only_double_quotes(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0), WORD_DBLQ(I(0), N(5), "   "))
    );

    validate_ok("\"   \"", &exp);
}

void test_mixed_double_quotes_and_no_quotes(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD(I(0), N(11),
                PART_SMPL(I(0), N(1), "a", PS_Q_NONE),
                PART_SMPL(I(1), N(3), "b", PS_Q_DOUBLE),
                PART_SMPL(I(4), N(1), "c", PS_Q_NONE),
                PART(I(5), N(2), PS_Q_DOUBLE),
                PART_SMPL(I(7), N(3), "d", PS_Q_DOUBLE),
                PART_SMPL(I(10), N(1), "e", PS_Q_NONE)
            )
        )
    );

    validate_ok("a\"b\"c\"\"\"d\"e", &exp);
}

void test_mixed_single_quotes_and_no_quotes(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD(I(0), N(11),
                PART_SMPL(I(0), N(1), "a", PS_Q_NONE),
                PART_SMPL(I(1), N(3), "b", PS_Q_SINGLE),
                PART_SMPL(I(4), N(1), "c", PS_Q_NONE),
                PART(I(5), N(2), PS_Q_SINGLE),
                PART_SMPL(I(7), N(3), "d", PS_Q_SINGLE),
                PART_SMPL(I(10), N(1), "e", PS_Q_NONE)
            )
        )
    );

    validate_ok("a'b'c'''d'e", &exp);
}

void test_mixed_quotes_and_no_quotes(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD(I(0), N(21),
                PART_SMPL(I(0), N(1), "a", PS_Q_NONE),
                PART_SMPL(I(1), N(3), "b", PS_Q_SINGLE),
                PART_SMPL(I(4), N(3), "c", PS_Q_DOUBLE),
                PART_SMPL(I(7), N(3), "d", PS_Q_SINGLE),
                PART_SMPL(I(10), N(3), "e", PS_Q_DOUBLE),
                PART_SMPL(I(13), N(1), "f", PS_Q_NONE),
                PART_SMPL(I(14), N(3), "g", PS_Q_SINGLE),
                PART(I(17), N(2), PS_Q_DOUBLE),
                PART(I(19), N(2), PS_Q_SINGLE)
            )
        )
    );

    validate_ok("a'b'\"c\"'d'\"e\"f'g'\"\"''", &exp);
}

void test_white_space_between_fd_out_and_io_number(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL_R(I(0), N(3), "foo",
            REDIR_SMPL_FD(I(9), N(3), IO(1), APPEND_OFF, "123")
        )
    );

    validate_ok("foo >&   123", &exp);
}

void test_word_with_escapes(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD(I(0), N(16),
                PART(I(0), N(7), PS_Q_NONE,
                    ATOM_TEXT("foo"),
                    ATOM_ESC("b"),
                    ATOM_TEXT("ar")
                ),
                PART(I(7), N(9), PS_Q_DOUBLE,
                    ATOM_TEXT("bee"),
                    ATOM_ESC("b"),
                    ATOM_TEXT("az")
                )
            )
        )
    );

    validate_ok("foo\\bar\"bee\\baz\"", &exp);
}

void test_word_with_cmdsub(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD(I(0), N(14),
                PART(I(0), N(5), PS_Q_NONE,
                    ATOM_TEXT("a"),
                    ATOM_CMDSUB(
                        AST_SMPL(I(3), SYNC, CMD_SMPL(I(3), N(1), "b"))
                    )
                ),
                PART(I(5), N(8), PS_Q_DOUBLE,
                    ATOM_TEXT("c"),
                    ATOM_CMDSUB(
                        AST_SMPL(I(9), SYNC, CMD_SMPL(I(9), N(1), "d"))
                    ),
                    ATOM_TEXT("e")
                ),
                PART(I(13), N(1), PS_Q_NONE,
                    ATOM_TEXT("f")
                )
            )
        )
    );

    validate_ok("a$(b)\"c$(d)e\"f", &exp);
}

void test_word_with_complex_cmdsub(void) {
    ps_ast cmdsub = AST_SMPL(I(3), SYNC,
        CMD(I(3),
            WORD(I(3), N(1),
                PART(I(3), N(1), PS_Q_NONE, ATOM_TEXT("a"))
            ),
            WORD(I(5), N(11),
                PART(I(5), N(3), PS_Q_DOUBLE, ATOM_TEXT("b")),
                PART(I(8), N(4), PS_Q_SINGLE, ATOM_TEXT("$(")),
                PART(I(12), N(4), PS_Q_DOUBLE, ATOM_ESC("$"))
            )
        )
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD(I(0), N(20),
                PART(I(0), N(19), PS_Q_DOUBLE,
                    ATOM_CMDSUB(cmdsub),
                    ATOM_TEXT("c")
                ),
                PART(I(19), N(1), PS_Q_NONE,
                    ATOM_TEXT("d")
                )
            ),
            WORD_SMPL(I(21), N(1), "e")
        )
    );

    validate_ok("\"$(a \"b\"'$('\"\\$\")c\"d e", &exp);
}

void test_word_with_procsub(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD(I(0), N(14),
                PART(I(0), N(5), PS_Q_NONE,
                    ATOM_TEXT("a"),
                    ATOM_PROCSUB(
                        AST_SMPL(I(3), SYNC, CMD_SMPL(I(3), N(1), "b"))
                    )
                ),
                PART(I(5), N(8), PS_Q_DOUBLE,
                    ATOM_TEXT("c"),
                    ATOM_PROCSUB(
                        AST_SMPL(I(9), SYNC, CMD_SMPL(I(9), N(1), "d"))
                    ),
                    ATOM_TEXT("e")
                ),
                PART(I(13), N(1), PS_Q_NONE,
                    ATOM_TEXT("f")
                )
            )
        )
    );

    validate_ok("a<(b)\"c<(d)e\"f", &exp);
}

void test_word_with_variable(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD(I(0), N(17),
                PART(I(0), N(5), PS_Q_NONE,
                    ATOM_TEXT("a"),
                    ATOM_VAR("foo")
                ),
                PART(I(5), N(6), PS_Q_DOUBLE,
                    ATOM_VAR("bar")
                ),
                PART(I(11), N(6), PS_Q_SINGLE,
                    ATOM_TEXT("$bee")
                )
            )
        )
    );

    validate_ok("a$foo\"$bar\"'$bee'", &exp);
}

void test_word_with_consecutive_variables(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD(I(0), N(20),
                PART(I(0), N(9), PS_Q_NONE,
                    ATOM_VAR("foo"),
                    ATOM_VAR("boom")
                ),
                PART(I(9), N(11), PS_Q_DOUBLE,
                    ATOM_VAR("bar"),
                    ATOM_VAR("bomb")
                )
            )
        )
    );

    validate_ok("$foo$boom\"$bar$bomb\"", &exp);
}

void test_unterminated_quote_fails(void) {
    ps_ast exp = AST_SMPL(I(1), SYNC,
        CMD(I(1),
            WORD(I(1), N(4),
                PART(I(1), N(4), PS_Q_SINGLE,
                    ATOM_TEXT("foo")
                )
            )
        )
    );

    const char *src = " 'foo";

    da_tok err_toks = (da_tok){
        .size = 1,
        .data = &(lx_tok){ LX_TOK_EOF, .start = &src[5], .end = &src[5] }
    };

    validate_after_err(src, &exp, err_toks);
}

void test_input_ends_with_unterminated_quote(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD(I(0), N(1),
                PART(I(0), N(1), PS_Q_DOUBLE)
            )
        )
    );

    const char *src = "\"";

    da_tok err_toks = (da_tok){
        .size = 1,
        .data = &(lx_tok){ LX_TOK_EOF, .start = &src[1], .end = &src[1] }
    };

    validate_after_err("\"", &exp, err_toks);
}

void test_parsing_after_nested_word_syntax_error(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD(I(0), N(6),
                PART(I(0), N(6), PS_Q_DOUBLE,
                    ATOM_CMDSUB(AST_SMPL(I(3), SYNC, CMD(I(3))))
                )
            ),
            WORD_SMPL(I(7), N(3), "foo")
        )
    );

    const char *src = "\"$(|)\" foo";

    da_tok err_toks = (da_tok){
        .size = 1,
        .data = (lx_tok[]){
            (lx_tok){ LX_TOK_PIPE, .start = &src[3], .end = &src[4] },
        }
    };

    validate_after_err(src, &exp, err_toks);
}

void test_parsing_after_subshell_with_syntax_error(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), AST_SMPL(I(1), SYNC, CMD(I(1)))),
        CMD_SMPL(I(6), N(3), "foo")
    );

    const char *src = "(|) | foo";

    da_tok err_toks = (da_tok){
        .size = 1,
        .data = (lx_tok[]){
            (lx_tok){ LX_TOK_PIPE, .start = &src[1], .end = &src[2] },
        }
    };

    validate_after_err(src, &exp, err_toks);
}

void test_escaping_atom_types(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD(I(0), N(14),
                PART(I(0), N(14), PS_Q_NONE,
                    ATOM_ESC("$"),
                    ATOM_TEXT("foo"),
                    ATOM_ESC("\""),
                    ATOM_ESC(" "),
                    ATOM_ESC("\\"),
                    ATOM_TEXT("bar")
                )
            )
        )
    );

    validate_ok("\\$foo\\\"\\ \\\\bar", &exp);
}

void test_quote_followed_by_list_delim(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0), WORD_SGLQ(I(0), N(6), "foo "))
    );

    ps_ast exp2 = AST_SMPL(I(8), SYNC,
        CMD_SMPL(I(8), N(3), "bar")
    );

    validate_list("'foo '\n bar", (ps_ast*[]){ &exp, &exp2 }, 2);
}

void test_delim_after_cmdsub_syntax_error(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD(I(0), N(14),
                PART(I(0), N(14), PS_Q_DOUBLE,
                    ATOM_CMDSUB(
                        AST_SMPL(I(3), SYNC,
                            CMD_SMPL(I(3), N(3), "pwd")
                        )
                    ),
                    ATOM_TEXT("|hello")
                )
            )
        )
    );

    validate_ok("\"$(pwd)|hello\"", &exp);
}

void test_simple_hdoc(void) {
    const char *str =
        "cat <<EOF\n"
        "foo\n"
        "bar\n"
        "EOF\n"
        "bee";

    ps_ast exp = AST(
        CHAIN(I(0), SYNC,
            NOIF(I(0),
                CMD_R(I(0),
                    WORDS(WORD_SMPL(I(0), N(3), "cat")),
                    REDIR_HDOC(
                        "foo\nbar\n", WORD_SMPL(I(6), N(3), "EOF"),
                        IO(0)
                    )
                )
            )
        ),
        CHAIN_SMPL(I(22), SYNC, CMD_SMPL(I(22), N(3), "bee"))
    );

    validate_all(str, &exp);
}

void test_multiple_hdocs(void) {
    const char *str =
        "cat <<EOF <<EOF2\n"
        " a b\n"
        "EOF\n"
        "| > '\n"
        "EOF2\n"
        "good";

    ps_ast exp = AST(
        CHAIN(I(0), SYNC,
            NOIF(I(0),
                CMD_R(I(0),
                    WORDS(WORD_SMPL(I(0), N(3), "cat")),
                    REDIR_HDOC(" a b\n", WORD_SMPL(I(6), N(3), "EOF"), IO(0)),
                    REDIR_HDOC("| > '\n", WORD_SMPL(I(12), N(4), "EOF2"), IO(0))
                )
            )
        ),
        CHAIN_SMPL(I(37), SYNC, CMD_SMPL(I(37), N(4), "good"))
    );

    validate_all(str, &exp);
}

void test_hdoc_delim_with_leading_white_space(void) {
    const char *str = "cat <<   EOF\n"
        "foo\n"
        "EOF\n"
        "good";

    ps_ast exp = AST(
        CHAIN(I(0), SYNC,
            NOIF(I(0),
                CMD_R(I(0),
                    WORDS(WORD_SMPL(I(0), N(3), "cat")),
                    REDIR_HDOC("foo\n", WORD_SMPL(I(9), N(3), "EOF"), IO(0))
                )
            )
        ),
        CHAIN_SMPL(I(21), SYNC, CMD_SMPL(I(21), N(4), "good"))
    );

    validate_all(str, &exp);
}

void test_hdoc_delim_with_quoted_whitespace(void) {
    const char *str = "cat <<'   '\"   \"\n"
        "foo\n"
        "'   '\"   \"\n"
        "good";

    ps_ast exp = AST(
        CHAIN(I(0), SYNC,
            NOIF(I(0),
                CMD_R(I(0),
                    WORDS(WORD_SMPL(I(0), N(3), "cat")),
                    REDIR_HDOC(
                        "foo\n",
                        WORD(I(6), N(10),
                            PART_SMPL(I(6), N(5), "   ", PS_Q_SINGLE),
                            PART_SMPL(I(11), N(5), "   ", PS_Q_DOUBLE)
                        ),
                        IO(0)
                    )
                )
            )
        ),
        CHAIN_SMPL(I(32), SYNC, CMD_SMPL(I(32), N(4), "good"))
    );

    validate_all(str, &exp);
}

void test_hdoc_delim_with_cmdsub(void) {
    const char *str = "cat <<a$( b )c\n"
        "foo\n"
        "a$( b )c\n"
        "good";

    ps_ast cmdsub = AST_SMPL(I(10), SYNC, CMD_SMPL(I(10), N(1), "b"));

    ps_ast exp = AST(
        CHAIN(I(0), SYNC,
            NOIF(I(0),
                CMD_R(I(0),
                    WORDS(WORD_SMPL(I(0), N(3), "cat")),
                    REDIR_HDOC(
                        "foo\n",
                        WORD(I(6), N(8),
                            PART(I(6), N(8), PS_Q_NONE,
                                ATOM_TEXT("a"),
                                ATOM_CMDSUB(cmdsub),
                                ATOM_TEXT("c")
                            )
                        ),
                        IO(0)
                    )
                )
            )
        ),
        CHAIN_SMPL(I(28), SYNC, CMD_SMPL(I(28), N(4), "good"))
    );

    validate_all(str, &exp);
}

void test_continue_parsing_line_after_hdoc(void) {
    const char *str =
        "cat <<EOF; foo\n"
        "bar\n"
        "EOF\n"
        "bee";

    ps_ast exp = AST(
        CHAIN(I(0), SYNC,
            NOIF(I(0),
                CMD_R(I(0),
                    WORDS(WORD_SMPL(I(0), N(3), "cat")),
                    REDIR_HDOC("bar\n", WORD_SMPL(I(6), N(3), "EOF"), IO(0))
                )
            )
        ),
        CHAIN_SMPL(I(11), SYNC, CMD_SMPL(I(11), N(3), "foo")),
        CHAIN_SMPL(I(23), SYNC, CMD_SMPL(I(23), N(3), "bee"))
    );

    validate_all(str, &exp);
}

void test_parsing_home_atom(void) {
    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0), WORD(I(0), N(1),
            PART(I(0), N(1), PS_Q_NONE,
                ATOM_HOME()
            )
        ))
    );

    validate_all("~", &exp);
}

int main(void) {
    UNITY_BEGIN();

    lx_init();

    RUN_TEST(test_general_fail_rejections);
    RUN_TEST(test_bg_is_final_token_should_pass);
    RUN_TEST(test_cmd_one_word);
    RUN_TEST(test_cmd_two_word);
    RUN_TEST(test_cmd_many_word);
    RUN_TEST(test_two_cmd_pipeline);
    RUN_TEST(test_three_cmd_pipeline);
    RUN_TEST(test_two_pipeline_and_if);
    RUN_TEST(test_two_pipeline_or_if);
    RUN_TEST(test_container_control_flow);
    RUN_TEST(test_and_if_with_redirects);
    RUN_TEST(test_or_if_then_and_if);
    RUN_TEST(test_redir_in);
    RUN_TEST(test_redir_out);
    RUN_TEST(test_redir_err);
    RUN_TEST(test_redir_append);
    RUN_TEST(test_multiple_redirects);

    /* subshell */
    RUN_TEST(test_subshell_fail_rejections);
    RUN_TEST(test_subshell_simple_command);
    RUN_TEST(test_subshell_with_pipeline);
    RUN_TEST(test_subshell_with_andors);
    RUN_TEST(test_subshell_in_end_of_pipeline);
    RUN_TEST(test_subshell_in_beginning_of_pipeline);
    RUN_TEST(test_subshell_in_end_of_andor);
    RUN_TEST(test_subshell_in_beginning_of_andor);
    RUN_TEST(test_subshell_with_complex_command);
    RUN_TEST(test_subshell_within_a_subshell);
    RUN_TEST(test_subshell_within_a_pipeline_in_a_subshell);
    RUN_TEST(test_subshell_with_redirect);
    RUN_TEST(test_subshell_with_multiple_redirects);

    /* alias expansion */
    RUN_TEST(test_subshell_with_alias_expansion);
    RUN_TEST(test_subshell_with_complex_alias_expansion);
    RUN_TEST(test_subshell_with_quoted_alias_expansion);
    RUN_TEST(test_subshell_with_leading_white_space_alias);
    RUN_TEST(test_double_nested_subshell_leading_white_space);
    RUN_TEST(test_alias_spans_are_reflected_in_ast);
    RUN_TEST(test_alias_simple_word);
    RUN_TEST(test_alias_multiple_words);
    RUN_TEST(test_alias_with_redirection);
    RUN_TEST(test_alias_with_multiple_redirections);
    RUN_TEST(test_alias_with_pipeline);
    RUN_TEST(test_alias_with_andor);
    RUN_TEST(test_alias_that_expands_into_pipeline);
    RUN_TEST(test_alias_with_leading_white_space);

    /* variable io numbers */
    RUN_TEST(test_io_number_fail_rejections);
    RUN_TEST(test_append_mode_is_set);
    RUN_TEST(test_arbitrary_io_numbers);
    RUN_TEST(test_multiple_arbitrary_io_number_redirects);
    RUN_TEST(test_io_number_not_consumed_when_white_space);
    RUN_TEST(test_argument_after_redirect);
    RUN_TEST(test_non_append_between_io_number_appends);
    RUN_TEST(test_io_numbers_inside_subshells);
    RUN_TEST(test_io_number_redirect_subshell_output);
    RUN_TEST(test_andor_connected_commands_after_io_number_redirect);

    /* file descriptor duplication */
    RUN_TEST(test_fd_duplication_fail_rejections);
    RUN_TEST(test_fd_duplication);
    RUN_TEST(test_multiple_fd_duplications);
    RUN_TEST(test_file_redirections_after_fd_duplication);
    RUN_TEST(test_white_space_between_fd_target_and_ampersand);

    RUN_TEST(test_two_chain_list);
    RUN_TEST(test_async_and_sync_chains);
    RUN_TEST(test_list_with_andor_chains);
    RUN_TEST(test_should_produce_no_err_toks_on_success);
    RUN_TEST(test_parsing_if_statement);
    RUN_TEST(test_parsing_if_else_statement);
    RUN_TEST(test_parsing_while_statement);
    RUN_TEST(test_parsing_for_statement);
    RUN_TEST(test_parsing_brace_group);
    RUN_TEST(test_negated_pipeline);
    RUN_TEST(test_multiple_pipeline_negations);
    RUN_TEST(test_parse_switch_statement);
    RUN_TEST(test_parse_switch_statement_with_multiple_cases);
    RUN_TEST(test_parsing_function);

    /* words */
    RUN_TEST(test_empty_single_quotes);
    RUN_TEST(test_whitespace_only_single_quotes);
    RUN_TEST(test_single_quote_backslash);
    RUN_TEST(test_empty_double_quotes);
    RUN_TEST(test_whitespace_only_double_quotes);
    RUN_TEST(test_mixed_double_quotes_and_no_quotes);
    RUN_TEST(test_mixed_single_quotes_and_no_quotes);
    RUN_TEST(test_mixed_quotes_and_no_quotes);
    RUN_TEST(test_white_space_between_fd_out_and_io_number);
    RUN_TEST(test_word_with_escapes);
    RUN_TEST(test_word_with_cmdsub);
    RUN_TEST(test_word_with_complex_cmdsub);
    RUN_TEST(test_word_with_procsub);
    RUN_TEST(test_word_with_variable);
    RUN_TEST(test_word_with_consecutive_variables);
    RUN_TEST(test_unterminated_quote_fails);
    RUN_TEST(test_input_ends_with_unterminated_quote);
    RUN_TEST(test_parsing_after_nested_word_syntax_error);
    RUN_TEST(test_parsing_after_subshell_with_syntax_error);
    RUN_TEST(test_escaping_atom_types);
    RUN_TEST(test_quote_followed_by_list_delim);
    RUN_TEST(test_delim_after_cmdsub_syntax_error);
    RUN_TEST(test_simple_hdoc);
    RUN_TEST(test_multiple_hdocs);
    RUN_TEST(test_hdoc_delim_with_leading_white_space);
    RUN_TEST(test_hdoc_delim_with_quoted_whitespace);
    RUN_TEST(test_hdoc_delim_with_cmdsub);
    RUN_TEST(test_continue_parsing_line_after_hdoc);
    RUN_TEST(test_parsing_home_atom);

    return UNITY_END();
}
