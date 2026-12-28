#include "unity.h"
#include "parser.h"
#include "test_common.h"

static map_t aliases;
static ps_parse p;
ps_source *source;
bool alias_active;

/******************** DSL ********************/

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

#define PART_IMP(_i, _n, _quote, _alias, ...) \
    ({ \
        if (!alias_active) { \
            TEST_ASSERT_NOT_NULL(source); \
            TEST_ASSERT_LESS_OR_EQUAL(strlen(source->data), _i + _n); \
        } \
        ((ps_part){ \
            .start = alias_active ? nullptr : &source->data[_i], \
            .end = alias_active ? nullptr : &source->data[_i + _n], \
            .quote = _quote, \
            .atoms = ATOMS(__VA_ARGS__) \
        }); \
    })

#define PART(_i, _n, _quote, ...) \
    PART_IMP(_i, _n, _quote, false, __VA_ARGS__)

#define PART_ALIAS(_i, _n, _quote, ...) \
    PART_IMP(_i, _n, _quote, true, __VA_ARGS__)

#define PART_ALIAS_SMPL(_i, _n, _raw, _quote) \
    PART_IMP(_i, _n, _quote, true, ATOM_TEXT(_raw))

#define PART_SMPL(_i, _n, _raw, _quote, ...) \
    PART_IMP(_i, _n, _quote, false, ATOM_TEXT(_raw))

#define WORD_IMPL(_i, _n, _alias, ...) \
    ({ \
        if (!alias_active) { \
            TEST_ASSERT_NOT_NULL(source); \
            TEST_ASSERT_LESS_OR_EQUAL(strlen(source->data), _i + _n); \
        } \
        ((ps_word){ \
            .start = alias_active ? nullptr : &source->data[_i], \
            .end = alias_active ? nullptr : &source->data[_i + _n], \
            .parts = PARTS(__VA_ARGS__), \
        }); \
    })

#define WORD(_i, _n, ...) \
    WORD_IMPL(_i, _n, false, __VA_ARGS__)

#define WORD_ALIAS(_i, _n, ...) \
    WORD_IMPL(_i, _n, true, __VA_ARGS__)

#define WORD_SMPL(_i, _n, _raw) \
    WORD_IMPL(_i, _n, false, PART_SMPL(_i, _n, _raw, PS_Q_NONE))

#define WORD_DBLQ(_i, _n, _raw) \
    WORD_IMPL(_i, _n, false, PART_SMPL(_i, _n, _raw, PS_Q_DOUBLE))

#define WORD_SGLQ(_i, _n, _raw) \
    WORD_IMPL(_i, _n, false, PART_SMPL(_i, _n, _raw, PS_Q_SINGLE))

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
    ({ \
        alias_active = true; \
        mp_add(&aliases, _alias, strlen(_alias), (void *)_value, false); \
    })

static void validate_ast(const ps_ast *exp, const ps_ast *act);

static void set(const char *s) {
    source = ast_src_create(s, strlen(s));
}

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
    if (!alias_active) {
        TEST_ASSERT_EQUAL_PTR(exp->start, act->start);
        TEST_ASSERT_EQUAL_PTR(exp->end, act->end);
    }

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
    if (!alias_active) {
        TEST_ASSERT_EQUAL_PTR(exp->start, act->start);
        TEST_ASSERT_EQUAL_PTR(exp->end, act->end);
    }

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

