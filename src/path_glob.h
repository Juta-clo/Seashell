#ifndef GLOB_H
#define GLOB_H

#include "utils.h"

void glob_pattern(const char *pattern, size_t len, da_charp *matches);
int glob_sys(const char *pattern, da_charp *matches);

#endif
