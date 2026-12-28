#include <string.h> /* include before libgen.h! */
#include <libgen.h>

#undef basename

#include "complete.h" // IWYU pragma: keep
#include "state.h" // IWYU pragma: keep
#include "ast.h"
#include "expander.h"
#include "glob.h"
#include "linc/xsys.h"
#include "shell.h"
#include "utils.h"

/*
static void input_reset_comp(void) {
    argv_free_free(&input.comp.hits);

    if (input.comp.saved && input.comp.ast)
        ast_release(input.comp.ast);

    input.comp = (input_comp){0};
}

static void input_complete(void) {
    ps_word *word = input.comp.word;
    da_charp *hits = &input.comp.hits;

    if (!input.comp.saved) {
        ps_opt popts = { .cont_on_err = true, .parse_all = true, };
        ps_parse p = ps_create(lstart(), line_len(), popts);

        if (ps_next(&p, &input.comp.ast) == PS_NONE)
            return;

        int word_type = ast_ind_word(input.off, input.comp.ast, &word);
        if (!word)
            goto reset;

        input.comp.word = word;
        input.comp.saved = true;

        input_complete_hits(word, word_type, hits, true);

        if (hits->size == 0)
            goto reset;
    }

    if (input.comp.cycling)
        word->n = strlen(hits->data[(input.comp.i - 1) % hits->size]);

    input_move(word->i);
    input_delete(DELETE_RANGE, &(del_ctx){ word->i, word->n });
    input_insert(INSERT_STR, hits->data[input.comp.i % hits->size]);

    LOG_INFO("    Match = %s", hits->data[input.comp.i % hits->size]);
    input.comp.cycling = true;
    ++input.comp.i;

    return;

reset:
    input_reset_comp();
}
*/

[[maybe_unused]]
static void complete_command(const char *cmd, da_charp *hits) {
    ASSERT(hits);

    *hits = (da_charp){0};

    da_charp candidates = build_path_candidates(cmd);

    for (size_t i = 0; i < candidates.size; ++i) {
        char *glob = candidates.data[i];
        da_charp path_hits;

        glob_sys(glob, &path_hits);

        memcpy(
            linc_array_insert(hits, hits->size, path_hits.size),
            path_hits.data, sizeof(char *) * path_hits.size
        );

        linc_array_free(&path_hits);
    }

    argv_free_free(&candidates);

    for (size_t i = 0; i < hits->size; ++i) {
        char *match = hits->data[i];
        hits->data[i] = xstrdup(basename(match));
        free(match);
    }
}

[[maybe_unused]]
static void escape_spaces(linc_string *str) {
    linc_string out = LINC_STRING_INIT;

    for (char *c = str->cstr; *c != '\0'; ++c) {
        if (*c == ' ') {
            if (c == str->cstr || c[-1] != '\\') {
                linc_string_append(&out, "\\ ");
            } else {
                linc_string_append(&out, " ");
            }
        } else
            linc_string_append_n(&out, c, 1);
    }

    linc_string_free(str);
    *str = out;
}

[[maybe_unused]]
static void complete_file(const char *glob, char *cli, da_charp *hits) {
    glob_sys(glob, hits);

    for (size_t i = 0; i < hits->size; ++i) {
        char *orig = cli;
        linc_string result = LINC_STRING_INIT;
        char *orig_copy = xstrdup(cli);
        char *hit_copy = hits->data[i];

        if (strstr(orig, "*")) {
            linc_string_append(&result, hit_copy);
        } else {
            char *dir_prefix = dirname(orig_copy);

            if (orig[strlen(orig) - 1] == '/') {
                linc_string_appendf(&result, "%s", orig);
            } else if (!STREQ(dir_prefix, ".")) {
                linc_string_append(&result, dir_prefix);
                if (!STREQ(result.cstr, "/"))
                    linc_string_append(&result, "/");
            } else if (strncmp(orig, "./", 2) == 0) {
                linc_string_append(&result, "./");
            }

            linc_string_append(&result, basename(hit_copy));
        }

        if (is_dir(hits->data[i]))
            linc_string_append(&result, "/");

        escape_spaces(&result);

        hits->data[i] = result.cstr;

        free(hit_copy);
        free(orig_copy);
    }
}

[[maybe_unused]]
static void input_complete_hits(ps_word *word, int word_type,
        da_charp *hits, bool log) {
    char *arg = expand_word_input(word);
    if (strlen(arg) == 0)
        return;

    char *orig = ast_word_str(word);

    linc_string glob = LINC_STRING_INIT;
    linc_string_appendf(&glob, "%s*", arg);

    if (log) {
        LOG_INFO("Attempting Completion");
        LOG_INFO("    glob = %s", glob.cstr);
        LOG_INFO("    orig = %s", orig);
    }

    if (word_type == PS_WORD_NAME)
        complete_command(glob.cstr, hits);

    if (word_type == PS_WORD_ARG || word_type == PS_WORD_REDIR ||
            hits->size == 0)
        complete_file(glob.cstr, orig, hits);

    free(orig);
    linc_string_free(&glob);

    if (log) {
        if (hits->size == 0) {
            LOG_INFO("    No Matches");
        } else {
            LOG_INFO("    %zu Matches", hits->size);
        }
    }
}
