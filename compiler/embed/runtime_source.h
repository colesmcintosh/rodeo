#ifndef RODEO_COMPILER_RUNTIME_SOURCE_H
#define RODEO_COMPILER_RUNTIME_SOURCE_H

#include <stddef.h>

typedef struct {
    const unsigned char *data;
    size_t len;
} RdcRuntimeBytes;

typedef struct {
    RdcRuntimeBytes runtime_c, runtime_h;
} RdcRuntimeSource;

/* Defined by the generated translation unit. The bytes live for the
 * process lifetime and have no trailing terminator. */
extern const RdcRuntimeSource rdc_runtime_source;

#endif
