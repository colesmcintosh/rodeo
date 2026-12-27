#ifndef RODEO_COMPILER_OPTIMIZER_INTERP_H
#define RODEO_COMPILER_OPTIMIZER_INTERP_H

#include "optimizer_uses.h"

typedef struct {
    RdcValueUses table;
} RdcInterpUses;

typedef struct {
    const RdcExpr **parts; /* borrowed expressions in append order, excluding destination */
    size_t count;
} RdcAppend;

/* One summary per error-free function body. Keep source, tokens and tree
 * alive. Both builders return false on allocation failure with empty output. */
bool rdc_interp_uses(const RdcBlock *body, RdcInterpUses *out);
void rdc_interp_uses_free(RdcInterpUses *uses);
bool rdc_interp_only(const RdcInterpUses *uses, RdcText name);

/* Nonempty decoded text permits deferral in the emitter's local table.
 * Set retained when the snapshot epilogue reads this binding. */
RdcText rdc_interp_binding(const RdcInterpUses *uses, const RdcStmt *stmt, bool retained);

/* A zero count means ordinary assignment. Check native assignments first
 * during emission. For each part, use rdc_interp_text for a direct template
 * or resolve a bare identifier in the emitter's deferred bindings. */
bool rdc_self_append(const RdcStmt *stmt, RdcAppend *out);
void rdc_append_free(RdcAppend *append);
RdcText rdc_interp_text(const RdcExpr *expr);

#endif