static int validate(ps_ast *exp[], size_t n, ps_opt opts, int status,
        bool verify_ast, da_tok err_toks) {
    p = ps_create(opts);
    ps_ast *ast;

    for (size_t i = 0; i < n; ++i) {
        int ps_rv = ps_next(&p, source, &ast);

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

static void validate_all(ps_ast *exp) {
    ps_ast *asts[] = { exp };

    int rv = validate(asts, 1,
            (ps_opt){ .print_err = true, .parse_all = true },
            PS_OK, true, (da_tok){0});

    TEST_ASSERT_EQUAL_INT(0, rv);
}

static void validate_ok(ps_ast *exp) {
    ps_ast *asts[] = { exp };

    int rv = validate(asts, 1,
            (ps_opt){ .print_err = true }, PS_OK, true, (da_tok){0});

    TEST_ASSERT_EQUAL_INT(0, rv);
}

static void validate_list(ps_ast *exp[], size_t n) {
    int rv = validate(exp, n,
            (ps_opt){ .print_err = true }, PS_OK, true, (da_tok){0});

    TEST_ASSERT_EQUAL_INT(0, rv);
}

static void validate_alias(ps_ast *exp) {
    ps_ast *asts[] = { exp };

    int rv = validate(asts, 1,
            (ps_opt){ .print_err = true, .aliases = &aliases },
            PS_OK, true, (da_tok){0});

    TEST_ASSERT_EQUAL_INT(0, rv);
}

static void validate_after_err(ps_ast *exp, da_tok err_toks) {
    ps_ast *asts[] = { exp };

    TEST_ASSERT_EQUAL_INT(0,
        validate(asts, 1, (ps_opt){ .cont_on_err = true },
            PS_OK, exp, err_toks)
    );

    p = (ps_parse){0};
}

static void validate_fail(const char *s) {
    set(s);

    ps_ast *asts[] = { nullptr };

    TEST_ASSERT_EQUAL_INT(0,
        validate(asts, 1, (ps_opt){0}, -1, false, (da_tok){0})
    );

    p = (ps_parse){0};
}

/************ Fixture ************/

void setUp(void) {
    p = (ps_parse){0};
    aliases = (map_t){0};
    alias_active = false;
}

void tearDown(void) {
    mp_free(&aliases, false);

    if (source)
        ast_src_unref(source);
}

/************ Tests ************/

void test_general_fail_rejections(void) {
    validate_fail("a & b");
    validate_fail("echo hi >");
    validate_fail("cmd |");
    validate_fail("cmd &&");
    validate_fail("cmd ||");
    validate_fail("echo > |");
    validate_fail("$(");
    validate_fail("\"$(");
}

void test_bg_is_final_token_should_pass(void) {
    set("a &");

    ps_ast exp = AST_SMPL(I(0), ASYNC,
        CMD_SMPL(I(0), N(1), "a")
    );

    validate_ok(&exp);
}

void test_cmd_one_word(void) {
    set("a");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL(I(0), N(1), "a")
    );

    validate_ok(&exp);
}

void test_cmd_two_word(void) {
    set("a b");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD_SMPL(I(0), N(1), "a"),
            WORD_SMPL(I(2), N(1), "b")
        )
    );

    validate_ok(&exp);
}

void test_cmd_many_word(void) {
    set("cmd arg1 arg2 arg3 arg4");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD_SMPL(I(0), N(3), "cmd"),
            WORD_SMPL(I(4), N(4), "arg1"),
            WORD_SMPL(I(9), N(4), "arg2"),
            WORD_SMPL(I(14), N(4), "arg3"),
            WORD_SMPL(I(19), N(4), "arg4")
        )
    );

    validate_ok(&exp);
}

void test_two_cmd_pipeline(void) {
    set("a | b");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL(I(0), N(1), "a"),
        CMD_SMPL(I(4), N(1), "b")
    );

    validate_ok(&exp);
}

void test_three_cmd_pipeline(void) {
    set("a | b | c");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL(I(0), N(1), "a"),
        CMD_SMPL(I(4), N(1), "b"),
        CMD_SMPL(I(8), N(1), "c")
    );

    validate_ok(&exp);
}

void test_two_pipeline_and_if(void) {
    set("a && b");

    ps_ast exp = AST(CHAIN(I(0), SYNC,
        NOIF(I(0),
            CMD_SMPL(I(0), N(1), "a")
        ),
        ANDIF(I(5),
            CMD_SMPL(I(5), N(1), "b")
        )
    ));

    validate_ok(&exp);
}

void test_two_pipeline_or_if(void) {
    set("a || b");

    ps_ast exp = AST(CHAIN(I(0), SYNC,
        NOIF(I(0),
            CMD_SMPL(I(0), N(1), "a")
        ),
        ORIF(I(5),
            CMD_SMPL(I(5), N(1), "b")
        )
    ));

    validate_ok(&exp);
}

void test_container_control_flow(void) {
    set("wc -l file.txt | grep 3 && echo \"there are three "
            "lines in file.txt!\"");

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

    validate_ok(&exp);
}

void test_and_if_with_redirects(void) {
    set("a && b >> file");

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

    validate_ok(&exp);
}

