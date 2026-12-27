#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1 /* Expose mkdtemp alongside the POSIX declarations. */
#endif
#define _POSIX_C_SOURCE 200809L
#include "internal/driver.h"

#include <errno.h>
#include <limits.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

RdcDriverResult rdc_invoke(const char *file, char *const argv[], RdcDriverStatus stage) {
    pid_t pid;
    int err = posix_spawnp(&pid, file, NULL, NULL, argv, environ);
    if (err) return (RdcDriverResult){stage == RDC_DRIVER_RUN ? RDC_DRIVER_IO : RDC_DRIVER_INVOKE, err};

    int status;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return (RdcDriverResult){RDC_DRIVER_IO, errno};
    }
    if (WIFSIGNALED(status)) return (RdcDriverResult){stage, -WTERMSIG(status)};
    int code = WEXITSTATUS(status);
    return (RdcDriverResult){code ? stage : RDC_DRIVER_OK, code};
}

int rdc_write_file(const char *path, const void *data, size_t len) {
    FILE *file = fopen(path, "wx");
    if (!file) return errno;
    int err = len && fwrite(data, 1, len, file) != len ? errno : 0;
    if (fclose(file) && !err) err = errno;
    return err;
}

RdcDriverResult rdc_build_runtime(char *cc, int http, char *runtime, char *include, char *object) {
    if (http) {
        /* Empty translation unit, without consuming the caller's stdin. */
        char *probe[] = {cc, "-fsyntax-only", "-x", "c", "-include", "curl/curl.h",
                         "/dev/null", NULL};
        RdcDriverResult result = rdc_invoke(cc, probe, RDC_DRIVER_CURL);
        if (result.status != RDC_DRIVER_OK) return result;
    }

    /* The shared runtime supplies RD_VERSION for its HTTP User-Agent. */
    char *compile[] = {cc, RDC_OPT, RDC_STD, "-c", runtime, "-o", object,
                       "-I", include, RDC_THREADS, http ? RDC_WITH_CURL : NULL, NULL};
    return rdc_invoke(cc, compile, RDC_DRIVER_RUNTIME);
}

RdcDriverResult rdc_link(char *cc, int http, char *include, RdcWork *w) {
    char *link[] = {cc, RDC_OPT, RDC_STD, "-o", w->binary, w->program, w->object,
                    "-I", include, RDC_THREADS, http ? RDC_LINK_CURL : NULL, NULL};
    return rdc_invoke(cc, link, RDC_DRIVER_LINK);
}

int rdc_work_open(RdcWork *w, const char *output) {
    const char *base = output ? output : getenv("TMPDIR");
    if (!base || !*base) base = "/tmp";
    const char *slash = strrchr(base, '/');
    size_t parent = output ? (slash ? (size_t)(slash + 1 - base) : 0) : strlen(base);
    if (output && !base[parent]) return EINVAL;
    if (parent >= sizeof w->dir) return ENAMETOOLONG;
    /* Prefix relative paths to avoid options and @response files. */
    int n = snprintf(w->dir, sizeof w->dir, "%s%.*s%s.rdc-XXXXXX",
                     *base == '/' ? "" : "./", (int)parent, base, output ? "" : "/");
    if (n < 0 || n >= PATH_MAX) return ENAMETOOLONG;
    if (!mkdtemp(w->dir)) return errno;
    snprintf(w->runtime, sizeof w->runtime, "%s/rodeo_rt.c", w->dir);
    snprintf(w->header, sizeof w->header, "%s/rodeo_rt.h", w->dir);
    snprintf(w->object, sizeof w->object, "%s/rodeo_rt.o", w->dir);
    snprintf(w->program, sizeof w->program, "%s/out.c", w->dir);
    snprintf(w->binary, sizeof w->binary, "%s/a.out", w->dir);
    return 0;
}

void rdc_work_close(RdcWork *w) {
    unlink(w->binary);
    unlink(w->program);
    unlink(w->object);
    unlink(w->header);
    unlink(w->runtime);
    rmdir(w->dir);
}

RdcDriverResult rdc_compile_c(const char *source, const char *runtime_dir, const char *output) {
    if (!source || !runtime_dir || !*runtime_dir || !output || !*output)
        return (RdcDriverResult){RDC_DRIVER_IO, EINVAL};

    char *cc = getenv("CC");
    if (!cc) cc = "cc";
    char include[PATH_MAX], runtime[PATH_MAX + sizeof "/rodeo_rt.c"];
    int n = snprintf(include, sizeof include, "%s%s", *runtime_dir == '/' ? "" : "./", runtime_dir);
    if (n < 0 || n >= PATH_MAX) return (RdcDriverResult){RDC_DRIVER_IO, ENAMETOOLONG};
    snprintf(runtime, sizeof runtime, "%s/rodeo_rt.c", include);

    RdcWork w;
    int err = rdc_work_open(&w, output);
    if (err) return (RdcDriverResult){RDC_DRIVER_IO, err};
    err = rdc_write_file(w.program, source, strlen(source));
    int http = strstr(source, "rd_http_") != NULL;
    RdcDriverResult result = err ? (RdcDriverResult){RDC_DRIVER_IO, err}
                                 : rdc_build_runtime(cc, http, runtime, include, w.object);
    if (result.status == RDC_DRIVER_OK) result = rdc_link(cc, http, include, &w);
    if (result.status == RDC_DRIVER_OK && rename(w.binary, output) < 0)
        result = (RdcDriverResult){RDC_DRIVER_IO, errno};
    rdc_work_close(&w);
    return result;
}
