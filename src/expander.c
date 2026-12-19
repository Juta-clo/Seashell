#include <assert.h>
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <libgen.h>

#include <linc/array.h>
#include <linc/string.h>
#include <linc/xsys.h>

#include "parser.h"
#include "expander.h"
#include "glob.h"
#include "utils.h"
#include "variable.h"
#include "state.h"
#include "utils.h"
#include "shell.h"

static bool try_push_tok(da_ex_tok *toks, const char *start, const char *c,
        ex_tok_type type) {
    if (c == start)
        return false;

    ex_tok *tok = linc_array_push(toks);
    tok->type = type;
    tok->str = start;
    tok->str_len = c - start;

    return true;
}

static void push_key(da_ex_tok *toks, const char *start, size_t n) {
    ex_tok *tok = linc_array_push(toks);
    tok->type = EXT_VARIABLE;
    tok->str = start;
    tok->str_len = n;
}

int ex_tokenize(const char *s, da_ex_tok *toks, bool perr) {
    *toks = (da_ex_tok){0};

    ex_tok_type type = EXT_REGULAR;
    const char *c = s;
    const char *start = s;

    for (size_t i = 0; *c != '\0'; ++c, ++i) {
        if (*c == '\\') {
            try_push_tok(toks, start, c, type);

            ++c;
            ++i;

            if (*c == '\0')
                break;

            type = EXT_ESCAPED;
            start = c;

            try_push_tok(toks, start, &c[1], type);
            start = c + 1;
            type = EXT_REGULAR;

            continue;
        }

        if (*c == '~') {
            try_push_tok(toks, start, c, type);
            push_key(toks, "HOME", sizeof("HOME") - 1);
            type = EXT_REGULAR;
            start = c + 1;
        }

        if (*c == ' ' || *c == '/' || *c == '.' || *c == '*') {
            if (type != EXT_VARIABLE)
                continue;

            try_push_tok(toks, start, c, type);
            type = EXT_REGULAR;
            start = c;
        }

        if (*c == '<' || *c == '$') {
            if (c[1] == '(') {
                try_push_tok(toks, start, c, type);

                start = c;

                int rp = lx_delim_pair(&c[1], strlen(&c[1]));
                if (rp == -1) {
                    if (perr)
                        err_msg("expand error finding matching ')'");

                    c = &s[strlen(s) - 1];
                    try_push_tok(toks, start, c, EXT_ERROR);
                    return -1;
                }

                type = (*c == '<') ? EXT_PROC_SUB : EXT_CMD_SUB;
                c += rp + 1;

                try_push_tok(toks, start, c, type);
                type = EXT_REGULAR;
                start = c + 1;
            } else if (*c == '$') {
                try_push_tok(toks, start, c, type);
                type = EXT_VARIABLE;
                start = c + 1;
            }
        }
    }

    try_push_tok(toks, start, c, type);
    return 0;
}

static void split_words(const char *data, size_t n, da_charp *result) {
    linc_string word = LINC_STRING_INIT;

    for (size_t i = 0; i < n; ++i) {
        if (data[i] == '\n' || data[i] == ' ') {
            if (word.len > 0)
                *linc_array_push(result) = word.cstr;

            word = LINC_STRING_INIT;
        } else if (data[i] != '\0') {
            linc_string_push(&word, data[i]);
        }
    }

    if (word.len > 0)
        *linc_array_push(result) = word.cstr;

    /* This is bad preformance */
    LOG_INFO("split '%s' into %zu parts", data, result->size);
}

static void expand_seg_input(ps_segment *seg, linc_string *out) {
    da_ex_tok toks = {0};

    ex_tokenize(seg->raw, &toks, false);

    for (size_t i = 0; i < toks.size; ++i) {
        ex_tok *tok = &toks.data[i];
        if (tok->type == EXT_ERROR) {
            linc_string_append_n(out, tok->str, tok->str_len);
        } else if (tok->type == EXT_VARIABLE) {
            sh_var *var = lookup_var_n(&env.vars, tok->str, tok->str_len);
            if (var)
                linc_string_append(out, var->value);
        } else if (tok->type == EXT_REGULAR) {
            linc_string_append_n(out, tok->str, tok->str_len);
        } else if (tok->type == EXT_ESCAPED) {
            linc_string_append_n(out, tok->str, tok->str_len);
        } else {
            linc_string_append_n(out, tok->str, tok->str_len);
        }
    }

    linc_array_free(&toks);
}

