#include "optimizer_native.h"

#include <stdlib.h>
#include <string.h>

static bool ident(const RdcToken *t) {
    return t && t->kind == RDC_IDENT && t->as.text.data && t->as.text.len;
}

static bool matches(const RdcToken *t, const char *name) {
    return ident(t) && t->as.text.len == strlen(name) &&
           !memcmp(t->as.text.data, name, t->as.text.len);
}

static bool named(const RdcType *type, const char *name) {
    return type && type->kind == RDC_TYPE_NAMED && !type->member &&
           matches(type->range.first, name);
}

RdcNativeKind rdc_native_of(const RdcType *type) {
    if (named(type, "i64")) return RDC_NATIVE_I64;
    if (named(type, "f64")) return RDC_NATIVE_F64;
    if (named(type, "bool")) return RDC_NATIVE_BOOL;
    return RDC_NATIVE_NONE;
}

bool rdc_is_result_type(const RdcType *type) {
    return type && type->kind == RDC_TYPE_RESULT;
}

bool rdc_returns_voidish(const RdcType *type) {
    /* Only the implicit fallthrough rule looks through Result wrappers. */
    while (rdc_is_result_type(type)) type = type->children;
    return named(type, "void");
}

bool rdc_is_i64_list(const RdcType *type) {
    return type && type->kind == RDC_TYPE_LIST && rdc_native_of(type->children) == RDC_NATIVE_I64;
}

bool rdc_is_str_list(const RdcType *type) {
    return type && type->kind == RDC_TYPE_LIST && named(type->children, "str");
}

const char *rdc_native_c_type(RdcNativeKind kind) {
    switch (kind) {
        case RDC_NATIVE_I64: return "int64_t";
        case RDC_NATIVE_F64: return "double";
        case RDC_NATIVE_BOOL: return "int";
        default: return NULL;
    }
}

const char *rdc_native_field(RdcNativeKind kind) {
    switch (kind) {
        case RDC_NATIVE_I64: return "as.i";
        case RDC_NATIVE_F64: return "as.f";
        case RDC_NATIVE_BOOL: return "as.b";
        default: return NULL;
    }
}

RdcNativeStatus rdc_native_signature(const RdcItem *fn, RdcNativeSig *out) {
    *out = (RdcNativeSig){0};
    if (!fn || fn->kind != RDC_ITEM_FN || !ident(fn->name) || !fn->as.function.ret)
        return RDC_NATIVE_INVALID_FUNCTION;
    const RdcField *params = fn->as.function.params;
    const RdcType *ret = fn->as.function.ret;
    size_t count = 0;
    for (const RdcField *p = params; p; p = p->next) {
        if (!p->type || !ident(p->name)) return RDC_NATIVE_INVALID_FUNCTION;
        if (count == SIZE_MAX / sizeof *out->params) return RDC_NATIVE_NO_MEMORY;
        count++;
    }
    if (count) {
        out->params = malloc(count * sizeof *out->params);
        if (!out->params) return RDC_NATIVE_NO_MEMORY;
    }
    bool all_native = true;
    for (const RdcField *p = params; p; p = p->next) {
        RdcNativeKind kind = rdc_native_of(p->type);
        out->params[out->count++] = kind;
        if (kind == RDC_NATIVE_NONE) all_native = false;
    }
    out->ret_void = rdc_returns_voidish(ret);
    out->ret_result = rdc_is_result_type(ret);
    out->ret_native = rdc_native_of(ret);
    out->native_abi = !matches(fn->name, "main") && all_native && !out->ret_result &&
                      (out->ret_void || out->ret_native != RDC_NATIVE_NONE);
    return RDC_NATIVE_OK;
}

void rdc_native_sig_free(RdcNativeSig *sig) {
    free(sig->params);
    *sig = (RdcNativeSig){0};
}

const char *rdc_native_impl_type(const RdcNativeSig *sig) {
    if (!sig->native_abi) return "RdVal";
    return sig->ret_void ? "void" : rdc_native_c_type(sig->ret_native);
}

RdcNativeKind rdc_native_local(const RdcNativeContext *ctx, const RdcType *type) {
    return ctx && ctx->unbox ? rdc_native_of(type) : RDC_NATIVE_NONE;
}

static const RdcToken *grouped_atom(const RdcExpr *e) {
    while (e && e->kind == RDC_EXPR_GROUP) e = e->as.inner;
    return e && e->kind == RDC_EXPR_ATOM ? e->range.first : NULL;
}

RdcNativeKind rdc_native_peek(const RdcNativeContext *ctx, const RdcExpr *expr) {
    const RdcToken *t = grouped_atom(expr);
    if (!t) return RDC_NATIVE_NONE;
    switch (t->kind) {
        case RDC_INT: return RDC_NATIVE_I64;
        case RDC_FLOAT: return RDC_NATIVE_F64;
        case RDC_TRUE: case RDC_FALSE: return RDC_NATIVE_BOOL;
        case RDC_IDENT:
            return ctx && ctx->native ? ctx->native(ctx->data, t->as.text) : RDC_NATIVE_NONE;
        default: return RDC_NATIVE_NONE;
    }
}

bool rdc_expr_is_i64_list(const RdcNativeContext *ctx, const RdcExpr *expr) {
    const RdcToken *t = grouped_atom(expr);
    return ident(t) && ctx && ctx->local_type &&
           rdc_is_i64_list(ctx->local_type(ctx->data, t->as.text));
}

bool rdc_native_i64_items(const RdcNativeContext *ctx, const RdcExpr *list) {
    if (!list || list->kind != RDC_EXPR_LIST || !list->as.sequence.args) return false;
    for (const RdcArg *a = list->as.sequence.args; a; a = a->next)
        if (rdc_native_peek(ctx, a->value) != RDC_NATIVE_I64) return false;
    return true;
}
