#include "linc/string.h"
#include "linc/xsys.h"
#include "input.h"
#include "state.h"
#include "utils.h"
#include "shell.h"
#include "config.h"

int main(int argc, char *const *argv) {
    env_init(argc, argv);
    xatexit(input_deinit);

    ps_opts popts = {
        .print_err = true,
        .parse_all = true,
        .alias = true,
    };

    if (sh_opts[OPT_INIT_CMD].found) {
        char *cmd = sh_opts[OPT_INIT_CMD].val_str;
        shell_run(cmd, strlen(cmd), popts);
    }

    if (sh_opts[OPT_SCRIPT].found) {
        char *script = sh_opts[OPT_SCRIPT].val_str;
        seashell_exit(shell_run(script, strlen(script), popts).val);
    }

    if (script_file) {
        sh_status status = shell_run_file(script_file, popts, false);
        seashell_exit(status.val);
    }

    popts.parse_all = false;
    popts.interactive = true;
    env.interactive = true;

    while (true) {
        char *line;
        linc_string prompt = LINC_STRING_INIT;

        config_get_prompt(&prompt);

        env.input = true;

        if (!(line = input_get_line(prompt.cstr)))
            fatal("input_get_line: EOF/Error");

        env.input = false;

        shell_run(line, strlen(line), popts);

        free(line);
        linc_string_free(&prompt);
    }
}
