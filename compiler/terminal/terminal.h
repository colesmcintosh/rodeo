#ifndef RODEO_COMPILER_TERMINAL_H
#define RODEO_COMPILER_TERMINAL_H

#include "../repl.h"

/* Single-threaded CLI only, before any buffered reads from stdin. Select
 * interactive input only on the foreground stdin/stdout terminal pair.
 * JSON and redirected streams always use the ordinary stream loop. */
RdcReplStatus rdc_repl_stdio(const RdcRepl *session);

#endif