char *expand_word_input(ps_word *word) {
    ASSERT(word);

    linc_allo allo = word->segments.allo;
    linc_string arg = { .cstr = "", .allo = allo };

    /* initial variable expansion and concatenation */

    for (size_t i = 0; i < word->segments.size; ++i) {
        linc_string exp_seg = LINC_STRING_INIT;
        ps_segment *seg = &word->segments.data[i];

        if (seg->quote == PS_Q_SINGLE) {
            linc_string_append(&arg, seg->raw);
        } else {
            expand_seg_input(seg, &exp_seg);
            linc_string_append(&arg, exp_seg.cstr);
        }

        linc_string_free(&exp_seg);
    }

    return strdup_alloc(arg.cstr, &allo);
}

static char *escape_special(const char *str, size_t n) {
    linc_string out = LINC_STRING_INIT;

    for (size_t i = 0; i < n; ++i)
        linc_string_appendf(&out, "\\%c", str[i]);

    if (out.cap == 0)
        return xstrdup("");

    return out.cstr;
}

static void add_part(da_word_part *parts, const char *new, size_t n,
        bool append, bool glob) {
    if (!append || parts->size == 0) {
        word_part *part = linc_array_push(parts);
        *part = (word_part){0};

        part->literal = xstrndup(new, n);

        if (!glob) {
            part->pattern = escape_special(new, n);
        } else {
            part->pattern = xstrndup(new, n);
        }
    } else {
        word_part *part = &parts->data[parts->size - 1];
        char *add;
        char *tmp;

        tmp = string_combine_n(part->literal, new, n, nullptr);
        free(part->literal);
        part->literal = tmp;

        if (!glob) {
            add = escape_special(new, n);
            tmp = string_combine_n(part->pattern, add, n * 2, nullptr);
            free(add);
        } else {
            tmp = string_combine_n(part->pattern, new, n, nullptr);
        }

        free(part->pattern);
        part->pattern = tmp;
    }
}

static int expand_seg(ps_segment *seg, da_word_part *parts, ex_res *res) {
    int status = -1;
    da_ex_tok toks = {0};
    linc_string data = LINC_STRING_INIT;

    if (parts->size == 0)
        add_part(parts, "", 0, false, (seg->quote == PS_Q_NONE));

    if (ex_tokenize(seg->raw, &toks, true) == -1)
        goto cleanup;

    for (size_t i = 0; i < toks.size; ++i) {
        ex_tok *tok = &toks.data[i];
        if (tok->type == EXT_VARIABLE) {
            sh_var *var = lookup_var_n(&env.vars, tok->str, tok->str_len);
            if (var) {
                add_part(parts, var->value, strlen(var->value), true,
                        (seg->quote == PS_Q_NONE));
            }
        } else if (tok->type == EXT_REGULAR) {
            add_part(parts, tok->str, tok->str_len, true,
                    (seg->quote == PS_Q_NONE));
        } else if (tok->type == EXT_CMD_SUB) {
            int rfd;
            sh_status status = shell_capture_internal(
                &tok->str[2],
                tok->str_len - 2,
                &rfd,
                (ps_opt){
                    .print_err = true,
                    .aliases = &env.aliases,
                    .parse_all = true,
                }
            );

            if (status.err) {
                err_msg("parse error in command substitution");
                goto cleanup;
            }

            if (status.intr) {
                res->interrupted = true;
                goto cleanup;
            }

            read_to_eof(rfd, &data);
            trim_newlines(&data);

            LOG_INFO("$(%.*s)=%s", (int)tok->str_len - 2, &tok->str[2],
                    data.cstr);

            if (seg->quote == PS_Q_NONE) {
                da_charp split_res = {0};

                split_words(data.cstr, data.len, &split_res);

                for (size_t i = 0; i < split_res.size; ++i) {
                    add_part(
                        parts,
                        split_res.data[i],
                        strlen(split_res.data[i]),
                        (i == 0) ? true : false,
                        (seg->quote == PS_Q_NONE)
                    );
                }

                argv_free_free(&split_res);
            } else {
                add_part(parts, data.cstr, data.len, true,
                        (seg->quote == PS_Q_NONE));
            }

            linc_string_free(&data);
            xclose(rfd);
        } else if (tok->type == EXT_PROC_SUB) {
            int rfd;
            sh_status status = shell_run_capture(
                &tok->str[2],
                tok->str_len - 2,
                &rfd,
                (ps_opt){
                    .print_err = true,
                    .aliases = &env.aliases,
                    .parse_all = true,
                }
            );

            if (status.err) {
                err_msg("parse error in process substitution");
                goto cleanup;
            }

            linc_string path = LINC_STRING_INIT;
            linc_string_appendf(&path, "/dev/fd/%d", rfd);
            add_part(parts, path.cstr, path.len, true,
                    (seg->quote == PS_Q_NONE));
            linc_string_free(&path);

            *linc_array_push(&res->proc_sub_fds) = rfd;
        } else if (tok->type == EXT_ESCAPED) {
            add_part(parts, tok->str, tok->str_len, true, false);
        } else {
            fatal("unexpected ex_tok type");
        }
    }

    status = 0;

cleanup:
    linc_array_free(&toks);
    return status;
}

