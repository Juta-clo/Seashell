#ifndef EXPANDER_H
#define EXPANDER_H

#include "linc/array.h"
#include "ast.h"
#include "utils.h"

#define EXPAND_REDIR   1
#define EXPAND_CMD     2
#define EXPAND_COMP    3

typedef struct {
    int io_num;
    int append;
    bool rdr_in;
    bool fd_dup;
    bool no_clob;
    bool in_out;
    bool is_hdoc;
    char *target;
    const char *hdoc;
} ex_redir;

typedef struct {
    char *pattern;
    char *literal;
} word_part;

typedef struct {
    da_charp patterns;
    ps_ast *body;
} ex_case;

LINC_ARRAY_TYPE(da_word_part, word_part);
LINC_ARRAY_TYPE(da_ex_redir, ex_redir);
LINC_ARRAY_TYPE(da_ex_case, ex_case);

typedef struct {
    ps_cmd_kind kind;
    da_ex_redir redirs;
    da_int proc_sub_fds;

    union {
        struct {
            da_charp argv;
            int argc;
        };

        struct {
            char *ind;
            da_charp vals;
        };

        struct {
            char *expr;
            da_ex_case cases;
        };
    };

    bool interrupted;
} ex_res;

void text_has_glob(char *text, size_t n, bool *has_glob);
char *expand_word_input(ps_word *word);
int expand_word(ps_word *word, da_charp *argv, ex_res *res);
int expand_cmd(ps_cmd *cmd, ex_res *res);
void expand_free(ex_res *res);

#endif
