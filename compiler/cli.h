#ifndef RODEO_COMPILER_CLI_H
#define RODEO_COMPILER_CLI_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    RDC_CLI_HELP, RDC_CLI_VERSION, RDC_CLI_CORRAL, RDC_CLI_USAGE,
    RDC_CLI_RIDE, RDC_CLI_BRAND, RDC_CLI_WRANGLE, RDC_CLI_ROPE, RDC_CLI_SADDLE
} RdcCliAction;

typedef struct {
    RdcCliAction action;
    const char *path, *output;
    bool json;
    size_t argc;
    char **argv; /* ride arguments only, NULL-terminated, no argv[0] prefix */
    const char *message;
    int status; /* -1 dispatch, 0 message to stdout, 2 message to stderr */
    void *storage;
} RdcCli;

/* Pass Unix argv excluding the program name and the build version.
 * Returns true even for usage errors. False means allocation/size failure
 * and leaves out empty. All strings are owned until rdc_cli_free. */
bool rdc_cli_parse(size_t argc, const char *const *argv, const char *version, RdcCli *out);
void rdc_cli_free(RdcCli *out);

#endif
