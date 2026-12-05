#include "linc/string.h"
#include "linc/xsys.h"
#include "input.h"
#include "state.h"
#include "utils.h"
#include "shell.h"
#include "config.h"

int main(int argc, char *const *argv) {
    env_init(argc, argv);
    xatexit(seashell_at_exit);
    xatexit(input_deinit);

    if (opts[OPT_INIT_CMD].found)
        shell_run(opts[OPT_INIT_CMD].val_str);

    if (opts[OPT_SCRIPT].found)
        exit(shell_run(opts[OPT_SCRIPT].val_str).val);

    if (script_file)
        exit(shell_run_file(script_file, false).val);

    while (true) {
        char *line;
        linc_string prompt = LINC_STRING_INIT;

        config_get_prompt(&prompt);

        env.input = true;

        if (!(line = input_get_line(prompt.cstr)))
            fatal("input_get_line: EOF/Error");

        env.input = false;

        shell_run(line);
        process_signals();

        free(line);
        linc_string_free(&prompt);
    }
}