void test_or_if_then_and_if(void) {
    set("a || b && c");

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

    validate_ok(&exp);
}

void test_redir_in(void) {
    set("cat < input.txt");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL_R(I(0), N(3), "cat",
            REDIR_SMPL(I(6), N(9), IO(0), APPEND_OFF, "input.txt")
        )
    );

    validate_ok(&exp);
}

void test_redir_out(void) {
    set("ls > file.txt");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL_R(I(0), N(2), "ls",
            REDIR_SMPL(I(5), N(8), IO(1), APPEND_OFF, "file.txt")
        )
    );

    validate_ok(&exp);
}

void test_redir_err(void) {
    set("solaar show 2> /dev/null");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_R(I(0),
            WORDS(
                WORD_SMPL(I(0), N(6), "solaar"),
                WORD_SMPL(I(7), N(4), "show")
            ),
            REDIR_SMPL(I(15), N(9), IO(2), APPEND_OFF, "/dev/null")
        )
    );

    validate_ok(&exp);
}

void test_redir_append(void) {
    set("ping 1.1.1.1 >> log.txt");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_R(I(0),
            WORDS(
                WORD_SMPL(I(0), N(4), "ping"),
                WORD_SMPL(I(5), N(7), "1.1.1.1")
            ),
            REDIR_SMPL(I(16), N(7), IO(1), APPEND_ON, "log.txt")
        )
    );

    validate_ok(&exp);
}

void test_multiple_redirects(void) {
    set("syslog > output > output2 2> errors");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL_R(I(0), N(6), "syslog",
            REDIR_SMPL(I(9), N(6), IO(1), APPEND_OFF, "output"),
            REDIR_SMPL(I(18), N(7), IO(1), APPEND_OFF, "output2"),
            REDIR_SMPL(I(29), N(6), IO(2), APPEND_OFF, "errors")
        )
    );

    validate_ok(&exp);
}

void test_subshell_fail_rejections(void) {
    validate_fail("a > (b && c)");
    validate_fail("(a |)");
}

void test_subshell_simple_command(void) {
    set("(echo x)");

    ps_ast subsh = AST_SMPL(I(1), SYNC,
        CMD(I(1),
            WORD_SMPL(I(1), N(4), "echo"),
            WORD_SMPL(I(6), N(1), "x")
        )
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), subsh)
    );

    validate_ok(&exp);
}

void test_subshell_with_pipeline(void) {
    set("(a | b)");

    ps_ast subsh = AST_SMPL(I(1), SYNC,
        CMD_SMPL(I(1), N(1), "a"),
        CMD_SMPL(I(5), N(1), "b")
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), subsh)
    );

    validate_ok(&exp);
}

void test_subshell_with_andors(void) {
    set("(a && b)");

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

    validate_ok(&exp);
}

void test_subshell_in_end_of_pipeline(void) {
    set("a | (b)");

    ps_ast subsh = AST_SMPL(I(5), SYNC,
        CMD_SMPL(I(5), N(1), "b")
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL(I(0), N(1), "a"),
        SUBSH(I(4), subsh)
    );

    validate_ok(&exp);
}

void test_subshell_in_beginning_of_pipeline(void) {
    set("(a) | b");

    ps_ast subsh = AST_SMPL(I(1), SYNC,
        CMD_SMPL(I(1), N(1), "a")
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), subsh),
        CMD_SMPL(I(6), N(1), "b")
    );

    validate_ok(&exp);
}

void test_subshell_in_end_of_andor(void) {
    set("a && (b)");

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

    validate_ok(&exp);
}

void test_subshell_in_beginning_of_andor(void) {
    set("(a) && b");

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

    validate_ok(&exp);
}

void test_subshell_with_complex_command(void) {
    set("(a && b | c || d > e &)");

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

    validate_ok(&exp);
}

void test_subshell_within_a_subshell(void) {
    set("((a))");

    ps_ast inner = AST_SMPL(I(2), SYNC,
        CMD_SMPL(I(2), N(1), "a")
    );

    ps_ast outer = AST_SMPL(I(1), SYNC,
        SUBSH(I(1), inner)
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), outer)
    );

    validate_ok(&exp);
}

void test_subshell_within_a_pipeline_in_a_subshell(void) {
    set("((a) | b)");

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

    validate_ok(&exp);
}