static void free_word_parts(da_word_part *parts) {
    for (size_t i = 0; i < parts->size; ++i) {
        free(parts->data[i].pattern);
        free(parts->data[i].literal);
    }

    linc_array_free(parts);
    *parts = (da_word_part){0};
}

static int get_word_parts(ps_word *word, da_word_part *parts, ex_res *res) {
    ASSERT(word);

    *parts = (da_word_part){0};

    /* initial variable expansion and concatenation */

    for (size_t i = 0; i < word->segments.size; ++i) {
        ps_segment *seg = &word->segments.data[i];

        if (seg->quote == PS_Q_SINGLE) {
            add_part(parts, seg->raw, strlen(seg->raw), true,
                    (seg->quote == PS_Q_NONE));
        } else if (seg->quote == PS_Q_DOUBLE) {
            if (expand_seg(seg, parts, res) == -1)
                goto fail;
        } else if (seg->quote == PS_Q_NONE) {
            if (expand_seg(seg, parts, res) == -1)
                goto fail;
        }
    }

    return 0;

fail:
    free_word_parts(parts);
    return -1;
}

int expand_word(ps_word *word, da_charp *args, ex_res *res) {
    ASSERT(word);

    da_word_part parts = {0};

    if (get_word_parts(word, &parts, res) == -1)
        return -1;

    if (word->segments.size == 1 &&
        word->segments.data[0].quote == PS_Q_NONE &&
        parts.size == 1 && STREQ(parts.data[0].pattern, ""))
    {
        free_word_parts(&parts);
        return 0;
    }

    for (size_t i = 0; i < parts.size; ++i) {
        da_charp hits = {0};
        word_part *part = &parts.data[i];

        glob_sys(part->pattern, &hits);

        if (hits.size == 0) {
            *linc_array_push(args) = xstrdup(part->literal);
        } else {
            for (size_t y = 0; y < hits.size; ++y)
                *linc_array_push(args) = xstrdup(hits.data[y]);
        }

        argv_free_free(&hits);
    }

    free_word_parts(&parts);
    return 0;
}

