#ifndef RODEO_INTERNAL_CACHE_H
#define RODEO_INTERNAL_CACHE_H

#include "../cache.h"
#include <sys/types.h>

/* The build locks live in the root, separate from publication locks in
 * the compiler scope. Hold the program lock while replacing its hint. */
int rdc_build_lock(int root, const RdcCacheKey *key);
int rdc_hint_read(int root, const RdcCacheKey *index, unsigned char *data, size_t capacity);
int rdc_hint_write(int root, const RdcCacheKey *index, const unsigned char *data, size_t len);
int rdc_copy_fd(int fd, const char *dest, mode_t mode);

#endif
