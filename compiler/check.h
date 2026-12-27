#ifndef RODEO_COMPILER_CHECK_H
#define RODEO_COMPILER_CHECK_H

#include "builtins.h"
#include "diagnostic.h"
#include "program.h"
#include "scopes.h"

typedef struct {
    RdcTy ty;
    const RdcBuiltinField *fields;
    size_t field_count;
} RdcCheckedStruct;

typedef struct {
    RdcText name;
    const RdcBuiltinField *payload;
    size_t payload_count;
} RdcCheckedVariant;

typedef struct {
    RdcTy ty;
    const RdcCheckedVariant *variants;
    size_t variant_count;
} RdcCheckedEnum;

/* Start with {.file = ...}. Keep file alive until rdc_checker_free.
 * Collect globals from a program, then use scopes for locals. Standalone
 * expression clients may still supply functions, named_types and variants
 * as root scopes instead (unknown marks an unimplemented payload constructor).
 * Manually supplied names and types follow scopes.h. */
typedef struct {
    RdcText file;
    RdcScopes scopes, variants, functions, named_types;
    RdcCheckedStruct *structs;
    RdcCheckedEnum *enums;
    size_t struct_count, enum_count;
    const RdcTy *current_ret; /* Borrowed enclosing return type. NULL means void. */
    RdcDiagnostics diagnostics;
    size_t capacity;
    struct RdcCheckStorage *storage;
    struct RdcCheckType *types;
} RdcChecker;

typedef enum {
    RDC_CHECK_OK, RDC_CHECK_UNIMPLEMENTED, RDC_CHECK_NO_MEMORY
} RdcCheckStatus;

/* Collect only declarations from a syntactically valid program. OK replaces
 * all previous checker state except file, including on semantic errors.
 * Read collected globals from functions, structs and enums. Names, types
 * and fields survive parser and source cleanup. Treat them as immutable
 * until the next successful collection or rdc_checker_free.
 * Failure (including recovered syntax) leaves the previous state intact. */
RdcCheckStatus rdc_checker_collect(RdcChecker *checker, const RdcParsedProgram *program);

/* Check a parsed expression. OK includes semantic errors, in traversal
 * order, without deduplication. The checker owns synthesized type nodes
 * until the next successful collection or rdc_checker_free. Results may
 * also borrow declared and expected type graphs. Keep those immutable
 * and alive while using the result.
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

/* Frees declarations, scopes, inferred types and diagnostics. */
void rdc_checker_free(RdcChecker *checker);

#endif
