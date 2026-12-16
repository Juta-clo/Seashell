#include <assert.h>
#include <vterm.h>
#include <regex.h>

#include <linc/array.h>
#include "linc/xsys.h"
#include "unity_fixture.h" // IWYU pragma: keep
#include "t_fixture.h" // IWYU pragma: keep
#include "t_vterm.h"
#include "t_assert.h"
#include "t_harness.h"

static char reg_chars[] = {
    /* leave ']', '-', '}' out cause only valid contexually */
    '[', '.', '*', '+', '?', '(', ')', '{', '|', '^', '$', '\\'
};

static int fg, bg, bold, under;

static bool is_regex_char(char c) {
    for (size_t i = 0; i < sizeof(reg_chars); ++i)
        if (reg_chars[i] == c)
            return true;

    return false;
}

static void expand_test_reset(void) {
    fg = -1;
    bg = -1;
    bold = false;
    under = false;
}

static void vt_output_cb(const char *bytes, size_t len, void *user) {
    if (len == 0 || !bytes || !user)
        return;

    linc_string_append_n(&test->pty_in_data, bytes, len);

    int mfd = *(int *)user;
    if ((size_t) write(mfd, bytes, len) != len)
        xtest_fatal("vterm_output_cb: write: failed/partial");
}

static int letter_to_color(char c) {
    switch (c) {
    case 'b':  return VT_COL_BLACK;
    case 'r':  return VT_COL_RED;
    case 'g':  return VT_COL_GREEN;
    case 'y':  return VT_COL_YELLOW;
    case 'x':  return VT_COL_BLUE;
    case 'm':  return VT_COL_MAGENTA;
    case 'c':  return VT_COL_CYAN;
    case 'w':  return VT_COL_WHITE;
    case 'B':  return VT_COL_BRIGHT_BLACK;
    case 'R':  return VT_COL_BRIGHT_RED;
    case 'G':  return VT_COL_BRIGHT_GREEN;
    case 'X':  return VT_COL_BRIGHT_BLUE;
    case 'Y':  return VT_COL_BRIGHT_YELLOW;
    case 'M':  return VT_COL_BRIGHT_MAGENTA;
    case 'C':  return VT_COL_BRIGHT_CYAN;
    case 'W':  return VT_COL_BRIGHT_WHITE;
    default:   xtest_fatal("bad color specifier");
    }
}

static void handle_vt_color(char *c, int *ind) {
    if (*c == ']') {
        fg = bg = -1;
        bold = under = false;
        ++*ind;
        return;
    }

    enum {
        ON_FG,
        ON_BG,
        ON_ATTR,
    } mode = ON_FG;

    while (*c != ']') {
        switch (mode) {
        case ON_FG:
            if (*c == ',') {
                mode = ON_BG;
            } else
                fg = letter_to_color(*c);
            break;
        case ON_BG:
            if (*c == ',') {
                mode = ON_ATTR;
            } else
                bg = letter_to_color(*c);
            break;
        case ON_ATTR:
            switch (*c) {
            case 'b':  bold = true; break;
            case 'u':  under = true; break;
            case '\0': xtest_fatal("bad attribute specifier: '\\0'");
            default:   xtest_fatal("bad attribute specifier: %c", *c);
            }
        }

        ++c;
        ++*ind;
    }

    ++*ind;
}

static bool handle_test_spec_ch(char *c, linc_string *out, int *ind) {
    ++*ind;

    switch (c[1]) {
    case 'd':
        linc_string_append(out, "[0-9]+");
        return true;
    case '%':
        linc_string_push(out, '%');
        return false;
    case 's':
        linc_string_append(out, "[`]+");
        return true;
    case '[':
        handle_vt_color(&c[2], ind);
        return true;
    default:
        xtest_fatal("bad test specifier: %c", c[1]);
    }
}

