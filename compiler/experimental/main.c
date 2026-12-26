#include "dispatch.h"

#include <signal.h>

#ifndef RDC_VERSION
#error "Define RDC_VERSION as the workspace version string"
#endif

int main(int argc, char **argv) {
#ifdef SIGPIPE
    /* Let stdio report a closed pipe as a write error. */
    if (signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
        fputs("error: could not ignore SIGPIPE\n", stderr);
        return 1;
    }
#endif
    const RdcCliBackends backends = {0};
    RdcCliIO io = {.out = stdout, .err = stderr};
    if (argc > 0) {
        --argc;
        ++argv;
    }
    return rdc_cli_run((size_t)argc, (const char *const *)argv, RDC_VERSION, io, &backends);
}
