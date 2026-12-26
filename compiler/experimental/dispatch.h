#ifndef RODEO_EXPERIMENTAL_DISPATCH_H
#define RODEO_EXPERIMENTAL_DISPATCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

enum { RDC_CLI_UNAVAILABLE = 69 };

typedef struct {
    FILE *out, *err;
    void *context;
} RdcCliIO;

/* Synchronous callbacks borrow their arguments until return. Write command
 * output to io.out/io.err and return the process status (0..255). NULL slots
 * report RDC_CLI_UNAVAILABLE. ride receives only the forwarded program args,
 * terminated by NULL, with no program name. */
typedef struct {
    int (*ride)(RdcCliIO io, const char *path, size_t argc, char *const *argv);
    int (*brand)(RdcCliIO io, const char *path, const char *output);
    int (*wrangle)(RdcCliIO io, const char *path);
    int (*rope)(RdcCliIO io, const char *path, bool json);
    int (*saddle)(RdcCliIO io, bool json);
} RdcCliBackends;

/* Exclude the program name. Both streams must be open for output and
 * remain caller-owned. Pass a zeroed table for terminal messages only. */
int rdc_cli_run(size_t argc, const char *const *argv, const char *version,
                RdcCliIO io, const RdcCliBackends *backends);

#endif