static linc_string expand_test_specifiers(char *line, vt_snap *snap,
        bool render) {
    linc_string out = LINC_STRING_INIT;

    if (!render)
        linc_string_push(&out, '^');

    int line_len = (line) ? strlen(line) : 0;
    int cells_created = 0;

    for (int i = 0; i < line_len; ++i) {
        if (line[i] == '%') {
            if (render) {
                if (line[i + 1] == '[') {
                    ++i;
                    handle_vt_color(&line[i + 1], &i);
                    continue;
                } else {
                    linc_string_push(&out, line[i]);
                }
            } else if (handle_test_spec_ch(&line[i], &out, &i))
                continue;
        } else {
            if (!render) {
                if (is_regex_char(line[i]))
                    linc_string_push(&out, '\\');
            }

            linc_string_push(&out, line[i] == ' ' ? '`' : line[i]);
        }

        *linc_array_push(&snap->cells) = (vt_cell){
            .fg = fg,
            .bg = bg,
            .bold = bold,
            .under = under
        };

        ++cells_created;
    }

    for (int i = 0; i < snap->cols - cells_created; ++i) {
        *linc_array_push(&snap->cells) = (vt_cell){ .fg = -1, .bg = -1, };

        if (render)
            linc_string_push(&out, ' ');
    }

    if (!render)
        linc_string_append(&out, "[ ]*$");

    return out;
}

bool vt_snap_cmp(vt_snap *exp, bool attr) {
    assert(exp);

    int rv;
    char errbuf[BUFSIZ];
    vt_snap snap = vt_get_snap();
    regex_t reg;

    for (int row = 0; row < test->vt.rows; ++row) {
        rv = regcomp(&reg, exp->lines.data[row], REG_EXTENDED | REG_NOSUB);

        if (rv != 0) {
            regerror(rv, &reg, errbuf, BUFSIZ);
            xtest_fatal("regcomp: %s", errbuf);
        }

        rv = regexec(&reg, snap.lines.data[row], 0, NULL, 0);

        if (rv == REG_NOMATCH) {
            vt_free_snap(&snap);
            regfree(&reg);
            return false;
        } else if (rv != 0) {
            regerror(rv, &reg, errbuf, BUFSIZ);
            xtest_fatal("regexec: %s", errbuf);
        }

        regfree(&reg);

    }

    for (size_t i = 0; attr && i < exp->cells.size; ++i) {
        if(snap.cells.size != exp->cells.size)
            xtest_fatal("snaps with different cell count! %zu and %zu",
                    exp->cells.size, snap.cells.size);

        vt_cell *exp_cell = &exp->cells.data[i];
        vt_cell *act_cell = &snap.cells.data[i];

        bool success = true;

        if (exp_cell->fg != act_cell->fg)
            success = false;
        if (exp_cell->bg != act_cell->bg)
            success = false;
        if (exp_cell->bold != act_cell->bold)
            success = false;
        if (exp_cell->under != act_cell->under)
            success = false;

        if (!success) {
            vt_free_snap(&snap);
            return false;
        }
    }

    if (exp->crow != snap.crow || exp->ccol != snap.ccol) {
        vt_free_snap(&snap);
        return false;
    }

    vt_free_snap(&snap);
    return true;
}

static void log_pty_io(const char *msg, size_t n, bool input) {
    linc_string pty_copy = LINC_STRING_INIT;

    if (input) {
        linc_string_set(&pty_copy, test->pty_in_data.cstr);
    } else {
        linc_string_set(&pty_copy, test->pty_out_data.cstr);
    }

    convert_special_chars(&pty_copy);

    linc_string tmp = LINC_STRING_INIT;
    linc_string_set_n(&tmp, msg, n);
    convert_special_chars(&tmp);

    if (tmp.len == 0)
        return;

    bool is_cutoff = tmp.len > 20;
    int print_n = MIN(20, (int)tmp.len);

    test_log((input) ? "SEND" : "SCREEN", "%s:[%zu..%zu) {%.*s%s}",
        (input) ? "in" : "out",
        pty_copy.len - tmp.len, pty_copy.len,
        print_n, tmp.cstr,
        (is_cutoff) ? " ..." : ""
    );

    linc_string_free(&tmp);
    linc_string_free(&pty_copy);
}

