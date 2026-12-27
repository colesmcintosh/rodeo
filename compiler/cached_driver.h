#ifndef RODEO_COMPILER_CACHED_DRIVER_H
#define RODEO_COMPILER_CACHED_DRIVER_H

#include "cache.h"
#include "driver.h"

typedef struct {
    const char *emitted_c; /* NUL-terminated C, including the entry point */
    RdcCacheBytes source, extra; /* original input and optional REPL epilogue */
    RdcCacheBytes runtime_c, runtime_h, version;
} RdcCachedInput;

/* root is a private directory descriptor from rdc_cache_open_at. Borrow
 * all inputs for this call. Keep the toolchain and environment stable.
 * NULL output requests a program hit or build. Close the returned read-only
 * fd after use. A trusted explicit destination always relinks, atomically
 * replaces output on success and leaves *executable at -1. */
RdcDriverResult rdc_compile_cached(int root, const RdcCachedInput *input,
                                   const char *output, int *executable);

/* Run a returned descriptor with caller-supplied argv (including argv[0]
 * and final NULL). Inherit stdio. RUN carries a nonzero exit code or
 * negative signal. The caller retains the descriptor. */
RdcDriverResult rdc_run_cached(int executable, char *const argv[]);

#endif
