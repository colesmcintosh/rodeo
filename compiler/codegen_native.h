#ifndef RODEO_COMPILER_CODEGEN_NATIVE_H
#define RODEO_COMPILER_CODEGEN_NATIVE_H

#include "codegen.h"
#include "optimizer_native.h"

typedef struct {
    /* Lookup must reflect the current scope, including boxed shadows. */
    const RdcNativeContext *scope;
    /* Supply the emitter's existing finite f64 literal writer. It appends
     * only the C literal to the given buffer. NULL declines float literals. */
    RdcEmitStatus (*floating)(RdcCode *out, double number);
} RdcScalarContext;

/* Append an unboxed scalar expression and its prerequisite statements.
 * Pass checked syntax and distinct buffers as for rdc_emit_boxed. A NULL
 * context allows integer and Boolean literals but no local or float lookup.
 * On failure kind is NONE, both outputs and the counter are restored, and
 * storage may have moved. Only UNSUPPORTED calls for fallback. In particular
 * the caller must keep && and || lazy, including any RHS statements. */
RdcEmitStatus rdc_emit_native_scalar(RdcEmitter *g, const RdcScalarContext *ctx,
                                     const RdcExpr *expr, RdcCode *value,
                                     RdcNativeKind *kind);

#endif
