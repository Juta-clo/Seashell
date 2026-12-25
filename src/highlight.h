#ifndef HIGHLIGHT_H
#define HIGHLIGHT_H

#include "input.h"
#include "lexer.h"

void input_highlight(input_buf *ibuf, const char *line, size_t n);
void input_highlight_tok(int start, int end, lx_kind kind, input_buf *ibuf);


#endif
