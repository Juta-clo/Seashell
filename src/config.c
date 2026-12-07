#include <linc/xsys.h>
#include "config.h"
#include "shell.h"
#include "state.h"
#include "utils.h"
#include "variable.h"

#define PFUNC "sea_prompt"
#define PFUNC_LEN (sizeof(PFUNC) - 1)

void config_get_prompt(linc_string *prompt) {
    if (mp_str_lookup(&env.funcs, PFUNC, nullptr) == -1) {
        linc_string_append(prompt, "> ");
        return;
    }

    int saved_status =  get_last_status();
    int rfd;
    ps_opts opts = { .print_err = true };
    sh_status status = shell_capture_internal(PFUNC, PFUNC_LEN, &rfd, opts);

    read_to_eof(rfd, prompt);
    trim_newlines(prompt);
    xclose(rfd);

    if (status.intr)
        printf("\n");

    update_status_variable(saved_status);
}

void config_init(void) {
    /* sourcing? */
    env.func_level += 1;

    ps_opts popts = {
        .print_err = true,
        .alias = true
    };

    if (opts[OPT_CONFIG].found) {
        shell_run_file(opts[OPT_CONFIG].val_str, popts, false);
    } else {
        char *config = make_sea_file(".searc");
        shell_run_file(config, popts, true);
        LOG_INFO("loaded config file: %s", config);
        free(config);
    }

    env.func_level -= 1;
}
