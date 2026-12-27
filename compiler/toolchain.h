#ifndef RODEO_COMPILER_TOOLCHAIN_H
#define RODEO_COMPILER_TOOLCHAIN_H

#include "cache_key.h"

#define RDC_TOOLCHAIN_LIMIT 4096
#define RDC_TOOLCHAIN_MAX (200 + 2 * RDC_TOOLCHAIN_LIMIT)

typedef enum {
    RDC_TC_CURRENT, RDC_TC_OFFLINE, RDC_TC_CHANGED, RDC_TC_INVALID, RDC_TC_ERROR
} RdcToolchainStatus;

/* Cold builds only. Resolve CC (default cc) and capture both --version
 * streams. Returns 0 or -1 with errno and zero length. Never persist an
 * unsuccessful probe. Keep CC, PATH and the working directory stable. */
int rdc_toolchain_probe(unsigned char record[RDC_TOOLCHAIN_MAX], size_t *len);

/* Does not launch CC. Supply a record from trusted private storage. Its
 * checksum detects corruption, not forgery. On CURRENT or OFFLINE, the
 * three cc fields borrow the environment and record. Scope both c1 key
 * types under the returned 64-hex compiler fingerprint directory.
 *
 * OFFLINE permits only an independently validated warm program hit for
 * the same CC. Never use it to compile, link or accept an object. CHANGED
 * and INVALID require a cold probe. ERROR reports errno. No result here
 * authenticates an artifact or provides a path to execute. */
RdcToolchainStatus rdc_toolchain_restore(const unsigned char *record, size_t len,
                                         RdcCacheBuild *build, char scope[65]);

#endif
