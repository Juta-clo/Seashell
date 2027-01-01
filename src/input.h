#ifndef INPUT_H
#define INPUT_H

#include <sys/signal.h>
#include "ast.h"
#include "linc/array.h"
#include "utils.h"

typedef void (*input_cb)(void);
extern void (*input_sig_cb)(void);

extern bool input_syntax_hl;

typedef struct input_cell input_cell;

struct input_cell {
    char *data;
    int i;
    int n;
    bool hl;
    bool attr_off;
    int fg;
    int bg;
    bool bold;
    bool under;
    size_t first;
};

typedef struct {
    size_t i;
    da_charp hits;
    ps_word *word;
    ps_ast *ast;
    bool saved;
    bool cycling;
} input_comp;

LINC_ARRAY_TYPE(da_cell, input_cell);

typedef struct {
    da_cell cells;
    int prompt_len;
    size_t start_i;
} input_buf;

void input_init(int input_fd, char *hist);
void input_deinit(void);

input_buf input_get_cells(const char *line, int start_i);
void input_draw_cell(input_cell *cell, input_cell *hl, bool err, bool mline);
void input_free_cells(input_buf *ibuf);

void input_set_suspend_mask(sigset_t suspend_mask);
void history_save(const char *file);
char *const *input_get_history(void);
void input_clear_history(void);
void input_reset_line_state(void);
void input_on_new_line(void);
char *input_get_line(const char *prompt);

#endif
