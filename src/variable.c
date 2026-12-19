#include <string.h>
#include <assert.h>

#include "linc/xsys.h"
#include "state.h"
#include "utils.h"
#include "variable.h"
#include "map.h"
#include "utils.h"
#include "shell.h"

static bool verify_key(const void *key, bool param) {
    ASSERT(key);

    if (strlen(key) >= VAR_KEY_SIZE)
        return false;

    for (const char *c = key; *c != '\0'; ++c) {
        bool valid_key =
                ((*c >= 'a' && *c <= 'z') ||
                (*c >= 'A' && *c <= 'Z') ||
                (*c >= '0' && *c <= '9') ||
                *c == '-' || *c == '_' ||
                *c == '?');

        if (valid_key && c == key && !param)
            valid_key = !(*c >= '0' && *c <= '9');

        if (!valid_key)
            return false;
    }

    return true;
}

int add_var(map_t *vars, char *key, char *value, bool export, bool param) {
    if (!verify_key(key, param))
        return -1;

    if (STREQ("PID", key))
        value = int_to_str(getpid());

    sh_var *var = lookup_var(vars, key);
    if (var)
        free(var->value);

    var = xcalloc(1, sizeof(sh_var));
    var->value = xmalloc(strlen(value) + 1);
    strcpy(var->value, value);

    if (export) {
        var->export = export;

        if (setenv(key, var->value, true) == -1)
            err_exit("setenv");
    }

    if (mp_str_add(vars, key, var) == -1)
        fatal("mp_str_add");

    return 0;
}

int get_last_status(void) {
    sh_var *var = lookup_var(&env.vars, "?");
    if (!var)
        return -1;

    int status;

    if (get_int(var->value, &status, GET_INT_NON_NEG) == -1)
        return EXIT_FAILURE;

    return status;
}

void update_status_variable(int status) {
    char exit_stat[64];
    snprintf(exit_stat, 64, "%d", status);
    add_var(&env.vars, "?", exit_stat, false, false);
}

sh_var *lookup_var(map_t *vars, const char *key) {
    void *value;

    mp_str_lookup(vars, key, &value);

    return value;
}

sh_var *lookup_var_n(map_t *vars, const char *key, size_t key_len) {
    void *value;

    char key_buf[VAR_KEY_SIZE];
    strncpy(key_buf, key, key_len);
    key_buf[key_len] = '\0';

    mp_str_lookup(vars, key_buf, &value);

    return value;
}

int delete_var(map_t *vars, char *key, bool param) {
    if (!verify_key(key, param))
        return -1;

    sh_var *var = lookup_var(vars, key);
    if (var) {
        if (unsetenv(key) == -1)
            err_exit("unsetenv");

        free(var->value);
        mp_str_delete(vars, key, true);
    }

    return 0;
}

void export_vars(void) {
    for (size_t i = 0; i < env.vars.pairs.size; ++i) {
        mpair *pair = &env.vars.pairs.data[i];
        sh_var *var = pair->value;

        if (var->export)
            if (setenv(pair->key, var->value, 1) == -1)
                err_exit_imp("setenv");
    }
}