void test_subshell_with_redirect(void) {
    set("(a) > b");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH_R(I(0),
            AST_SMPL(I(1), SYNC,
                CMD_SMPL(I(1), N(1), "a")
            ),
            REDIR_SMPL(I(6), N(1), IO(1), APPEND_OFF, "b")
        )
    );

    validate_ok(&exp);
}

void test_subshell_with_multiple_redirects(void) {
    set("(a) > b 2> c >> d");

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

    validate_ok(&exp);
}

void test_subshell_with_alias_expansion(void) {
    set("(p)");
    add_alias("p", "echo hello");

    ps_ast subsh = AST_SMPL(I(1), SYNC,
        CMD(I(1),
            WORD(I(0), N(4),
                PART_SMPL(I(0), N(4), "echo", PS_Q_NONE)
            ),
            WORD(I(5), N(5),
                PART_SMPL(I(5), N(5), "hello", PS_Q_NONE)
            )
        )
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), subsh)
    );

    validate_alias(&exp);
}

void test_subshell_with_complex_alias_expansion(void) {
    set("(foo | bar | bot)");
    add_alias("bar", "baboom");

    ps_ast subsh = AST_SMPL(I(1), SYNC,
        CMD_SMPL(I(1), N(3), "foo"),
        CMD(I(7),
            WORD(I(0), N(6),
                PART_SMPL(I(0), N(6), "baboom", PS_Q_NONE)
            )
        ),
        CMD_SMPL(I(13), N(3), "bot")
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), subsh)
    );

    validate_alias(&exp);
}

void test_subshell_with_quoted_alias_expansion(void) {
    set("(foo) | bar");
    add_alias("foo", "\"boom\"");

    ps_ast subsh = AST_SMPL(I(1), SYNC,
        CMD(I(1),
            WORD(I(0), N(6),
                PART_SMPL(I(0), N(6), "boom", PS_Q_DOUBLE)
            )
        )
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), subsh),
        CMD_SMPL(I(8), N(3), "bar")
    );

    validate_alias(&exp);
}

void test_subshell_with_leading_white_space_alias(void) {
    set("(foo) | bar");
    add_alias("foo", "    boom");

    ps_ast subsh = AST_SMPL(I(1), SYNC,
        CMD(I(1),
            WORD(I(4), N(4),
                PART_SMPL(I(4), N(4), "boom", PS_Q_NONE)
            )
        )
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), subsh),
        CMD_SMPL(I(8), N(3), "bar")
    );

    validate_alias(&exp);
}

void test_double_nested_subshell_leading_white_space(void) {
    set("((foo)) | bar");
    add_alias("foo", "    boom");

    ps_ast subsh_second = AST_SMPL(I(2), SYNC,
        CMD(I(2),
            WORD(I(4), N(4),
                PART_SMPL(I(4), N(4), "boom", PS_Q_NONE)
            )
        )
    );

    ps_ast subsh_first = AST_SMPL(I(1), SYNC,
        SUBSH(I(1), subsh_second)
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), subsh_first),
        CMD_SMPL(I(10), N(3), "bar")
    );

    validate_alias(&exp);
}

void test_alias_spans_are_reflected_in_ast(void) {
    set("foo | bar | bot");
    add_alias("bar", "baboom");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL(I(0), N(3), "foo"),
        CMD(I(6),
            WORD(I(0), N(6),
                PART_SMPL(I(0), N(6), "baboom", PS_Q_NONE)
            )
        ),
        CMD_SMPL(I(12), N(3), "bot")
    );

    validate_alias(&exp);
}

void test_alias_simple_word(void) {
    set("foo");
    add_alias("foo", "bar");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD(I(0), N(3),
                PART_SMPL(I(0), N(3), "bar", PS_Q_NONE)
            )
        )
    );

    validate_alias(&exp);
}

void test_alias_multiple_words(void) {
    set("foo");
    add_alias("foo", "bar bee boo");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD_SMPL(I(0), N(0), "bar"),
            WORD_SMPL(I(0), N(0), "bee"),
            WORD_SMPL(I(0), N(0), "boo")
        )
    );

    validate_alias(&exp);
}

