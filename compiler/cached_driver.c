#define _POSIX_C_SOURCE 200809L
#include "cached_driver.h"
#include "internal/cache.h"
#include "internal/driver.h"
#include "toolchain.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define FLAG(s) {s, sizeof(s) - 1}
static const RdcCacheBytes runtime_flags[] = {
    FLAG(RDC_OPT), FLAG(RDC_STD), FLAG(RDC_THREADS), FLAG(RDC_WITH_CURL)
};
static const RdcCacheBytes link_flags[] = {
    FLAG(RDC_OPT), FLAG(RDC_STD), FLAG(RDC_THREADS), FLAG(RDC_LINK_CURL)
};

typedef struct {
    RdcCacheBuild build;
    RdcCacheProgram program;
    RdcCacheKey index, binary, object;
    unsigned char record[RDC_TOOLCHAIN_MAX];
    size_t len;
    char scope[65];
    int root, dir;
} Build;

static RdcDriverResult io(int err) {
    return (RdcDriverResult){RDC_DRIVER_IO, err};
}

static int key_error(void) {
    errno = EINVAL;
    return -1;
}

/* Only the hint index omits --version. It is never used as an artifact key. */
static int inputs(Build *b, const RdcCachedInput *in) {
    const char *cc = getenv("CC");
    if (!cc) cc = "cc";
    bool http = strstr(in->emitted_c, "rd_http_") != NULL;
    b->build = (RdcCacheBuild){
        .runtime_c = in->runtime_c, .runtime_h = in->runtime_h, .version = in->version,
        .cc = {cc, strlen(cc)}, .http = http, .runtime_flags = {runtime_flags, http ? 4 : 3}
    };
    b->program = (RdcCacheProgram){
        .source = in->source, .extra = in->extra,
        .emitted_c = {in->emitted_c, strlen(in->emitted_c)},
        .link_flags = {link_flags, http ? 4 : 3}
    };
    return rdc_cache_key(&b->build, &b->program, &b->index) ? 0 : key_error();
}

/* A missing compiler may serve only a previously verified program. A
 * miss always requires a new probe before any object is used. */
static int warm(Build *b, int *executable) {
    int n = rdc_hint_read(b->root, &b->index, b->record, sizeof b->record);
    if (n <= 0) return n;
    RdcToolchainStatus status = rdc_toolchain_restore(b->record, (size_t)n, &b->build, b->scope);
    if (status == RDC_TC_ERROR) return -1;
    if (status != RDC_TC_CURRENT && status != RDC_TC_OFFLINE) return 0;
    if (!rdc_cache_key(&b->build, &b->program, &b->binary)) return key_error();
    int dir = openat(b->root, b->scope, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dir < 0) return errno == ENOENT ? 0 : -1;
    *executable = rdc_cache_lookup(dir, &b->binary);
    int err = errno;
    close(dir);
    if (*executable >= 0) return 1;
    if (err == ENOENT) return 0;
    errno = err;
    return -1;
}

static int current(Build *b) {
    RdcToolchainStatus status = rdc_toolchain_restore(b->record, b->len, &b->build, b->scope);
    if (status == RDC_TC_CURRENT) return 0;
    if (status != RDC_TC_ERROR) errno = status == RDC_TC_OFFLINE ? ENOENT : EAGAIN;
    return -1;
}

static int open_output(const char *path, bool executable) {
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return -1;
    struct stat st;
    int err = 0;
    if (fstat(fd, &st) < 0) err = errno;
    else if (!S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_nlink != 1 ||
             st.st_uid != geteuid() || (executable && !(st.st_mode & S_IXUSR))) err = EINVAL;
    if (!err) return fd;
    close(fd);
    errno = err;
    return -1;
}

static RdcDriverResult compile_runtime(Build *b, RdcWork *w) {
    int err = rdc_write_file(w->runtime, b->build.runtime_c.data, b->build.runtime_c.len);
    if (err) return io(err);
    return rdc_build_runtime((char *)b->build.cc.data, b->build.http, w->runtime, w->dir, w->object);
}

/* Serialize builds as well as publication. Different programs sharing an
 * object need only wait for the runtime step, not each other's link. */
static RdcDriverResult runtime_locked(Build *b, RdcWork *w) {
    int fd = rdc_cache_lookup(b->dir, &b->object);
    if (fd < 0) {
        if (errno != ENOENT) return io(errno);
        RdcDriverResult result = compile_runtime(b, w);
        if (result.status != RDC_DRIVER_OK) return result;
        if (current(b) < 0) return io(errno);
        int src = open_output(w->object, false);
        if (src < 0) return io(errno);
        fd = rdc_cache_publish(b->dir, &b->object, src);
        int err = errno;
        close(src);
        if (fd < 0) return io(err);
        if (unlink(w->object) < 0) {
            err = errno;
            close(fd);
            return io(err);
        }
    }
    int err = rdc_copy_fd(fd, w->object, 0600) < 0 ? errno : 0;
    close(fd);
    return err ? io(err) : (RdcDriverResult){RDC_DRIVER_OK, 0};
}