void vt_write(const char *str) {
    const char *c = str;
    size_t left = strlen(str);
    while (left != 0) {
        size_t n = vterm_input_write(test->vt.vp, c, left);
        c += n;
        left -= n;
    }

    log_pty_io(str, strlen(str), false);
}

da_int vt_ch_dirty(vt_snap *exp, vt_snap *act, bool *curs_dirty, bool hl) {
    regex_t reg;
    char reg_errbuf[BUFSIZ];
    da_int out = {0};

    *curs_dirty = exp->crow != act->crow || exp->ccol != act->ccol;

    for (int row = 0; row < test->vt.rows; ++row) {
        int rv = regcomp(&reg, exp->lines.data[row],
                REG_EXTENDED | REG_NOSUB);

        if (rv != 0) {
            regerror(rv, &reg, reg_errbuf, BUFSIZ);
            xtest_fatal("regcomp: %s", reg_errbuf);
        }

        rv = regexec(&reg, act->lines.data[row], 0, NULL, 0);
        if (rv != REG_NOMATCH && rv != 0) {
            regerror(rv, &reg, reg_errbuf, BUFSIZ);
            xtest_fatal("regexec: %s", reg_errbuf);
        }

        if (rv == REG_NOMATCH) {
            *linc_array_push(&out) = row;
        } else if (hl) {
            size_t row_len = strlen(exp->lines.data[row]);

            for (size_t col = 0; col < row_len; ++col) {
                vt_cell *exp_cell = &exp->cells.data[row * exp->cols + col];
                vt_cell *act_cell = &act->cells.data[row * exp->cols + col];

                if (exp_cell->fg != act_cell->fg ||
                    exp_cell->bold != act_cell->bold ||
                    exp_cell->under != act_cell->under) {
                    *linc_array_push(&out) = row;
                    break;
                }
            }
        }

        regfree(&reg);
    }

    return out;
}

void vt_free_snap(vt_snap *snap) {
    assert(snap);

    for (size_t i = 0; i < snap->lines.size; ++i)
        free(snap->lines.data[i]);

    linc_array_free(&snap->lines);
    linc_array_free(&snap->cells);
    *snap = (vt_snap){0};
}

vt_snap *vt_take_snap(void) {
    vt_snap snap = vt_get_snap();
    *linc_array_push(&test->snaps) = snap;
    return &test->snaps.data[test->snaps.size - 1];
}

vt_snap vt_get_snap(void) {
    vt_snap snap = {0};

    VTermPos curs_pos;
    vterm_state_get_cursorpos(test->vt.st, &curs_pos);

    snap.rows = test->vt.rows;
    snap.cols = test->vt.cols;
    snap.crow = curs_pos.row;
    snap.ccol = curs_pos.col;

    for (int row = 0; row < test->vt.rows; ++row) {
        char **line = linc_array_push(&snap.lines);
        *line = calloc(1, test->vt.cols + 1);
        if (!line)
            xtest_fatal("calloc: %m");

        for (int col = 0; col < test->vt.cols; ++col) {
            VTermScreenCell cell;
            VTermPos pos = { .row = row, .col = col };

            if (!vterm_screen_get_cell(test->vt.scr, pos, &cell))
                xtest_fatal("vterm_screen_get_cell");

            if (cell.chars[0] > 127)
                PTY_TEST_FAIL("TEST", "non ascii in vterm");

            if (cell.chars[0] == ' ')
                cell.chars[0] = '`';
            else if (cell.chars[0] == 0)
                cell.chars[0] = ' ';

            if (!VTERM_COLOR_IS_DEFAULT_FG(&cell.fg))
                if (!VTERM_COLOR_IS_INDEXED(&cell.fg))
                    PTY_TEST_FAIL("TEST", "non indexed fg color in vterm");
            if (!VTERM_COLOR_IS_DEFAULT_BG(&cell.bg))
                if (!VTERM_COLOR_IS_INDEXED(&cell.bg))
                    PTY_TEST_FAIL("TEST", "non indexed bg color in vterm");

            (*line)[col] = cell.chars[0];

            vt_cell *snap_cell = linc_array_push(&snap.cells);

            *snap_cell = (vt_cell){
                .ch = cell.chars[0],
                .bold = cell.attrs.bold,
                .under = cell.attrs.underline,
                .fg = -1,
                .bg = -1
            };

            if (!VTERM_COLOR_IS_DEFAULT_FG(&cell.fg))
                snap_cell->fg = cell.fg.indexed.idx;
            if (!VTERM_COLOR_IS_DEFAULT_BG(&cell.bg))
                snap_cell->bg = cell.bg.indexed.idx;
        }
    }

    return snap;
}

