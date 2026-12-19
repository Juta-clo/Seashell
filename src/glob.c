#include <glob.h>

#include "glob.h"
#include "linc/xsys.h"
#include "utils.h"
#include "state.h" // IWYU pragma: keep

void glob_sys(const char *pattern, da_charp *matches) {
    assert(pattern && matches);

    *matches = (da_charp){0};

    glob_t pglob;

    int rv = glob(pattern, 0, nullptr, &pglob);

    if (rv != 0) {
        globfree(&pglob);
        return;
    }

    for (size_t i = 0; i < pglob.gl_pathc; ++i)
        *linc_array_push(matches) = xstrdup(pglob.gl_pathv[i]);

    globfree(&pglob);
}
