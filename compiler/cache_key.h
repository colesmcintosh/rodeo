#ifndef RODEO_COMPILER_CACHE_KEY_H
#define RODEO_COMPILER_CACHE_KEY_H

#include <stdbool.h>
#include <stddef.h>

/* Borrowed for the call. Empty fields may have NULL data. Embedded NULs
 * count, and no terminator is needed. */
typedef struct {
    const void *data;
    size_t len;
} RdcCacheBytes;

/* One entry per argument in order, including defines, target options and
 * libraries. Exclude temporary input/output names and staging directories. */
typedef struct {
    const RdcCacheBytes *items;
    size_t count;
} RdcCacheFlags;

typedef struct {
    RdcCacheBytes runtime_c, runtime_h; /* exact shared runtime contents */
    RdcCacheBytes version;              /* Rodeo build version */
    RdcCacheBytes cc;                   /* effective CC, including the "cc" default */
    RdcCacheBytes cc_stdout, cc_stderr; /* toolchain identity from CC --version */
    bool http;                          /* effective RD_WITH_CURL mode */
    RdcCacheFlags runtime_flags;
} RdcCacheBuild;

typedef struct {
    RdcCacheBytes source, emitted_c, extra; /* extra is the REPL epilogue or empty */
    RdcCacheFlags link_flags;              /* program compilation and linking */
} RdcCacheProgram;

typedef struct {
    char text[sizeof "c1-obj-" + 64];
} RdcCacheKey;

/* NULL program selects the runtime object. A program key includes the entire
 * build identity. The caller supplies consistent inputs, including the same
 * toolchain identity on warm hits. This function never probes the compiler.
 * Returns false for invalid spans or length overflow, clearing out->text.
 * A key names a candidate only. Directory trust, symlink checks, locking and
 * atomic publication belong to the future filesystem layer. */
bool rdc_cache_key(const RdcCacheBuild *build, const RdcCacheProgram *program,
                   RdcCacheKey *out);

#endif
