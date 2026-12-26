#ifndef RODEO_COMPILER_FMT_FILE_H
#define RODEO_COMPILER_FMT_FILE_H

#include <stdio.h>

/* Backend for wrangle/fmt. Pass the UTF-8 path selected by the CLI and
 * the diagnostic stream (normally stderr). Returns 0 on success, 1 on
 * failure. Successful formatting always rewrites the file in place. */
int rdc_fmt_file(const char *path, FILE *errors);

#endif