void vt_lines_to_snap(char **lines, vt_snap *snap, int crow, int ccol,
        bool render) {
#define VTERM_ROWS_MAX 4096
    assert(lines);
    assert(test->vt.rows <= 4096);
    assert(snap);

    if (crow < 0 || crow >= test->vt.rows)
        xtest_fatal("lines_to_vterm_snap: out of bounds start row");
    if (ccol < 0 || ccol >= test->vt.cols)
        xtest_fatal("lines_to_vterm_snap: out of bounds start col");

    *snap = (vt_snap){
        .rows = test->vt.rows, .cols = test->vt.cols,
        .crow = crow, .ccol = ccol
    };

    for (int i = 0; i < test->vt.rows && lines[i]; ++i)
        if (i == test->vt.rows - 1 && lines[i + 1])
            xtest_fatal("lines_to_term: Too many terminal lines");

    expand_test_reset();
    bool lines_done = false;

    for (int i = 0; i < test->vt.rows; ++i) {
        if (!lines_done && lines[i] == NULL)
            lines_done = true;

        linc_string s;

        if (!lines_done) {
            s = expand_test_specifiers(lines[i], snap, render);
        } else {
            s = expand_test_specifiers(NULL, snap, render);
        }

        *linc_array_push(&snap->lines) = xstrdup(s.cstr);
        linc_string_free(&s);
    }
}

void vt_send_str(const char *msg) {
    VTerm *vtty = test->vt.vp;

    for (const char *c = msg; *c != '\0'; ++c) {
        uint32_t key = *c;

        if (*c == '\n') {
            vterm_keyboard_key(vtty, VTERM_KEY_ENTER, VTERM_MOD_NONE);
        } else if (*c == '\b') {
            vterm_keyboard_key(vtty, VTERM_KEY_BACKSPACE, VTERM_MOD_NONE);
        } else {
            vterm_keyboard_unichar(vtty, key, VTERM_MOD_NONE);
        }
    }

    log_pty_io(msg, strlen(msg), true);
}

void vt_send_ch(char ch, VTermModifier mod) {
    vterm_keyboard_unichar(test->vt.vp, ch, mod);
    log_pty_io((char[]){ch, '\0'}, 1, true);
}

void vt_send_key_imp(VTermKey key, VTermModifier mod, const char *key_name) {
    vterm_keyboard_key(test->vt.vp, key, mod);
    test_log("SEND", "[%s]", key_name);
}

vt_vterm vt_new_vterm(int *fd, int rows, int cols) {
    vt_vterm vt;

    vt.vp = vterm_new(rows, cols);
    if (!vt.vp)
        xtest_fatal("vterm_new");

    vt.rows = rows;
    vt.cols = cols;

    vterm_set_utf8(vt.vp, 1);

    vt.scr = vterm_obtain_screen(vt.vp);
    if (!vt.scr)
        xtest_fatal("vterm_obtain_screen");

    vt.st = vterm_obtain_state(vt.vp);
    if (!vt.st)
        xtest_fatal("vterm_obtain_state");

    vterm_screen_reset(vt.scr, 1);
    vterm_screen_enable_reflow(vt.scr, true);
    vterm_output_set_callback(vt.vp, vt_output_cb, fd);

    return vt;
}
