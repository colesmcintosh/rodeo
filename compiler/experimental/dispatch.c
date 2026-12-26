#include "dispatch.h"
#include "../cli.h"

static int unavailable(FILE *err, const char *name) {
    fprintf(err, "error: `rodeo %s` is unavailable in the experimental C CLI\n", name);
    return RDC_CLI_UNAVAILABLE;
}

static int dispatch(const RdcCli *cli, RdcCliIO io, const RdcCliBackends *b) {
    switch (cli->action) {
    case RDC_CLI_HELP:
    case RDC_CLI_VERSION:
    case RDC_CLI_CORRAL:
    case RDC_CLI_USAGE:
        fputs(cli->message, cli->status == 0 ? io.out : io.err);
        return cli->status;
    case RDC_CLI_RIDE:
        if (!b->ride) return unavailable(io.err, "ride");
        return b->ride(io, cli->path, cli->argc, cli->argv);
    case RDC_CLI_BRAND:
        if (!b->brand) return unavailable(io.err, "brand");
        return b->brand(io, cli->path, cli->output);
    case RDC_CLI_WRANGLE:
        if (!b->wrangle) return unavailable(io.err, "wrangle");
        return b->wrangle(io, cli->path);
    case RDC_CLI_ROPE:
        if (!b->rope) return unavailable(io.err, "rope");
        return b->rope(io, cli->path, cli->json);
    case RDC_CLI_SADDLE:
        if (!b->saddle) return unavailable(io.err, "saddle");
        return b->saddle(io, cli->json);
    }
    return 1;
}

int rdc_cli_run(size_t argc, const char *const *argv, const char *version,
                RdcCliIO io, const RdcCliBackends *backends) {
    RdcCli cli;
    int status;
    if (!rdc_cli_parse(argc, argv, version, &cli)) {
        fputs("error: out of memory parsing command line\n", io.err);
        status = 1;
    } else {
        status = dispatch(&cli, io, backends);
        rdc_cli_free(&cli);
    }

    /* Catch buffered failures too. Rust's print! panics on a failed write.
     * Keep its exit code without replicating the Rust panic report. */
    if (fflush(io.out) == EOF || ferror(io.out)) {
        fputs("error: failed printing to stdout\n", io.err);
        status = 101;
    }
    if ((fflush(io.err) == EOF || ferror(io.err)) && status == 0) return 1;
    return status >= 0 && status <= 255 ? status : 1;
}
