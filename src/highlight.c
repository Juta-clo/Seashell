#include "builtins.h"
#include "glob.h"
#include "input.h"
#include "printty.h"
#include "shell.h"
#include "ast.h"
#include "state.h"
#include "visitors.h"

#define HL_BOLD  1
#define HL_UNDER 2

#define HL_SPAN(_span, _fg, _attrs, _ibuf) \
    do { \
        add_highlight(\
            (_span)->i, (_span)->i + ((_span)->n - 1), \
            _fg, -1, _attrs, _ibuf \
        ); \
    } while (false)

typedef struct {
    input_buf *ibuf;
    uint32_t attrs;
} hl_visitor_ctx;

static bool is_path(const char *text, int n) {
    if (n == 0)
        return false;

    da_charp hits = {0};
    linc_string glob = LINC_STRING_INIT;
    bool path_found = false;

    linc_string_appendf(&glob, "%.*s*", n, text);
    glob_sys(glob.cstr, &hits);

    for (size_t i = 0; i < hits.size; ++i) {
        if (is_dir(hits.data[i]) || is_file(hits.data[i])) {
            path_found = true;
            break;
        }
    }

    argv_free_free(&hits);
    linc_string_free(&glob);

    return path_found;
}

static bool is_name(const char *text) {
    bool name_found = false;

    if (strstr(text, "/")) {
        if (is_bin(text))
            name_found = true;
    } else if (get_builtin(text)) {
        name_found = true;
    } else if (mp_lookup(&env.funcs, text, strlen(text), nullptr)) {
        name_found = true;
    } else {
        name_found = in_path(text);
    }

    return name_found;
}

static int cell_index(int *start, int *end, input_buf *ibuf) {
    ASSERT(start);
    ASSERT(end);
    ASSERT(ibuf);

    int tok_start = *start + ibuf->start_i;
    int tok_end = *end + ibuf->start_i;

    for (size_t i = 0; i < ibuf->cells.size; ++i) {
        input_cell *cell = &ibuf->cells.data[i];

        if (tok_start == cell->i)
            *start = i;

        if (tok_end == cell->i) {
            *end = i + 1;
            return 0;
        }
    }

    return -1;
}

static void add_highlight(int start, int end, int fg, int bg, uint32_t attrs,
        input_buf *ibuf) {
    ASSERT(ibuf);

    if (cell_index(&start, &end, ibuf) == -1)
        return;

    input_cell *cell = linc_array_insert(&ibuf->cells, start, 1);
    *cell = (input_cell){
        .hl = true,
        .fg = fg,
        .bg = bg,
        .bold = (attrs & HL_BOLD),
        .under = (attrs & HL_UNDER)
    };

    input_cell *cell2 = linc_array_insert(&ibuf->cells, end + 1, 1);
    *cell2 = (input_cell){
        .hl = true,
        .attr_off = true,
        .fg = fg,
        .bg = bg,
        .bold = (attrs & HL_BOLD),
        .under = (attrs & HL_UNDER)
    };
}

static void hl_tok(ast_node_info *ninfo, ast_tinfo *tinfo, hl_visitor_ctx *ctx) {
    int fg = -1, bg = -1;
    uint32_t attrs = ctx->attrs;
    lx_tok tok = tinfo->tok;

    if (tok.kind == LX_TOK_EOF)
        return;

    if (tinfo->err_tok) {
        fg = PRINTTY_RED;
        attrs |= HL_BOLD;
        add_highlight(tok.i, tok.i + (tok.n - 1), fg, bg, attrs, ctx->ibuf);
        return;
    }

    switch (tok.kind) {
    case LX_TOK_PIPE:
    case LX_TOK_AND_IF:
    case LX_TOK_OR_IF:
    case LX_TOK_BACKSL:
        fg = PRINTTY_YELLOW;
        break;

    case LX_TOK_LPAREN:
    case LX_TOK_RPAREN:
    case LX_TOK_LBRACE:
    case LX_TOK_RBRACE:
    case LX_TOK_SEMI:
    case LX_TOK_CMDSUB:
    case LX_TOK_PROCSUB:
        fg = PRINTTY_MAGENTA;
        break;

    case LX_TOK_AMPER:
        fg = PRINTTY_CYAN;
        attrs |= HL_BOLD;
        break;

    case LX_TOK_TEXT:
        if (ninfo->ctx != AST_CTX_NONE)
            fg = PRINTTY_GREEN + 8;
        else if (tinfo->keyword)
            fg = PRINTTY_YELLOW;
        break;

    case LX_TOK_DBLQ:
    case LX_TOK_SGLQ:
        fg = PRINTTY_GREEN + 8;
        break;

    case LX_TOK_VAR:
        fg = PRINTTY_CYAN;
        break;

    default:
        if (lx_is_redir(tok.kind))
            fg = PRINTTY_CYAN;
        break;
    }

    add_highlight(tok.i, tok.i + (tok.n - 1), fg, bg, attrs, ctx->ibuf);
}

static ast_directive hl_visitor(ast_node_info *ninfo, ast_visitor *v) {
    hl_visitor_ctx *ctx = v->user;
    ast_span *span = &ninfo->span;

    switch (ninfo->type) {
    case AST_NODE_WORD:
        int fg = -1;
        ctx->attrs = 0;

        char *text = try_expand_word(ninfo->node, nullptr);

        if (text && is_path(text, strlen(text)))
            ctx->attrs |= HL_UNDER;

        if (text && ninfo->ctx == AST_CTX_NAME) {
            bool found_path = is_path(text, strlen(text));
            bool found_name = is_name(text);

            if (found_name) {
                fg = PRINTTY_GREEN;
            } else if (!found_path) {
                fg = PRINTTY_RED;
                ctx->attrs |= HL_BOLD;
            }

            HL_SPAN(span, fg, ctx->attrs, ctx->ibuf);
            free(text);
            ctx->attrs = 0;
            return AST_SKIP;
        }

        free(text);
        break;
    default:
        for (size_t i = 0; i < span->toks.size; ++i)
            hl_tok(ninfo, &span->toks.data[i], ctx);
        break;
    }

    return AST_DESCEND;
}

void in_highlight(input_buf *ibuf, const char *line, size_t n) {
    ASSERT(ibuf && line);

    if (n == 0)
        return;

    ps_ast *ast;
    ps_parse p = ps_create(line, n, (ps_opt){.cont_on_err=1,.parse_all=1});
    int rv = ps_next(&p, &ast);
    ps_destroy(&p);

    if (rv != PS_OK)
        return;

    hl_visitor_ctx ctx = { .ibuf = ibuf, };

    ast_visit(AST_NODE_AST, ast, &(ast_visitor){.cb=hl_visitor,.user=&ctx});
    ast_unref(ast);
}
