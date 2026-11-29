#ifndef VARIABLE_H
#define VARIABLE_H

#define VAR_KEY_SIZE 4096

#include "map.h"

typedef struct {
    char *value;
    bool export;
} sh_var;

int add_var(map_t *vars, char *key, char *value, bool export, bool param);
int get_last_status(void);
void update_status_variable(int status);
sh_var *lookup_var(map_t *vars, const char *key);
sh_var *lookup_var_n(map_t *vars, const char *key, size_t key_len);
int delete_var(map_t *vars, char *key, bool param);
void export_vars(map_t *vars);

#endif