int expand_target(ps_word *word, ex_redir *redir, ex_res *res) {
    ASSERT(word);

    int rv = -1;
    da_word_part parts = {0};
    da_charp hits = {0};

    if (get_word_parts(word, &parts, res) == -1)
        return -1;

    if (word->segments.size == 1 &&
        word->segments.data[0].quote == PS_Q_NONE &&
        parts.size == 1 && STREQ(parts.data[0].pattern, ""))
    {
        err_msg("ambiguous redirect");
        goto cleanup;
    }

    if (parts.size > 1) {
        err_msg("ambiguous redirect");
        goto cleanup;
    }

    /* globbing */

    glob_sys(parts.data[0].pattern, &hits);

    if (hits.size > 1) {
        err_msg("ambiguous redirect");
        goto cleanup;
    }

    if (hits.size == 0) {
        redir->target = xstrdup(parts.data[0].literal);
    } else {
        redir->target = xstrdup(hits.data[0]);
    }

    rv = 0;

cleanup:
    free_word_parts(&parts);
    argv_free_free(&hits);
    return rv;
}

int expand_cmd(ps_cmd *cmd, ex_res *res) {
    *res = (ex_res){ .kind = cmd->kind };

    if (cmd->kind == PS_CMD_SIMPLE) {
        for (size_t i = 0; i < cmd->simple.words.size; ++i)
            if (expand_word(&cmd->simple.words.data[i], &res->argv, res) == -1)
                goto fail;

        *linc_array_push(&res->argv) = nullptr;
        res->argc = res->argv.size - 1;
    } else if (cmd->kind == PS_CMD_FOR) {
        res->ind = xstrdup(cmd->for_st.ind.segments.data[0].raw);

        for (size_t i = 0; i < cmd->for_st.vals.size; ++i)
            if (expand_word(&cmd->for_st.vals.data[i], &res->vals, res) == -1)
                goto fail;
    } else if (cmd->kind == PS_CMD_SWITCH) {
        da_charp expr_parts = {0};

        if (expand_word(&cmd->switch_st.expr, &expr_parts, res) == -1)
            goto fail;

        if (expr_parts.size != 1) {
            err_msg("ambiguous switch expression");
            argv_free_free(&expr_parts);
            goto fail;
        }

        res->expr = xstrdup(expr_parts.data[0]);
        argv_free_free(&expr_parts);

        for (size_t i = 0; i < cmd->switch_st.cases.size; ++i) {
            ps_case *case_st = &cmd->switch_st.cases.data[i];
            ex_case *case_data = linc_array_push(&res->cases);
            *case_data = (ex_case){0};

            for (size_t y = 0; y < case_st->patterns.size; ++y) {
                ps_word *pattern = &case_st->patterns.data[y];

                if (expand_word(pattern, &case_data->patterns, res) == -1)
                    goto fail;
            }

            case_data->body = &case_st->body;
        }
    }

    for (size_t i = 0;  i < cmd->redirs.size; ++i) {
        ps_redir *spec = &cmd->redirs.data[i];
        ex_redir *redir = linc_array_push(&res->redirs);
        *redir = (ex_redir){
            .io_num  = spec->io_num,
            .append  = spec->append,
            .rdr_in  = spec->rdr_in,
            .fd_dup  = spec->fd_dup,
            .no_clob = spec->no_clob,
            .in_out  = spec->in_out,
        };

        if (expand_target(&spec->target, redir, res) == -1)
            goto fail;
    }

    return 0;

fail:
    return -1;
}

void expand_free(ex_res *res) {
    for (size_t i = 0; i < res->redirs.size; ++i)
        free(res->redirs.data[i].target);

    for (size_t i = 0; i < res->proc_sub_fds.size; ++i)
        xclose(res->proc_sub_fds.data[i]);

    linc_array_free(&res->proc_sub_fds);
    linc_array_free(&res->redirs);

    if (res->kind == PS_CMD_SIMPLE) {
        argv_free_free(&res->argv);
    } else if (res->kind == PS_CMD_FOR) {
        free(res->ind);
        argv_free_free(&res->vals);
    } else if (res->kind == PS_CMD_SWITCH) {
        for (size_t i = 0; i < res->cases.size; ++i)
            argv_free_free(&res->cases.data[i].patterns);

        linc_array_free(&res->cases);
        free(res->expr);
    }

    *res = (ex_res){0};
}