void test_alias_with_redirection(void) {
    set("foo");
    add_alias("foo", "bar > bee");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_R(I(0),
            WORDS(
                WORD(I(0), N(3),
                    PART_SMPL(I(0), N(3), "bar", PS_Q_NONE)
                )
            ),
            REDIR(
                WORD(I(6), N(3),
                    PART_SMPL(I(6), N(3), "bee", PS_Q_NONE)
                ),
                IO(1),
                APPEND_OFF,
                RDR_OUT
            )
        )
    );
    validate_alias(&exp);
}

void test_alias_with_pipeline(void) {
    set("foo");
    add_alias("foo", "bar | bee");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD(I(0), N(3),
                PART_SMPL(I(0), N(3), "bar", PS_Q_NONE)
            )
        ),
        CMD(I(6),
            WORD(I(6), N(3),
                PART_SMPL(I(6), N(3), "bee", PS_Q_NONE)
            )
        )
    );

    validate_alias(&exp);
}

void test_alias_with_andor(void) {
    set("foo");
    add_alias("foo", "bar && bee");

    ps_ast exp = AST(CHAIN(I(0), SYNC,
        NOIF(I(0),
            CMD(I(0),
                WORD(I(0), N(3),
                    PART_SMPL(I(0), N(3), "bar", PS_Q_NONE)
                )
            )
        ),
        ANDIF(I(7),
            CMD(I(7),
                WORD(I(7), N(3),
                    PART_SMPL(I(7), N(3), "bee", PS_Q_NONE)
                )
            )
        )
    ));

    validate_alias(&exp);
}

void test_alias_that_expands_into_pipeline(void) {
    set("foo bar");
    add_alias("foo", "boo |");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD(I(0), N(3),
                PART_SMPL(I(0), N(3), "boo", PS_Q_NONE)
            )
        ),
        CMD_SMPL(I(4), N(3), "bar")
    );

    validate_alias(&exp);
}

void test_alias_with_leading_white_space(void) {
    set("foo bar");
    add_alias("foo", "    boom");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD(I(4), N(4),
                PART_SMPL(I(4), N(4), "boom", PS_Q_NONE)
            ),
            WORD_SMPL(I(4), N(3), "bar")
        )
    );

    validate_alias(&exp);
}

void test_append_mode_is_set(void) {
    set("echo x 123>> file");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_R(I(0),
            WORDS(
                WORD_SMPL(I(0), N(4), "echo"),
                WORD_SMPL(I(5), N(1), "x")
            ),
            REDIR_SMPL(I(13), N(4), IO(123), APPEND_ON, "file")
        )
    );

    validate_ok(&exp);
}

void test_io_number_fail_rejections(void) {
    validate_fail("echo 123>");
    validate_fail("echo 123>>");
    validate_fail("echo 123>> | next");
    validate_fail("echo 123>> && next");
    validate_fail("echo 123>> >out");
}

void test_arbitrary_io_numbers(void) {
    set("a 1> f | a 2> f | a 3> f | a 9999> f |"
        "a 1>> f | a 2>> f | a 3>> f | a 9999>> f");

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

    validate_ok(&exp);
}

void test_multiple_arbitrary_io_number_redirects(void) {
    set("a 1> foo 2> 123 35>bar 1003>>log");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL_R(I(0), N(1), "a",
            REDIR_SMPL(I(5), N(3), IO(1), APPEND_OFF, "foo"),
            REDIR_SMPL(I(12), N(3), IO(2), APPEND_OFF, "123"),
            REDIR_SMPL(I(19), N(3), IO(35), APPEND_OFF, "bar"),
            REDIR_SMPL(I(29), N(3), IO(1003), APPEND_ON, "log")
        )
    );

    validate_ok(&exp);
}

void test_io_number_not_consumed_when_white_space(void) {
    set("a 123 >foo");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_R(I(0),
            WORDS(
                WORD_SMPL(I(0), N(1), "a"),
                WORD_SMPL(I(2), N(3), "123")
            ),
            REDIR_SMPL(I(7), N(3), IO(1), APPEND_OFF, "foo")
        )
    );

    validate_ok(&exp);
}

void test_argument_after_redirect(void) {
    set("echo 123>>out tail");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_R(I(0),
            WORDS(
                WORD_SMPL(I(0), N(4), "echo"),
                WORD_SMPL(I(14), N(4), "tail")
            ),
            REDIR_SMPL(I(10), N(3), IO(123), APPEND_ON, "out")
        )
    );

    validate_ok(&exp);

}

