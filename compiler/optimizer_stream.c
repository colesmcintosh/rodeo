#include "optimizer_stream.h"

#include <string.h>

RdcStreamSrc rdc_stream_src(const RdcExpr *expr) {
    if (expr && expr->kind == RDC_EXPR_CALL) {
        const RdcExpr *callee = expr->as.sequence.base;
        if (callee->kind == RDC_EXPR_FIELD) {
            RdcText name = callee->range.last->as.text;
            const RdcArg *arg = expr->as.sequence.args;
            if (!arg && name.len == 5 && !memcmp(name.data, "lines", 5))
                return (RdcStreamSrc){callee->as.inner, NULL};
            if (arg && !arg->next && name.len == 5 && !memcmp(name.data, "split", 5))
                return (RdcStreamSrc){callee->as.inner, arg->value};
        }
    }
    return (RdcStreamSrc){0};
}

RdcStreamUse rdc_stream_use(const RdcStreamUses *uses, RdcText name) {
    const RdcValueName *n = rdc_value_use(uses, name);
    if (!n || n->other) return RDC_STREAM_MATERIALIZE;
    if (!n->indexed) return RDC_STREAM_ITERATE;
    return n->interpolated ? RDC_STREAM_MATERIALIZE : RDC_STREAM_INDEXED;
}

RdcStreamPlan rdc_stream_binding(const RdcStreamUses *uses, const RdcStmt *stmt,
                                 RdcStreamContext context) {
    RdcStreamPlan normal = {.use = RDC_STREAM_MATERIALIZE};
    if (context.disallow_stream || (stmt->kind != RDC_STMT_LET && stmt->kind != RDC_STMT_VAR))
        return normal;
    RdcStreamSrc src = rdc_stream_src(stmt->as.binding.value);
    if (!src.text) return normal;
    RdcStreamUse use = rdc_stream_use(uses, stmt->as.binding.name->as.text);
    if (use == RDC_STREAM_ITERATE || (use == RDC_STREAM_INDEXED && src.sep && context.unbox))
        return (RdcStreamPlan){use, src};
    return normal;
}

static bool candidate(const RdcExpr *e) {
    return rdc_stream_src(e).text != NULL;
}

static bool assignment(RdcValueUses *uses, const RdcStmt *s) {
    const RdcExpr *target = s->as.assign.target;
    if (target->kind == RDC_EXPR_INDEX) {
        /* An indexed write is an ordinary use of the base. */
        rdc_count_value_uses(uses, target->as.pair.left);
        rdc_count_value_uses(uses, target->as.pair.right);
    } else {
        rdc_count_value_uses(uses, target);
    }
    rdc_count_value_uses(uses, s->as.assign.value);
    return true;
}

bool rdc_stream_uses(const RdcBlock *body, RdcStreamUses *out) {
    const RdcUseRules rules = {candidate, assignment, .skip_bare_iteration = true};
    return rdc_collect_uses(body, &rules, out);
}

void rdc_stream_uses_free(RdcStreamUses *uses) {
    rdc_value_uses_free(uses);
}
