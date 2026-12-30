#include <assert.h>
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <libgen.h>

#include <linc/array.h>
#include <linc/string.h>
#include <linc/xsys.h>

#include "expander.h"
#include "glob.h"
#include "utils.h"
#include "variable.h"
#include "state.h"
#include "utils.h"
#include "shell.h"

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

static void expand_part_input(ps_part *part, linc_string *out) {
    for (size_t i = 0; i < part->atoms.size; ++i) {
        ps_atom *atom = &part->atoms.data[i];

        switch (atom->type) {
        case PS_ATOM_TEXT:
            linc_string_append_n(out, atom->text.span.start, atom->text.span.n);
            break;
        case PS_ATOM_ESCAPE:
            linc_string_append_n(
                out,
                &atom->esc.span.start[1],
                atom->esc.span.n - 1
            );
            break;
        case PS_ATOM_VAR:
        case PS_ATOM_HOME:
            sh_var *var = var_lookup_n(&env.vars,
                (atom->type == PS_ATOM_HOME)
                    ? "HOME"
                    : &atom->var.span.start[1],
                (atom->type == PS_ATOM_HOME)
                    ? 4
                    : atom->var.span.n - 1
            );
            if (var)
                linc_string_append(out, var->value);
            break;
        case PS_ATOM_CMDSUB:
        case PS_ATOM_PROCSUB:
            break;
        }
    }
}

char *expand_word_input(ps_word *word) {
    ASSERT(word);

    linc_allo allo = word->parts.allo;
    linc_string arg = { .cstr = "", .allo = allo };

    /* initial variable expansion and concatenation */

    for (size_t i = 0; i < word->parts.size; ++i) {
        linc_string exp_part = LINC_STRING_INIT;
        ps_part *part = &word->parts.data[i];

        if (part->quote == PS_Q_SINGLE) {
            if (part->atoms.size == 1)
                linc_string_append_n(&arg,
                    part->atoms.data[0].text.span.start,
                    part->atoms.data[0].text.span.n
                );
        } else {
            expand_part_input(part, &exp_part);
            linc_string_append(&arg, exp_part.cstr);
        }

        linc_string_free(&exp_part);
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

static int expand_part(ps_part *part, da_word_part *parts, ex_res *res) {
    linc_string data = LINC_STRING_INIT;
    int rfd;

    if (parts->size == 0)
        add_part(parts, "", 0, false, (part->quote == PS_Q_NONE));

    for (size_t i = 0; i < part->atoms.size; ++i) {
        ps_atom *atom = &part->atoms.data[i];

        switch (atom->type) {
        case PS_ATOM_TEXT:
            add_part(parts, atom->text.span.start, atom->text.span.n, true,
                    (part->quote == PS_Q_NONE));
            break;
        case PS_ATOM_ESCAPE:
            add_part(parts,
                &atom->esc.span.start[1],
                atom->esc.span.n - 1,
                true, false
            );
            break;
        case PS_ATOM_VAR:
        case PS_ATOM_HOME:
            sh_var *var = var_lookup_n(
                &env.vars,
                (atom->type == PS_ATOM_HOME)
                    ? "HOME"
                    : &atom->var.span.start[1],
                (atom->type == PS_ATOM_HOME)
                    ? 4
                    : atom->var.span.n - 1
            );
            if (var)
                add_part(parts, var->value, strlen(var->value), true,
                        (part->quote == PS_Q_NONE));
            break;
        case PS_ATOM_CMDSUB:
            if (sh_capture_internal(&atom->cmdsub.body, &rfd).intr) {
                res->interrupted = true;
                return -1;
            }

            read_to_eof(rfd, &data);
            trim_newlines(&data);

            if (part->quote == PS_Q_NONE) {
                da_charp split_res = {0};

                split_words(data.cstr, data.len, &split_res);

                for (size_t i = 0; i < split_res.size; ++i) {
                    add_part(
                        parts,
                        split_res.data[i],
                        strlen(split_res.data[i]),
                        (i == 0) ? true : false,
                        (part->quote == PS_Q_NONE)
                    );
                }

                argv_free_free(&split_res);
            } else {
                add_part(parts, data.cstr, data.len, true,
                        (part->quote == PS_Q_NONE));
            }

            linc_string_free(&data);
            xclose(rfd);

            break;
        case PS_ATOM_PROCSUB:
            sh_run_capture(&atom->procsub.body, &rfd);

            linc_string path = LINC_STRING_INIT;
            linc_string_appendf(&path, "/dev/fd/%d", rfd);
            add_part(parts, path.cstr, path.len, true,
                    (part->quote == PS_Q_NONE));
            linc_string_free(&path);

            *linc_array_push(&res->proc_sub_fds) = rfd;

            break;
        }
    }

    return 0;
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

    for (size_t i = 0; i < word->parts.size; ++i) {
        ps_part *part = &word->parts.data[i];

        if (part->quote == PS_Q_SINGLE) {
            if (part->atoms.size == 1)
                add_part(parts, part->atoms.data[0].text.span.start,
                        part->atoms.data[0].text.span.n, true, false);
            else
                add_part(parts, "", 0, true, false);
        } else if (part->quote == PS_Q_DOUBLE) {
            if (expand_part(part, parts, res) == -1)
                goto fail;
        } else if (part->quote == PS_Q_NONE) {
            if (expand_part(part, parts, res) == -1)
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

    if (word->parts.size == 1 &&
        word->parts.data[0].quote == PS_Q_NONE &&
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

    if (redir->is_hdoc)
        return 0;

    if (get_word_parts(word, &parts, res) == -1)
        return -1;

    if (word->parts.size == 1 &&
        word->parts.data[0].quote == PS_Q_NONE &&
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

void expand_hdoc(ex_redir *redir, ps_hdoc *hdoc) {
    linc_string hdoc_body = LINC_STRING_INIT;

    size_t end = (hdoc->delim_found)
        ? hdoc->lines.size - 1
        : hdoc->lines.size;

    for (size_t i = 0; i < end; ++i) {
        ps_atom *atom = &hdoc->lines.data[i];

        linc_string_append_n(&hdoc_body, atom->text.span.start,
            atom->text.span.n);
    }

    redir->hdoc_body = hdoc_body.cstr;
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
        ps_atom *index_atom = &cmd->for_st.ind;
        res->ind = xstrndup(index_atom->text.span.start, index_atom->text.span.n);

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
            .is_hdoc = spec->is_hdoc,
        };

        if (spec->is_hdoc) {
            expand_hdoc(redir, spec->hdoc);
        } else {
            if (expand_target(&spec->target, redir, res) == -1)
            goto fail;
        }
    }

    return 0;

fail:
    return -1;
}

void expand_free(ex_res *res) {
    for (size_t i = 0; i < res->redirs.size; ++i) {
        free(res->redirs.data[i].target);
        free(res->redirs.data[i].hdoc_body);
    }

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
