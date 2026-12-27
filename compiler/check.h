#ifndef RODEO_COMPILER_CHECK_H
#define RODEO_COMPILER_CHECK_H

#include "diagnostic.h"
#include "expr.h"
#include "scopes.h"

/* Start with {.file = ...}. Populate scopes with locals, variants with
 * nullary variants mapped to their enum type, and functions with collected
 * signatures (including builtins). Use an unknown type in variants to mark
 * payload constructors as unimplemented. Populate named_types with declared
 * struct and enum types (including builtin structs). These three tables
 * use only the root scope.
 * Names and types follow scopes.h. Keep file alive until rdc_checker_free. */
typedef struct {
    RdcText file;
    RdcScopes scopes, variants, functions, named_types;
    const RdcTy *current_ret; /* Borrowed enclosing return type. NULL means void. */
    RdcDiagnostics diagnostics;
    size_t capacity;
    struct RdcCheckText *storage;
    struct RdcCheckType *types;
} RdcChecker;

typedef enum {
    RDC_CHECK_OK, RDC_CHECK_UNIMPLEMENTED, RDC_CHECK_NO_MEMORY
} RdcCheckStatus;

/* Check a parsed expression. OK includes semantic errors, in traversal
 * order, without deduplication. The checker owns synthesized type nodes
 * until rdc_checker_free. Results may also borrow declared
 * and expected type graphs. Keep those immutable and alive while using the result.
 * Unported calls (task helpers, sort_by, payload constructors), standalone
 * fields, struct literals, interpolation and allocation failures leave
 * out NULL and roll back diagnostics from this call. */
RdcCheckStatus rdc_check_expr(RdcChecker *checker, const RdcExpr *expr, const RdcTy **out);

/* An optional hint for inference, not a request to report a mismatch.
 * rdc_check_expr is equivalent to passing NULL for expected. */
RdcCheckStatus rdc_check_expr_expected(RdcChecker *checker, const RdcExpr *expr,
                                       const RdcTy *expected, const RdcTy **out);

/* Like check.rs::expect_ty, use the caller's span and description (e.g.
 * "binding"). A mismatch appends E0301 and returns OK. */
RdcCheckStatus rdc_expect_ty(RdcChecker *checker, RdcSpan span, const RdcTy *expected,
                             const RdcTy *actual, RdcText what);

/* Frees the scope tables, inferred types and diagnostic array and text. */
void rdc_checker_free(RdcChecker *checker);

#endif
