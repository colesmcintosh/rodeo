#include "optimizer_interp.h"

#include <stdlib.h>
#include <string.h>

static bool atom(const RdcExpr *e, RdcTokenKind kind) {
    return e && e->kind == RDC_EXPR_ATOM && e->range.first->kind == kind;
}

RdcText rdc_interp_text(const RdcExpr *expr) {
    if (atom(expr, RDC_STR)) {
        RdcText text = expr->range.first->as.text;
        if (text.len && memchr(text.data, '{', text.len)) return text;
    }
    return (RdcText){0};
}

static bool candidate(const RdcExpr *e) {
    return rdc_interp_text(e).data != NULL;
}

static const RdcExpr *ungroup(const RdcExpr *e) {
    while (e->kind == RDC_EXPR_GROUP) e = e->as.inner;
    return e;
}

static bool add(const RdcExpr *e) {
    return e->kind == RDC_EXPR_BINARY && e->as.pair.op->kind == RDC_PLUS;
}

/* Visit right operands first so unbounded left chains need no stack. Right
 * nesting across additions requires explicit groups, bounded by the parser.
 * Count on the first pass and fill the array from the end on the second.
 * The leftmost destination is never stored. */
static const RdcExpr *flatten_add(const RdcExpr *e, const RdcExpr **parts, size_t *n) {
    e = ungroup(e);
    while (add(e)) {
        const RdcExpr *right = flatten_add(e->as.pair.right, parts, n);
        if (!right) return NULL;
        if (parts) {
            parts[--(*n)] = right;
        } else {
            if (*n == SIZE_MAX / sizeof *parts) return NULL;
            (*n)++;
        }
        e = ungroup(e->as.pair.left);
    }
    return e;
}

bool rdc_self_append(const RdcStmt *stmt, RdcAppend *out) {
    *out = (RdcAppend){0};
    if (!stmt || stmt->kind != RDC_STMT_ASSIGN || !atom(stmt->as.assign.target, RDC_IDENT))
        return true;
    RdcText dest = stmt->as.assign.target->range.first->as.text;
    size_t n = 0;
    const RdcExpr *first = flatten_add(stmt->as.assign.value, NULL, &n);
    if (!first) return false;
    if (!n || !atom(first, RDC_IDENT)) return true;
    RdcText name = first->range.first->as.text;
    if (name.len != dest.len || memcmp(name.data, dest.data, name.len)) return true;
    out->parts = malloc(n * sizeof *out->parts);
    if (!out->parts) return false;
    out->count = n;
    flatten_add(stmt->as.assign.value, out->parts, &n);
    return true;
}

void rdc_append_free(RdcAppend *append) {
    free(append->parts);
    *append = (RdcAppend){0};
}

static bool assignment(RdcValueUses *uses, const RdcStmt *s) {
    RdcAppend append;
    if (!rdc_self_append(s, &append)) return false;
    if (!append.count) {
        rdc_count_value_uses(uses, s->as.assign.target);
        rdc_count_value_uses(uses, s->as.assign.value);
        return true;
    }
    /* Only bare pieces are exempt. A call or index can still use the local. */
    for (size_t i = 0; i < append.count; i++) {
        const RdcExpr *part = append.parts[i];
        if (!atom(part, RDC_IDENT)) rdc_count_value_uses(uses, part);
    }
    rdc_append_free(&append);
    return true;
}

bool rdc_interp_uses(const RdcBlock *body, RdcInterpUses *out) {
    const RdcUseRules rules = {candidate, assignment, .skip_bare_iteration = false};
    return rdc_collect_uses(body, &rules, &out->table);
}

void rdc_interp_uses_free(RdcInterpUses *uses) {
    rdc_value_uses_free(&uses->table);
}

bool rdc_interp_only(const RdcInterpUses *uses, RdcText name) {
    const RdcValueName *n = rdc_value_use(&uses->table, name);
    /* The frozen analysis ignores identifiers inside other strings. */
    return n && !n->other && !n->indexed;
}

RdcText rdc_interp_binding(const RdcInterpUses *uses, const RdcStmt *stmt, bool retained) {
    if (!retained && stmt && (stmt->kind == RDC_STMT_LET || stmt->kind == RDC_STMT_VAR) &&
        rdc_interp_only(uses, stmt->as.binding.name->as.text))
        return rdc_interp_text(stmt->as.binding.value);
    return (RdcText){0};
}
