#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1 /* Expose mkdtemp alongside the POSIX declarations. */
#endif
#define _POSIX_C_SOURCE 200809L
#include "driver.h"

#include <errno.h>
#include <limits.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

static RdcDriverResult invoke(char *const argv[], RdcDriverStatus stage) {
    pid_t pid;
    int err = posix_spawnp(&pid, argv[0], NULL, NULL, argv, environ);
    if (err) return (RdcDriverResult){RDC_DRIVER_INVOKE, err};

    int status;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return (RdcDriverResult){RDC_DRIVER_IO, errno};
    }
    if (WIFSIGNALED(status)) return (RdcDriverResult){stage, -WTERMSIG(status)};
    int code = WEXITSTATUS(status);
    return (RdcDriverResult){code ? stage : RDC_DRIVER_OK, code};
}

static int write_source(const char *path, const char *source) {
    FILE *file = fopen(path, "w");
    if (!file) return errno;
    int err = fputs(source, file) == EOF ? errno : 0;
    if (fclose(file) && !err) err = errno;
    return err;
}

static RdcDriverResult build(char *cc, int http, char *runtime, char *include,
                             char *object, char *program, char *binary) {
    if (http) {
        /* Empty translation unit, without consuming the caller's stdin. */
        char *probe[] = {cc, "-fsyntax-only", "-x", "c", "-include", "curl/curl.h",
                         "/dev/null", NULL};
        RdcDriverResult result = invoke(probe, RDC_DRIVER_CURL);
        if (result.status != RDC_DRIVER_OK) return result;
    }

    /* The shared runtime supplies RD_VERSION for its HTTP User-Agent. */
    char *compile[] = {cc, "-O3", "-std=c11", "-c", runtime, "-o", object,
                       "-I", include, "-pthread", http ? "-DRD_WITH_CURL" : NULL, NULL};
    RdcDriverResult result = invoke(compile, RDC_DRIVER_RUNTIME);
    if (result.status != RDC_DRIVER_OK) return result;

    char *link[] = {cc, "-O3", "-std=c11", "-o", binary, program, object,
                    "-I", include, "-pthread", http ? "-lcurl" : NULL, NULL};
    return invoke(link, RDC_DRIVER_LINK);
}

RdcDriverResult rdc_compile_c(const char *source, const char *runtime_dir, const char *output) {
    if (!source || !runtime_dir || !*runtime_dir || !output || !*output)
        return (RdcDriverResult){RDC_DRIVER_IO, EINVAL};

    char *cc = getenv("CC");
    if (!cc) cc = "cc";
    const char *slash = strrchr(output, '/');
    size_t parent = slash ? (size_t)(slash + 1 - output) : 0;
    if (!output[parent]) return (RdcDriverResult){RDC_DRIVER_IO, EINVAL};

    /* Prefix relative paths so neither options nor @response files can
     * be injected. Stage beside the destination for a same-filesystem rename. */
    char include[PATH_MAX], work[PATH_MAX];
    if (parent >= sizeof work) return (RdcDriverResult){RDC_DRIVER_IO, ENAMETOOLONG};
    int n = snprintf(work, sizeof work, "%s%.*s.rdc-XXXXXX",
                     *output == '/' ? "" : "./", (int)parent, output);
    int m = snprintf(include, sizeof include, "%s%s",
                     *runtime_dir == '/' ? "" : "./", runtime_dir);
    if (n < 0 || n >= PATH_MAX || m < 0 || m >= PATH_MAX)
        return (RdcDriverResult){RDC_DRIVER_IO, ENAMETOOLONG};

    char runtime[PATH_MAX + sizeof "/rodeo_rt.c"], object[PATH_MAX + sizeof "/rodeo_rt.o"];
    char program[PATH_MAX + sizeof "/out.c"], binary[PATH_MAX + sizeof "/a.out"];
    if (!mkdtemp(work)) return (RdcDriverResult){RDC_DRIVER_IO, errno};
    snprintf(runtime, sizeof runtime, "%s/rodeo_rt.c", include);
    snprintf(object, sizeof object, "%s/rodeo_rt.o", work);
    snprintf(program, sizeof program, "%s/out.c", work);
    snprintf(binary, sizeof binary, "%s/a.out", work);

    int err = write_source(program, source);
    RdcDriverResult result = {RDC_DRIVER_IO, err};
    if (!err) {
        result = build(cc, strstr(source, "rd_http_") != NULL, runtime, include,
                       object, program, binary);
        if (result.status == RDC_DRIVER_OK && rename(binary, output) < 0)
            result = (RdcDriverResult){RDC_DRIVER_IO, errno};
    }
    unlink(binary);
    unlink(program);
    unlink(object);
    rmdir(work);
    return result;
}