void test_non_append_between_io_number_appends(void) {
    set("echo 3>>a >b 4>>c");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL_R(I(0), N(4), "echo",
            REDIR_SMPL(I(8), N(1), IO(3), APPEND_ON, "a"),
            REDIR_SMPL(I(11), N(1), IO(1), APPEND_OFF, "b"),
            REDIR_SMPL(I(16), N(1), IO(4), APPEND_ON, "c")
        )
    );

    validate_ok(&exp);
}

void test_io_numbers_inside_subshells(void) {
    set("(echo 123>>out)");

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

    validate_ok(&exp);
}

void test_io_number_redirect_subshell_output(void) {
    set("(echo) 123>>out");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH_R(I(0),
            AST_SMPL(I(1), SYNC,
                CMD_SMPL(I(1), N(4), "echo")
            ),
            REDIR_SMPL(I(12), N(3), IO(123), APPEND_ON, "out")
        )
    );

    validate_ok(&exp);
}

void test_andor_connected_commands_after_io_number_redirect(void) {
    set("echo 123>>out && next");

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

    validate_ok(&exp);
}

void test_fd_duplication_fail_rejections(void) {
    validate_fail("echo 1>&");
    validate_fail("echo 1>&>");
    validate_fail("echo 1>&||");
    validate_fail("echo 1>&&");
    validate_fail("echo 1>>&1");
}

void test_fd_duplication(void) {
    set("echo x 2>&1");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_R(I(0),
            WORDS(
                WORD_SMPL(I(0), N(4), "echo"),
                WORD_SMPL(I(5), N(1), "x")
            ),
            REDIR_SMPL_FD(I(10), N(1), IO(2), APPEND_OFF, "1")
        )
    );

    validate_ok(&exp);
}

void test_multiple_fd_duplications(void) {
    set("echo x 1>&2 2>&1 999<&3");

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

    validate_ok(&exp);
}

void test_file_redirections_after_fd_duplication(void) {
    set("echo x 1>&2 >out");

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

    validate_ok(&exp);
}

void test_white_space_between_fd_target_and_ampersand(void) {
    set("echo x 1>&   2");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_R(I(0),
            WORDS(
                WORD_SMPL(I(0), N(4), "echo"),
                WORD_SMPL(I(5), N(1), "x")
            ),
            REDIR_SMPL_FD(I(13), N(1), IO(1), APPEND_OFF, "2")
        )
    );

    validate_ok(&exp);
}

/* lists */

void test_two_chain_list(void) {
    set("a\n b");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL(I(0), N(1), "a")
    );

    ps_ast exp2 = AST_SMPL(I(3), SYNC,
        CMD_SMPL(I(3), N(1), "b")
    );

    validate_list((ps_ast*[]){ &exp, &exp2 }, 2);
}

void test_async_and_sync_chains(void) {
    set("a &\n b");

    ps_ast exp = AST_SMPL(I(0), ASYNC,
        CMD_SMPL(I(0), N(1), "a")
    );

    ps_ast exp2 = AST_SMPL(I(5), SYNC,
        CMD_SMPL(I(5), N(1), "b")
    );

    validate_list((ps_ast*[]){ &exp, &exp2 }, 2);
}

void test_list_with_andor_chains(void) {
    set("a && b\n c || d");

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

    validate_list((ps_ast*[]){ &exp, &exp2 }, 2);
}

void test_should_produce_no_err_toks_on_success(void) {
    set("a");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL(I(0), N(1), "a")
    );

    validate_ok(&exp);
}

void test_parsing_if_statement(void) {
    set("if a { b }");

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

    validate_ok(&exp);
}

void test_parsing_if_else_statement(void) {
    set("if a { b } else if a { b } else { b }");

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

    validate_ok(&exp);
}


void test_parsing_while_statement(void) {
    set("while a { b }");

    ps_ast condition = AST_SMPL(I(6), SYNC,
        CMD_SMPL(I(6), N(1), "a")
    );

    ps_ast body = AST_SMPL(I(10), SYNC,
        CMD_SMPL(I(10), N(1), "b")
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_WHILE(I(0), condition, body)
    );

    validate_ok(&exp);
}

