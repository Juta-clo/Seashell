#ifndef VARIABLE_H
#define VARIABLE_H

#define VAR_KEY_SIZE 4096

#define VAR_PARAM  1
#define VAR_EXPORT 2

#include "map.h"

typedef struct {
    char *value;
} sh_var;

int var_add(map_t *vars, char *key, char *value, uint64_t flags);
int var_delete(map_t *vars, char *key, bool param);

sh_var *var_lookup(map_t *vars, const char *key);
sh_var *var_lookup_n(map_t *vars, const char *key, size_t key_len);

int var_status_get(void);
void var_status_update(int status);

#endif
