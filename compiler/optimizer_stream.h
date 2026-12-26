#ifndef RODEO_COMPILER_OPTIMIZER_STREAM_H
#define RODEO_COMPILER_OPTIMIZER_STREAM_H

#include "block.h"

#include <stdbool.h>

typedef struct {
    const RdcExpr *text; /* NULL if the expression is not a direct source */
    const RdcExpr *sep;  /* NULL for lines(), otherwise the split argument */
} RdcStreamSrc;

typedef enum {
    RDC_STREAM_MATERIALIZE, RDC_STREAM_ITERATE, RDC_STREAM_INDEXED
} RdcStreamUse;

typedef struct {
    struct RdcStreamName *names;
    size_t count;
} RdcStreamUses;

typedef struct {
    bool unbox;           /* local split storage is enabled */
    bool disallow_stream; /* this binding must survive for a snapshot epilogue */
} RdcStreamContext;

typedef struct {
    RdcStreamUse use;
    RdcStreamSrc src; /* empty when materializing normally */
} RdcStreamPlan;

/* For a direct for-loop source. All expression pointers borrow the AST. */
RdcStreamSrc rdc_stream_src(const RdcExpr *expr);

/* One error-free function body per summary. Keep the tree, tokens and source
 * alive. False means allocation failure and leaves out empty. */
bool rdc_stream_uses(const RdcBlock *body, RdcStreamUses *out);
void rdc_stream_uses_free(RdcStreamUses *uses);

/* Function-wide classification by spelling, before per-binding checks.
 * For emission use rdc_stream_binding, which also checks the initializer,
 * local storage availability and any uses outside the AST. */
RdcStreamUse rdc_stream_use(const RdcStreamUses *uses, RdcText name);
RdcStreamPlan rdc_stream_binding(const RdcStreamUses *uses, const RdcStmt *stmt,
                                 RdcStreamContext context);

#endif