void test_parsing_for_statement(void) {
    set("for i in a { b }");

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

    validate_ok(&exp);
}

void test_parsing_function(void) {
    set("foo() { a }");

    ps_ast body = AST_SMPL(I(8), SYNC,
        CMD_SMPL(I(8), N(1), "a")
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_FUNC(I(0), "foo", body)
    );

    validate_ok(&exp);
}

void test_parsing_brace_group(void) {
    set("{ echo x }");

    ps_ast bgroup = AST_SMPL(I(2), SYNC,
        CMD(I(2),
            WORD_SMPL(I(2), N(4), "echo"),
            WORD_SMPL(I(7), N(1), "x")
        )
    );

    ps_ast exp = AST_SMPL(I(0), SYNC,
        BGROUP(I(0), bgroup)
    );

    validate_ok(&exp);
}

void test_negated_pipeline(void) {
    set("! foo | bar");

    ps_ast exp = AST(CHAIN(I(0), SYNC,
        NEGATED(I(0),
            CMD_SMPL(I(2), N(3), "foo"),
            CMD_SMPL(I(8), N(3), "bar")
        )
    ));

    validate_ok(&exp);
}

/* UNCHANGED */
void test_multiple_pipeline_negations(void) {
    set("! ! ! foo");

    ps_ast exp = AST(CHAIN(I(0), SYNC,
        NEGATED(I(0),
            CMD_SMPL(I(6), N(3), "foo")
        )
    ));

    validate_ok(&exp);
    set("! ! ! ! foo");

    exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL(I(8), N(3), "foo")
    );

    validate_ok(&exp);
}

void test_parse_switch_statement(void) {
    set("switch foo { case bar; true }");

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

    validate_ok(&exp);
}

void test_parse_switch_statement_with_multiple_cases(void) {
    set("switch foo { case bar; true; case foo; false }");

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

    validate_ok(&exp);
}

void test_empty_single_quotes(void) {
    set("''");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0), WORD(I(0), N(2), PART(I(0), N(2), PS_Q_SINGLE)))
    );

    validate_ok(&exp);
}

void test_whitespace_only_single_quotes(void) {
    set("'   '");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0), WORD_SGLQ(I(0), N(5), "   "))
    );

    validate_ok(&exp);
}

void test_single_quote_backslash(void) {
    set("'\\'");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0), WORD_SGLQ(I(0), N(3), "\\"))
    );

    validate_ok(&exp);
}

void test_empty_double_quotes(void) {
    set("\"\"");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0), WORD(I(0), N(2), PART(I(0), N(2), PS_Q_DOUBLE)))
    );

    validate_ok(&exp);
}

void test_whitespace_only_double_quotes(void) {
    set("\"   \"");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0), WORD_DBLQ(I(0), N(5), "   "))
    );

    validate_ok(&exp);
}

void test_mixed_double_quotes_and_no_quotes(void) {
    set("a\"b\"c\"\"\"d\"e");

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

    validate_ok(&exp);
}

void test_mixed_single_quotes_and_no_quotes(void) {
    set("a'b'c'''d'e");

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

    validate_ok(&exp);
}

void test_mixed_quotes_and_no_quotes(void) {
    set("a'b'\"c\"'d'\"e\"f'g'\"\"''");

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

    validate_ok(&exp);
}

void test_white_space_between_fd_out_and_io_number(void) {
    set("foo >&   123");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD_SMPL_R(I(0), N(3), "foo",
            REDIR_SMPL_FD(I(9), N(3), IO(1), APPEND_OFF, "123")
        )
    );

    validate_ok(&exp);
}

void test_word_with_escapes(void) {
    set("foo\\bar\"bee\\baz\"");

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

    validate_ok(&exp);
}

void test_word_with_cmdsub(void) {
    set("a$(b)\"c$(d)e\"f");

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

    validate_ok(&exp);
}

void test_word_with_complex_cmdsub(void) {
    set("\"$(a \"b\"'$('\"\\$\")c\"d e");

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

    validate_ok(&exp);
}

void test_word_with_procsub(void) {
    set("a<(b)\"c<(d)e\"f");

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

    validate_ok(&exp);
}

void test_word_with_variable(void) {
    set("a$foo\"$bar\"'$bee'");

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

    validate_ok(&exp);
}

