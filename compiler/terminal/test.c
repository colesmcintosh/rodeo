#define _POSIX_C_SOURCE 200809L
#include "terminal.h"

#include <assert.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

/* No evaluation. Check that dispatch runs with the terminal restored. */
static RdcReplStatus unavailable(const RdcRepl *r, RdcReplAction action, RdcText input) {
    (void)r;
    (void)action;
    (void)input;
    if (isatty(STDIN_FILENO)) {
        struct termios t;
        assert(tcgetattr(STDIN_FILENO, &t) == 0);
        assert((t.c_lflag & (ICANON | ECHO | ISIG)) == (ICANON | ECHO | ISIG));
    }
    return RDC_REPL_UNAVAILABLE;
}

int main(int argc, char **argv) {
    RdcRepl r = {.out = stdout, .err = stderr, .request = unavailable};
    if (argc == 2 && !strcmp(argv[1], "--json")) r.mode = RDC_REPL_JSON;
    return (int)rdc_repl_stdio(&r);
}
