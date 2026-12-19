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

int var_add(map_t *vars, char *key, char *value, uint64_t flags) {
    if (!verify_key(key, (flags & VAR_PARAM)))
        return -1;

    if (STREQ("PID", key))
        value = int_to_str(getpid());

    sh_var *var = var_lookup(vars, key);
    if (var)
        free(var->value);

    var = xcalloc(1, sizeof(sh_var));
    var->value = xmalloc(strlen(value) + 1);
    strcpy(var->value, value);

    if ((flags & VAR_EXPORT) && setenv(key, var->value, true) == -1)
        err_exit("setenv");

    mp_add(vars, key, strlen(key), var, true);

    return 0;
}

int var_status_get(void) {
    sh_var *var = var_lookup(&env.vars, "?");
    if (!var)
        return -1;

    int status;

    if (get_int(var->value, &status, GET_INT_NON_NEG) == -1)
        return EXIT_FAILURE;

    return status;
}

void var_status_update(int status) {
    char exit_stat[64];
    snprintf(exit_stat, 64, "%d", status);
    var_add(&env.vars, "?", exit_stat, 0);
}

sh_var *var_lookup(map_t *vars, const char *key) {
    void *value;
    mp_lookup(vars, key, strlen(key), &value);

    return value;
}

sh_var *var_lookup_n(map_t *vars, const char *key, size_t key_len) {
    void *value;

    char key_buf[VAR_KEY_SIZE];
    strncpy(key_buf, key, key_len);
    key_buf[key_len] = '\0';

    mp_lookup(vars, key_buf, key_len, &value);

    return value;
}

int var_delete(map_t *vars, char *key, bool param) {
    if (!verify_key(key, param))
        return -1;

    sh_var *var = var_lookup(vars, key);
    if (var) {
        if (unsetenv(key) == -1)
            err_exit("unsetenv");

        free(var->value);
        mp_delete(vars, key, strlen(key), true);
    }

    return 0;
}
