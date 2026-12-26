#include "types.h"
#include <string.h>

bool rdc_ty_is_result(const RdcTy *ty) {
    return ty && ty->kind == RDC_TY_RESULT;
}

const RdcTy *rdc_ty_result_inner(const RdcTy *ty) {
    return rdc_ty_is_result(ty) ? ty->as.inner : NULL;
}

bool rdc_ty_is_numeric(const RdcTy *ty) {
    return ty && (ty->kind == RDC_TY_I64 || ty->kind == RDC_TY_F64);
}

bool rdc_ty_is_comparable(const RdcTy *ty) {
    return ty && (rdc_ty_is_numeric(ty) || ty->kind == RDC_TY_BOOL ||
                  ty->kind == RDC_TY_STR || ty->kind == RDC_TY_DURATION ||
                  ty->kind == RDC_TY_UNKNOWN);
}

static bool valid_params(const RdcTy *ty) {
    return !ty->as.fn.count ||
           (ty->as.fn.params && ty->as.fn.count <= SIZE_MAX / sizeof(RdcTy));
}

bool rdc_ty_equal(const RdcTy *a, const RdcTy *b) {
    if (!a || !b || a->kind != b->kind) return false;
    switch (a->kind) {
    case RDC_TY_LIST:
    case RDC_TY_RESULT:
    case RDC_TY_HANDLE:
        return rdc_ty_equal(a->as.inner, b->as.inner);
    case RDC_TY_MAP:
        return rdc_ty_equal(a->as.map.key, b->as.map.key) &&
               rdc_ty_equal(a->as.map.value, b->as.map.value);
    case RDC_TY_STRUCT:
    case RDC_TY_ENUM: {
        RdcText x = a->as.name, y = b->as.name;
        return x.len == y.len && (!x.len ||
               (x.data && y.data && memcmp(x.data, y.data, x.len) == 0));
    }
    case RDC_TY_FN:
        if (a->as.fn.count != b->as.fn.count || !valid_params(a) || !valid_params(b))
            return false;
        for (size_t i = 0; i < a->as.fn.count; ++i) {
            if (!rdc_ty_equal(&a->as.fn.params[i], &b->as.fn.params[i])) return false;
        }
        return rdc_ty_equal(a->as.fn.ret, b->as.fn.ret);
    case RDC_TY_I64:
    case RDC_TY_F64:
    case RDC_TY_BOOL:
    case RDC_TY_STR:
    case RDC_TY_VOID:
    case RDC_TY_DURATION:
    case RDC_TY_ERROR:
    case RDC_TY_UNKNOWN:
        return true;
    }
    return false;
}

typedef struct {
    char *buf;
    size_t capacity, len;
} Display;

static bool append(Display *out, const char *bytes, size_t len) {
    if (!len) return true;
    if (!bytes || len >= out->capacity - out->len) return false;
    if (out->buf) memcpy(out->buf + out->len, bytes, len);
    out->len += len;
    return true;
}

static bool literal(Display *out, const char *text) {
    return append(out, text, strlen(text));
}

static bool display(Display *out, const RdcTy *ty) {
    if (!ty) return false;
    switch (ty->kind) {
    case RDC_TY_I64: return literal(out, "i64");
    case RDC_TY_F64: return literal(out, "f64");
    case RDC_TY_BOOL: return literal(out, "bool");
    case RDC_TY_STR: return literal(out, "str");
    case RDC_TY_VOID: return literal(out, "void");
    case RDC_TY_DURATION: return literal(out, "Duration");
    case RDC_TY_ERROR: return literal(out, "Error");
    case RDC_TY_UNKNOWN: return literal(out, "unknown");
    case RDC_TY_LIST:
        return literal(out, "[") && display(out, ty->as.inner) && literal(out, "]");
    case RDC_TY_MAP:
        return literal(out, "{") && display(out, ty->as.map.key) &&
               literal(out, ": ") && display(out, ty->as.map.value) && literal(out, "}");
    case RDC_TY_RESULT:
        return literal(out, "!") && display(out, ty->as.inner);
    case RDC_TY_STRUCT:
    case RDC_TY_ENUM:
        return append(out, ty->as.name.data, ty->as.name.len);
    case RDC_TY_HANDLE:
        if (!ty->as.inner || !literal(out, "task.Handle")) return false;
        return ty->as.inner->kind == RDC_TY_UNKNOWN ||
               (literal(out, "<") && display(out, ty->as.inner) && literal(out, ">"));
    case RDC_TY_FN:
        if (!valid_params(ty) || !literal(out, "fn(")) return false;
        for (size_t i = 0; i < ty->as.fn.count; ++i) {
            if (i && !literal(out, ", ")) return false;
            if (!display(out, &ty->as.fn.params[i])) return false;
        }
        return literal(out, ") -> ") && display(out, ty->as.fn.ret);
    }
    return false;
}

size_t rdc_ty_display(const RdcTy *ty, char *buf, size_t capacity) {
    if ((!buf && capacity) || (buf && !capacity)) return SIZE_MAX;
    Display out = {buf, buf ? capacity : SIZE_MAX, 0};
    if (!display(&out, ty)) return SIZE_MAX;
    if (buf) buf[out.len] = '\0';
    return out.len;
}
