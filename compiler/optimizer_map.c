#include "optimizer_map.h"

#include <string.h>

static bool named(const RdcToken *t, const char *name) {
    return t && t->kind == RDC_IDENT && t->as.text.len == strlen(name) &&
           !memcmp(t->as.text.data, name, t->as.text.len);
}

static bool same_binding(const RdcExpr *a, const RdcExpr *b) {
    if (!a || !b || a->kind != RDC_EXPR_ATOM || b->kind != RDC_EXPR_ATOM) return false;
    const RdcToken *x = a->range.first, *y = b->range.first;
    return x && y && x->kind == RDC_IDENT && y->kind == RDC_IDENT &&
           x->as.text.len == y->as.text.len &&
           !memcmp(x->as.text.data, y->as.text.data, x->as.text.len);
}

static const RdcArg *method_pair(const RdcExpr *call, const char *method) {
    if (!call || call->kind != RDC_EXPR_CALL) return NULL;
    const RdcExpr *callee = call->as.sequence.base;
    const RdcArg *args = call->as.sequence.args;
    if (!callee || callee->kind != RDC_EXPR_FIELD || !named(callee->range.last, method) ||
        !args || !args->value || !args->next || !args->next->value || args->next->next)
        return NULL;
    return args;
}

static bool inert(const RdcExpr *e) {
    if (!e || e->kind != RDC_EXPR_ATOM || !e->range.first) return false;
    switch (e->range.first->kind) {
        case RDC_IDENT: case RDC_INT: case RDC_FLOAT: case RDC_TRUE: case RDC_FALSE:
            return true;
        default: return false;
    }
}

bool rdc_map_update(const RdcExpr *call, bool helper_shadowed, RdcMapUpdate *out) {
    *out = (RdcMapUpdate){0};
    if (helper_shadowed) return false;
    const RdcArg *set = method_pair(call, "set");
    if (!set) return false;
    const RdcExpr *value = set->next->value;
    if (value->kind != RDC_EXPR_BINARY || !inert(value->as.pair.right)) return false;
    const RdcToken *op = value->as.pair.op;
    if (!op || op->kind == RDC_AMPAMP || op->kind == RDC_PIPEPIPE) return false;

    const RdcExpr *left = value->as.pair.left;
    const RdcArg *get = method_pair(left, "get_or");
    if (!get || !same_binding(set->value, get->value)) return false;
    const RdcExpr *map = call->as.sequence.base->as.inner;
    const RdcExpr *source = left->as.sequence.base->as.inner;
    if (!same_binding(map, source)) return false;
    /* env.get_or is the only qualified get_or in the frozen builtin table.
     * It takes precedence even when there is a local named env. */
    if (named(source->range.first, "env")) return false;

    *out = (RdcMapUpdate){map, set->value, get->next->value, value->as.pair.right, op};
    return true;
}