void test_word_with_consecutive_variables(void) {
    set("$foo$boom\"$bar$bomb\"");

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

    validate_ok(&exp);
}

void test_unterminated_quote_fails(void) {
    set(" 'foo");

    ps_ast exp = AST_SMPL(I(1), SYNC,
        CMD(I(1),
            WORD(I(1), N(4),
                PART(I(1), N(4), PS_Q_SINGLE,
                    ATOM_TEXT("foo")
                )
            )
        )
    );

    da_tok err_toks = (da_tok){
        .size = 1,
        .data = &(lx_tok){
            LX_TOK_EOF,
            .start = &source->data[5],
            .end = &source->data[5]
        }
    };

    validate_after_err(&exp, err_toks);
}

void test_input_ends_with_unterminated_quote(void) {
    set("\"");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0),
            WORD(I(0), N(1),
                PART(I(0), N(1), PS_Q_DOUBLE)
            )
        )
    );

    da_tok err_toks = (da_tok){
        .size = 1,
        .data = &(lx_tok){
            LX_TOK_EOF,
            .start = &source->data[1],
            .end = &source->data[1]
        }
    };

    validate_after_err(&exp, err_toks);
}

void test_parsing_after_nested_word_syntax_error(void) {
    set("\"$(|)\" foo");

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

    da_tok err_toks = (da_tok){
        .size = 1,
        .data = (lx_tok[]){
            (lx_tok){
                LX_TOK_PIPE,
                .start = &source->data[3],
                .end = &source->data[4]
            },
        }
    };

    validate_after_err(&exp, err_toks);
}

void test_parsing_after_subshell_with_syntax_error(void) {
    set("(|) | foo");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        SUBSH(I(0), AST_SMPL(I(1), SYNC, CMD(I(1)))),
        CMD_SMPL(I(6), N(3), "foo")
    );

    da_tok err_toks = (da_tok){
        .size = 1,
        .data = (lx_tok[]){
            (lx_tok){
                LX_TOK_PIPE,
                .start = &source->data[1],
                .end = &source->data[2]
            },
        }
    };

    validate_after_err(&exp, err_toks);
}

void test_escaping_atom_types(void) {
    set("\\$foo\\\"\\ \\\\bar");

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

    validate_ok(&exp);
}

void test_quote_followed_by_list_delim(void) {
    set("'foo '\n bar");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0), WORD_SGLQ(I(0), N(6), "foo "))
    );

    ps_ast exp2 = AST_SMPL(I(8), SYNC,
        CMD_SMPL(I(8), N(3), "bar")
    );

    validate_list((ps_ast*[]){ &exp, &exp2 }, 2);
}

void test_delim_after_cmdsub_syntax_error(void) {
    set("\"$(pwd)|hello\"");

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

    validate_ok(&exp);
}

void test_simple_hdoc(void) {
    set("cat <<EOF\n"
        "foo\n"
        "bar\n"
        "EOF\n"
        "bee");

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

    validate_all(&exp);
}

void test_multiple_hdocs(void) {
    set("cat <<EOF <<EOF2\n"
        " a b\n"
        "EOF\n"
        "| > '\n"
        "EOF2\n"
        "good");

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

    validate_all(&exp);
}

void test_hdoc_delim_with_leading_white_space(void) {
    set("cat <<   EOF\n"
        "foo\n"
        "EOF\n"
        "good");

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

    validate_all(&exp);
}

void test_hdoc_delim_with_quoted_whitespace(void) {
    set("cat <<'   '\"   \"\n"
        "foo\n"
        "'   '\"   \"\n"
        "good");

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

    validate_all(&exp);
}

void test_hdoc_delim_with_cmdsub(void) {
    set("cat <<a$( b )c\n"
        "foo\n"
        "a$( b )c\n"
        "good");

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

    validate_all(&exp);
}

void test_continue_parsing_line_after_hdoc(void) {
    set("cat <<EOF; foo\n"
        "bar\n"
        "EOF\n"
        "bee");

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

    validate_all(&exp);
}

void test_parsing_home_atom(void) {
    set("~");

    ps_ast exp = AST_SMPL(I(0), SYNC,
        CMD(I(0), WORD(I(0), N(1),
            PART(I(0), N(1), PS_Q_NONE,
                ATOM_HOME()
            )
        ))
    );

    validate_all(&exp);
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
