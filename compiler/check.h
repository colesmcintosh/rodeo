#ifndef RODEO_COMPILER_CHECK_H
#define RODEO_COMPILER_CHECK_H

#include "diagnostic.h"
#include "expr.h"
#include "scopes.h"

/* Start with {.file = ...}. Populate scopes with locals, variants with
 * nullary variants mapped to their enum type, and functions with collected
 * signatures (including builtins). The latter two use only the root scope.
 * Names and types follow scopes.h. Keep file alive until rdc_checker_free. */
typedef struct {
    RdcText file;
    RdcScopes scopes, variants, functions;
    RdcDiagnostics diagnostics;
    size_t capacity;
    struct RdcCheckText *storage;
} RdcChecker;

typedef enum {
    RDC_CHECK_OK, RDC_CHECK_UNIMPLEMENTED, RDC_CHECK_NO_MEMORY
} RdcCheckStatus;

/* Check a parsed expression. OK includes semantic errors, in traversal
 * order, without deduplication. The result borrows a declared or static type.
 * Unsupported nodes (including interpolation) and allocation failures leave
 * out NULL and roll back diagnostics from this call. */
RdcCheckStatus rdc_check_expr(RdcChecker *checker, const RdcExpr *expr, const RdcTy **out);

/* Like check.rs::expect_ty, use the caller's span and description (e.g.
 * "binding"). A mismatch appends E0301 and returns OK. */
RdcCheckStatus rdc_expect_ty(RdcChecker *checker, RdcSpan span, const RdcTy *expected,
                             const RdcTy *actual, RdcText what);

/* Frees all three scope tables and the diagnostic array and text. */
void rdc_checker_free(RdcChecker *checker);

#endif
