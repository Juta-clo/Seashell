// #include "builtins.h"
// #include "expander.h"
// #include "glob.h"
// #include "input.h"
// #include "printty.h"
//
// static bool is_path(const char *text) {
//     if (*text == '\0')
//         return false;
//
//     da_charp hits = {0};
//     linc_string glob = LINC_STRING_INIT;
//     bool path_found = false;
//
//     linc_string_appendf(&glob, "%s*", text);
//     glob_sys(glob.cstr, &hits);
//
//     for (size_t i = 0; i < hits.size; ++i) {
//         if (is_dir(hits.data[i]) || is_file(hits.data[i])) {
//             path_found = true;
//             break;
//         }
//     }
//
//     argv_free_free(&hits);
//     linc_string_free(&glob);
//
//     return path_found;
// }
//
// static bool is_name(const char *text) {
//     bool name_found = false;
//
//     if (strstr(text, "/")) {
//         if (is_bin(text))
//             name_found = true;
//     } else if (get_builtin(text)) {
//         name_found = true;
//     } else if (mp_lookup(&env.funcs, text, strlen(text), nullptr)) {
//         name_found = true;
//     } else {
//         name_found = in_path(text);
//     }
//
//     if (mp_lookup(&env.aliases, text, strlen(text), nullptr))
//         name_found = true;
//
//     return name_found;
// }
//
// static int cell_index(int *start, int *end, input_buf *ibuf) {
//     ASSERT(start);
//     ASSERT(end);
//     ASSERT(ibuf);
//
//     int tok_start = *start + ibuf->start_i;
//     int tok_end = *end + ibuf->start_i;
//
//     for (size_t i = 0; i < ibuf->cells.size; ++i) {
//         input_cell *cell = &ibuf->cells.data[i];
//
//         if (tok_start == cell->i)
//             *start = i;
//
//         if (tok_end == cell->i) {
//             *end = i + 1;
//             return 0;
//         }
//     }
//
//     return -1;
// }
//
// static void add_highlight(int start, int end, int fg, int bg, bool bold,
//         bool under, input_buf *ibuf) {
//     ASSERT(ibuf);
//
//     if (cell_index(&start, &end, ibuf) == -1)
//         return;
//
//     input_cell *cell = linc_array_insert(&ibuf->cells, start, 1);
//     *cell = (input_cell){
//         .hl = true,
//         .fg = fg,
//         .bg = bg,
//         .bold = bold,
//         .under = under
//     };
//
//     cell = linc_array_insert(&ibuf->cells, end + 1, 1);
//     *cell = (input_cell){
//         .hl = true,
//         .attr_off = true
//     };
// }
//
// static void highlight_arg(ps_word *word, input_buf *ibuf, bool hl_opt) {
//     char *arg = expand_word_input(word);
//     bool path_found = is_path(arg);
//
//     for (size_t i = 0; i < word->segments.size; ++i) {
//         ps_segment *seg = &word->segments.data[i];
//
//         int start;
//         int end;
//         int fg = -1;
//         bool under = (path_found);
//         bool bold = false;
//
//         if (seg->quote == PS_Q_NONE) {
//             start = seg->i;
//             end = seg->i + (seg->n - 1);
//
//             if (hl_opt) {
//                 if (seg->raw[0] == '-' && seg->raw[1] != '-')
//                     fg = PRINTTY_CYAN;
//
//                 if (seg->raw[0] == '-' && seg->raw[1] == '-')
//                     fg = PRINTTY_BLUE;
//             }
//         } else {
//             start = seg->i - 1;
//             end = seg->i + seg->n;
//             fg = PRINTTY_GREEN + 8;
//
//             // if (seg->no_term)
//             //     --end;
//         }
//
//         add_highlight(start, end, fg, -1, bold, under, ibuf);
//     }
// }
//
// void input_highlight_tok(int start, int end, lx_kind kind, input_buf *ibuf) {
//     int fg = -1;
//     int bg = -1;
//     int bold = false;
//     bool under = false;
//
//     if (kind == LX_TOK_PIPE || kind == LX_TOK_AND_IF ||
//         kind == LX_TOK_OR_IF) {
//         fg = PRINTTY_YELLOW;
//     } else if (kind == LX_TOK_LPAREN || kind == LX_TOK_RPAREN ||
//                kind == LX_TOK_LBRACE || kind == LX_TOK_RBRACE) {
//         fg = PRINTTY_MAGENTA;
//     } else if (lx_is_redir(kind) || kind == LX_TOK_IO_NUM) {
//         fg = PRINTTY_CYAN;
//     } else if (kind == LX_TOK_AMPER) {
//         fg = PRINTTY_CYAN;
//         bold = true;
//     } else if (kind == LX_TOK_SEMI) {
//         fg = PRINTTY_MAGENTA;
//     } else if (kind == LX_TOK_TEXT) {
//         /* Reserved word */
//         fg = PRINTTY_YELLOW;
//     }
//
//     add_highlight(start, end, fg, bg, bold, under, ibuf);
// }
//
// static void highlight_err(int start, int end, input_buf *ibuf) {
//     int fg = PRINTTY_RED;
//     int bg = -1;
//     int bold = true;
//     int under = false;
//
//     add_highlight(start, end, fg, bg, bold, under, ibuf);
// }
//
// static void highlight_command(ps_word *word, input_buf *ibuf) {
//     ASSERT(word && ibuf);
//
//     char *arg = expand_word_input(word);
//     bool name_found = is_name(arg);
//     bool path_found = is_path(arg);
//
//     int start = word->i;
//     int end = word->i + (word->n - 1);
//     int fg = -1;
//     bool bold = false;
//     bool under = false;
//
//     if (name_found) {
//         fg = PRINTTY_GREEN;
//     } else if (path_found) {
//         under = true;
//     } else {
//         highlight_err(start, end, ibuf);
//         return;
//     }
//
//     add_highlight(start, end, fg, -1, bold, under, ibuf);
// }
//
//
//
// void node_higlight(ast_node_info node, void *ctx) {
//     input_buf *ibuf = ctx;
//
//     if (node.tok_kind == LX_TOK_EOF)
//         return;
//
//     if (node.err_tok) {
//         highlight_err(node.i, node.i + (node.n - 1), ibuf);
//     } else if (node.tok_kind != LX_TOK_TEXT || (node.tok_spec != LX_SP_NONE &&
//             node.tok_spec != LX_SP_SIMPLE && node.word_type == PS_WORD_NONE)) {
//         input_highlight_tok(node.i, node.i + (node.n - 1), node.tok_kind,
//                 ibuf);
//     } else if (node.word) {
//         if (node.word_type == PS_WORD_NAME) {
//             highlight_command(node.word, ibuf);
//         } else {
//             highlight_arg(node.word, ibuf, node.word_type == PS_WORD_ARG);
//         }
//     }
// }
//
// void input_highlight(input_buf *ibuf, char *line, size_t n) {
//     assert(ibuf && line);
//
//     if (n == 0)
//         return;
//
//     ps_ast *ast;
//     ps_opt popts = { .cont_on_err = true, .parse_all = true, };
//     ps_parse p = ps_create(line, n, popts);
//
//     if (ps_next(&p, &ast) != PS_OK)
//         return;
//
//     ast_visitor(ast, node_higlight, ibuf);
//     ast_release(ast);
// }
