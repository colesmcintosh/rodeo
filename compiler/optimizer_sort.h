#ifndef RODEO_COMPILER_OPTIMIZER_SORT_H
#define RODEO_COMPILER_OPTIMIZER_SORT_H

#include "program.h"

#include <stdbool.h>

typedef struct {
    RdcText name; /* borrows the function name while the source is alive */
    bool cacheable;
} RdcSortKey;

typedef struct {
    bool shadowed;
} RdcSortContext;

/* Collect once per function in a checked program. False indicates allocation
 * failure while parsing interpolation and leaves out empty. An ineligible
 * callback succeeds with cacheable false. No result needs freeing. */
bool rdc_sort_key(const RdcItem *fn, RdcSortKey *out);

/* Reset at each caller function. Report bindings in emission order before
 * their initializers, loop iterators or match arm bodies. Never restore the
 * context on leaving a nested block. */
RdcSortContext rdc_sort_begin(const RdcItem *caller);
void rdc_sort_bind(RdcSortContext *context, const RdcToken *name);
void rdc_sort_bind_payloads(RdcSortContext *context, const RdcPayload *bindings);

/* For a resolved sort_by method pass its first argument expression and the
 * corresponding function summary. Missing arguments or keys fall back. */
bool rdc_sort_use_cached(const RdcSortContext *context, const RdcExpr *callback,
                         const RdcSortKey *key);

#endif