static RdcDriverResult build(Build *b, RdcWork *w, const char *output, int *executable) {
    int err = rdc_write_file(w->header, b->build.runtime_h.data, b->build.runtime_h.len);
    if (!err) err = rdc_write_file(w->program, b->program.emitted_c.data, b->program.emitted_c.len);
    if (err) return io(err);

    RdcDriverResult result;
    if (b->dir < 0) {
        result = compile_runtime(b, w);
    } else {
        int lock = rdc_build_lock(b->root, &b->object);
        if (lock < 0) return io(errno);
        result = runtime_locked(b, w);
        close(lock);
    }
    if (result.status != RDC_DRIVER_OK) return result;

    result = rdc_link((char *)b->build.cc.data, b->build.http, w->dir, w);
    if (result.status != RDC_DRIVER_OK) return result;
    if (b->dir >= 0 && current(b) < 0) return io(errno);
    int src = open_output(w->binary, true);
    if (src < 0) return io(errno);
    if (output) {
        if (rename(w->binary, output) < 0) result = io(errno);
    } else if (b->dir >= 0) {
        *executable = rdc_cache_publish(b->dir, &b->binary, src);
        if (*executable < 0) result = io(errno);
    } else {
        *executable = src; /* Unlinked by workspace cleanup. */
        return result;
    }
    close(src);
    return result;
}

static RdcDriverResult fresh(Build *b, const char *output, int *executable) {
    RdcWork w;
    int err = rdc_work_open(&w, output);
    if (err) return io(err);
    RdcDriverResult result = build(b, &w, output, executable);
    rdc_work_close(&w);
    return result;
}

static RdcDriverResult cold_locked(Build *b, const char *output, int *executable) {
    if (current(b) < 0) return io(errno);
    if (!rdc_cache_key(&b->build, &b->program, &b->binary) ||
        !rdc_cache_key(&b->build, NULL, &b->object)) return io(EINVAL);
    b->dir = rdc_cache_open_at(b->root, b->scope);
    if (b->dir < 0) return io(errno);

    /* Another publisher may have finished while we probed or waited. */
    if (!output) {
        *executable = rdc_cache_lookup(b->dir, &b->binary);
        if (*executable < 0 && errno != ENOENT) return io(errno);
    }
    if (*executable < 0) {
        RdcDriverResult result = fresh(b, output, executable);
        if (result.status != RDC_DRIVER_OK) return result;
    }
    /* Advance the index only after the full artifact is visible. */
    if (!output && rdc_hint_write(b->root, &b->index, b->record, b->len) < 0) {
        int err = errno;
        close(*executable);
        *executable = -1;
        return io(err);
    }
    return (RdcDriverResult){RDC_DRIVER_OK, 0};
}

RdcDriverResult rdc_compile_cached(int root, const RdcCachedInput *in,
                                   const char *output, int *executable) {
    if (!executable) return io(EINVAL);
    *executable = -1;
    if (!in || !in->emitted_c || !in->runtime_c.len || !in->runtime_h.len ||
        !in->version.len || (output && !*output)) return io(EINVAL);

    Build b = {.root = root, .dir = -1};
    if (inputs(&b, in) < 0) return io(errno);
    if (!output) {
        int hit = warm(&b, executable);
        if (hit < 0) return io(errno);
        if (hit) return (RdcDriverResult){RDC_DRIVER_OK, 0};
    }
    if (rdc_toolchain_probe(b.record, &b.len) < 0) {
        /* A compiler can build valid C without supporting --version.
         * Never look up or publish artifacts with unidentified tools. */
        if (errno != ENOEXEC && errno != E2BIG)
            return (RdcDriverResult){RDC_DRIVER_INVOKE, errno};
        if (inputs(&b, in) < 0) return io(errno);
        return fresh(&b, output, executable);
    }
    int lock = rdc_build_lock(root, &b.index);
    if (lock < 0) return io(errno);
    RdcDriverResult result = cold_locked(&b, output, executable);
    if (b.dir >= 0) close(b.dir);
    close(lock);
    return result;
}

RdcDriverResult rdc_run_cached(int executable, char *const argv[]) {
    if (!argv || !argv[0]) return io(EINVAL);
    RdcWork w;
    int err = rdc_work_open(&w, NULL);
    if (err) return io(err);
    RdcDriverResult result = rdc_copy_fd(executable, w.binary, 0700) < 0
        ? io(errno) : rdc_invoke(w.binary, argv, RDC_DRIVER_RUN);
    rdc_work_close(&w);
    return result;
}
