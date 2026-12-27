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
    /* Optional hooks into the enclosing emitter. A signature must live
     * through the entire walk, including further lookups. Return NULL for
     * non-user calls or when the generated rd_impl_ name is shadowed. */
    void *data;
    const RdcNativeSig *(*function)(void *data, RdcText name);
    /* Resolve a field of a known local struct or nested struct field.
     * Return NONE for unknown layouts and non-scalar fields. */
    RdcNativeKind (*field)(void *data, const RdcExpr *base, RdcText member, size_t *offset);
    /* Append an RdVal expression and any prerequisite statements. Used for
     * struct bases and explicit fallback. Must not retry the same expression
     * through rdc_emit_scalar_or_boxed. Context state is caller-owned. */
    RdcEmitStatus (*boxed)(void *data, RdcEmitter *g, const RdcExpr *expr, RdcCode *out);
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

/* At a site that accepts either representation, retry UNSUPPORTED with
 * ctx->boxed. A successful boxed value has kind NONE. The caller chooses
 * whether to extract a field based on the checked type. Never strip Result
 * tags. Strict native calls require native arguments throughout. */
RdcEmitStatus rdc_emit_scalar_or_boxed(RdcEmitter *g, const RdcScalarContext *ctx,
                                      const RdcExpr *expr, RdcCode *value,
                                      RdcNativeKind *kind);

#endif
