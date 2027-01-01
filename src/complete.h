#ifndef COMPLETE_H
#define COMPLETE_H

#include <stddef.h>

typedef struct {
    size_t start;
    const char *text;
} comp_result;

comp_result in_complete(size_t curs, const char *line, size_t n);

#endif
