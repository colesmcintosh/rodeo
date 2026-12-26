#ifndef RODEO_COMPILER_OPTIMIZER_NATIVE_H
#define RODEO_COMPILER_OPTIMIZER_NATIVE_H

#include "program.h"

#include <stdbool.h>

/* Classification of already checked syntax. NONE includes every Result. */
typedef enum {
    RDC_NATIVE_NONE, RDC_NATIVE_I64, RDC_NATIVE_F64, RDC_NATIVE_BOOL
} RdcNativeKind;

RdcNativeKind rdc_native_of(const RdcType *type);
bool rdc_is_result_type(const RdcType *type);
bool rdc_returns_voidish(const RdcType *type);
bool rdc_is_i64_list(const RdcType *type);
bool rdc_is_str_list(const RdcType *type);

/* Static strings for the three scalar kinds. Other kinds return NULL. */
const char *rdc_native_c_type(RdcNativeKind kind);
const char *rdc_native_field(RdcNativeKind kind);

typedef struct {
    RdcNativeKind *params; /* owned, in declaration order */
    size_t count;
    RdcNativeKind ret_native;
    bool ret_void, ret_result, native_abi;
} RdcNativeSig;

typedef enum {
    RDC_NATIVE_OK, RDC_NATIVE_INVALID_FUNCTION, RDC_NATIVE_NO_MEMORY
} RdcNativeStatus;

/* Failure leaves out empty. A boxed function can still have scalar parameters
 * and a scalar ret_native. Gate direct native calls on native_abi. */
RdcNativeStatus rdc_native_signature(const RdcItem *fn, RdcNativeSig *out);
void rdc_native_sig_free(RdcNativeSig *sig);
const char *rdc_native_impl_type(const RdcNativeSig *sig);

/* The emitter supplies its current native and declared local tables. A
 * missing lookup means no known bindings. Both callbacks borrow their data.
 * Set unbox false for programs with a snapshot epilogue. This gates new
 * local storage, independently of function ABI and native parameters. */
typedef struct {
    bool unbox;
    void *data;
    RdcNativeKind (*native)(void *data, RdcText name);
    const RdcType *(*local_type)(void *data, RdcText name);
} RdcNativeContext;

RdcNativeKind rdc_native_local(const RdcNativeContext *ctx, const RdcType *type);
RdcNativeKind rdc_native_peek(const RdcNativeContext *ctx, const RdcExpr *expr);
bool rdc_expr_is_i64_list(const RdcNativeContext *ctx, const RdcExpr *expr);
bool rdc_native_i64_items(const RdcNativeContext *ctx, const RdcExpr *list);

#endif
