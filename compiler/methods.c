#include "methods.h"
#include <string.h>

static const RdcTy i64 = {.kind = RDC_TY_I64};
static const RdcTy f64 = {.kind = RDC_TY_F64};
static const RdcTy str = {.kind = RDC_TY_STR};
static const RdcTy boolean = {.kind = RDC_TY_BOOL};
static const RdcTy unit = {.kind = RDC_TY_VOID};

static bool named(RdcText name, const char *literal) {
    return name.data && name.len == strlen(literal) &&
           memcmp(name.data, literal, name.len) == 0;
}

static RdcMethodSig nullary(RdcTy ret) {
    return (RdcMethodSig){.ret = ret};
}

static RdcMethodSig unary(RdcTy param, RdcTy ret) {
    return (RdcMethodSig){.params = {param}, .count = 1, .ret = ret};
}

static RdcMethodSig binary(RdcTy a, RdcTy b, RdcTy ret) {
    return (RdcMethodSig){.params = {a, b}, .count = 2, .ret = ret};
}

bool rdc_method_sig(const RdcTy *recv, RdcText name, RdcMethodSig *out) {
    if (!recv || !out) return false;
    switch (recv->kind) {
    case RDC_TY_LIST: {
        const RdcTy *elem = recv->as.inner;
        if (!elem) return false;
        if (named(name, "len")) *out = nullary(i64);
        else if (named(name, "push")) *out = unary(*elem, unit);
        else if (named(name, "get"))
            *out = unary(i64, (RdcTy){RDC_TY_RESULT, .as.inner = elem});
        else if (named(name, "slice")) *out = binary(i64, i64, *recv);
        else if (named(name, "contains") && rdc_ty_is_comparable(elem))
            *out = unary(*elem, boolean);
        else if (named(name, "sort") && rdc_ty_is_comparable(elem))
            *out = nullary(unit);
        else if (named(name, "join") && elem->kind == RDC_TY_STR)
            *out = unary(str, str);
        else return false;
        return true;
    }
    case RDC_TY_MAP: {
        const RdcTy *key = recv->as.map.key, *value = recv->as.map.value;
        if (!key || !value) return false;
        if (named(name, "len")) *out = nullary(i64);
        else if (named(name, "get_or")) *out = binary(*key, *value, *value);
        else if (named(name, "has")) *out = unary(*key, boolean);
        else if (named(name, "keys"))
            *out = nullary((RdcTy){RDC_TY_LIST, .as.inner = key});
        else if (named(name, "set")) *out = binary(*key, *value, unit);
        else return false;
        return true;
    }
    case RDC_TY_STR: {
        const RdcTy strings = {RDC_TY_LIST, .as.inner = &str};
        if (named(name, "len")) *out = nullary(i64);
        else if (named(name, "lines")) *out = nullary(strings);
        else if (named(name, "split")) *out = unary(str, strings);
        else if (named(name, "trim") || named(name, "lower") || named(name, "upper"))
            *out = nullary(str);
        else if (named(name, "contains") || named(name, "starts_with") ||
                 named(name, "ends_with"))
            *out = unary(str, boolean);
        else if (named(name, "replace")) *out = binary(str, str, str);
        else if (named(name, "slice")) *out = binary(i64, i64, str);
        else if (named(name, "to_i64"))
            *out = nullary((RdcTy){RDC_TY_RESULT, .as.inner = &i64});
        else if (named(name, "to_f64"))
            *out = nullary((RdcTy){RDC_TY_RESULT, .as.inner = &f64});
        else return false;
        return true;
    }
    case RDC_TY_F64:
    case RDC_TY_I64:
        if (!named(name, "fmt")) return false;
        *out = unary(i64, str);
        return true;
    default:
        return false;
    }
}
