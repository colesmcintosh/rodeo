#ifndef RODEO_COMPILER_CACHE_H
#define RODEO_COMPILER_CACHE_H

#include "cache_key.h"

/* Open or create one private cache directory under a trusted parent.
 * The caller selects the parent (including trusted RODEO_CACHE overrides).
 * Pass the resulting directory fd to the operations below. */
int rdc_cache_open_at(int parent, const char *leaf);

/* Return a validated, read-only descriptor at offset zero. Close it after
 * use. On failure return -1 with errno. ENOENT means absent or stale.
 * Unsafe paths and I/O errors are fatal, never hits. Do not reopen by name.
 * Integrity checks detect corruption, not forgery by the cache owner. */
int rdc_cache_lookup(int root, const RdcCacheKey *key);

/* Publish a trusted, complete compiler output, or reuse a valid winner.
 * source is a stable regular file descriptor, borrowed without seeking.
 * Returns a descriptor as above. Cooperating processes serialize per key.
 * POSIX record locks are per process, so serialize same-key publishers
 * within one process. Rename provides atomic visibility, not power-loss
 * durability of the directory entry. */
int rdc_cache_publish(int root, const RdcCacheKey *key, int source);

#endif
