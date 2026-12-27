#include "codegen_native.h"

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TRY(call) do {                          \
    RdcEmitStatus status_ = (call);             \
    if (status_ != RDC_EMIT_OK) return status_; \
} while (0)

static RdcEmitStatus put(RdcCode *out, const char *s) {
    return rdc_code_append(out, (RdcText){s, strlen(s)});
}

static void truncate_code(RdcCode *out, size_t length) {
    out->len = length;
    if (out->data) out->data[length] = '\0';
}

static RdcEmitStatus boxed(RdcEmitter *g, const RdcScalarContext *ctx,
                           const RdcExpr *expr, RdcCode *value) {
    if (!ctx || !ctx->boxed) return RDC_EMIT_UNSUPPORTED;
    size_t start = value->len;
    TRY(ctx->boxed(ctx->data, g, expr, value));
    return value->len > start ? RDC_EMIT_OK : RDC_EMIT_INVALID_ARGUMENT;
}

static bool identifier(const RdcToken *t) {
    return t && t->kind == RDC_IDENT && t->as.text.data && t->as.text.len;
}

static RdcEmitStatus member(RdcEmitter *g, const RdcScalarContext *ctx,
                            const RdcExpr *expr, RdcCode *value, RdcNativeKind *kind) {
    if (!ctx || !ctx->field || !ctx->boxed) return RDC_EMIT_UNSUPPORTED;
    const RdcExpr *base = expr->as.inner;
    const RdcToken *name = expr->range.last;
    if (!identifier(name)) return RDC_EMIT_INVALID_ARGUMENT;
    /* expr_struct_name only follows fields and groups rooted in a local.
     * Calls, struct literals and indexing never supply a native layout. */
    const RdcExpr *root = base;
    while (root && (root->kind == RDC_EXPR_FIELD || root->kind == RDC_EXPR_GROUP))
        root = root->as.inner;
    if (!root) return RDC_EMIT_INVALID_ARGUMENT;
    if (root->kind != RDC_EXPR_ATOM || !identifier(root->range.first))
        return RDC_EMIT_UNSUPPORTED;
    size_t offset = SIZE_MAX;
    *kind = ctx->field(ctx->data, base, name->as.text, &offset);
    if (*kind == RDC_NATIVE_NONE) return RDC_EMIT_UNSUPPORTED;
    const char *field = rdc_native_field(*kind);
    if (!field || offset == SIZE_MAX) return RDC_EMIT_INVALID_ARGUMENT;
    TRY(boxed(g, ctx, base, value));
    char suffix[sizeof ".as.st->fields[].as.i" + 3 * sizeof(size_t)];
    int n = snprintf(suffix, sizeof suffix, ".as.st->fields[%zu].%s", offset, field);
    if (n < 0 || (size_t)n >= sizeof suffix) return RDC_EMIT_INVALID_ARGUMENT;
    return put(value, suffix);
}

static RdcEmitStatus leaf(const RdcScalarContext *ctx, const RdcExpr *expr,
                          RdcCode *value, RdcNativeKind *kind) {
    const RdcToken *t = expr->range.first;
    if (!t || (t->kind == RDC_IDENT && (!t->as.text.data || !t->as.text.len)))
        return RDC_EMIT_INVALID_ARGUMENT;
    *kind = rdc_native_peek(ctx ? ctx->scope : NULL, expr);
    if (*kind == RDC_NATIVE_NONE) return RDC_EMIT_UNSUPPORTED;
    if (!rdc_native_c_type(*kind)) return RDC_EMIT_INVALID_ARGUMENT;
    switch (t->kind) {
    case RDC_INT: {
        char digits[sizeof "-9223372036854775808"];
        int n = snprintf(digits, sizeof digits, "%" PRId64, t->as.integer);
        if (n < 0 || (size_t)n >= sizeof digits) return RDC_EMIT_INVALID_ARGUMENT;
        return put(value, digits);
    }
    case RDC_FLOAT:
        if (!ctx || !ctx->floating || !isfinite(t->as.floating)) return RDC_EMIT_UNSUPPORTED;
        return ctx->floating(value, t->as.floating);
    case RDC_TRUE: return put(value, "1");
    case RDC_FALSE: return put(value, "0");
    case RDC_IDENT:
        TRY(put(value, "_nv_"));
        return rdc_emit_identifier(value, t->as.text);
    default: return RDC_EMIT_UNSUPPORTED;
    }
}

/* Long left-associated chains have no parser nesting limit. Keep offsets,
 * never pointers into the growing value buffer, across child emission. */
typedef struct {
    const RdcExpr *expr;
    union {
        struct {
            size_t start, operands, middle;
            RdcNativeKind left;
        };
        struct {
            const RdcNativeSig *sig;
            const RdcArg *arg;
            size_t index;
        };
    };
} Frame;

typedef struct {
    Frame *items;
    size_t len, capacity;
} Stack;

static const char *comparison(RdcTokenKind op) {
    switch (op) {
    case RDC_EQEQ: return " == ";
    case RDC_BANGEQ: return " != ";
    case RDC_LT: return " < ";
    case RDC_LTEQ: return " <= ";
    case RDC_GT: return " > ";
    case RDC_GTEQ: return " >= ";
    default: return NULL;
    }
}

static RdcEmitStatus push(Stack *stack, Frame f) {
    if (stack->len == stack->capacity) {
        if (stack->capacity > SIZE_MAX / sizeof(Frame) / 2) return RDC_EMIT_NO_MEMORY;
        size_t cap = stack->capacity ? 2 * stack->capacity : 32;
        Frame *items = realloc(stack->items, cap * sizeof *items);
        if (!items) return RDC_EMIT_NO_MEMORY;
        stack->items = items;
        stack->capacity = cap;
    }
    stack->items[stack->len++] = f;
    return RDC_EMIT_OK;
}

static RdcEmitStatus call(Stack *stack, const RdcScalarContext *ctx,
                          const RdcExpr *e, RdcCode *value, RdcNativeKind *kind) {
    if (!ctx || !ctx->function) return RDC_EMIT_UNSUPPORTED;
    const RdcExpr *base = e->as.sequence.base;
    if (!base) return RDC_EMIT_INVALID_ARGUMENT;
    /* Only bare identifiers can name declared user functions. */
    if (base->kind != RDC_EXPR_ATOM || !identifier(base->range.first))
        return RDC_EMIT_UNSUPPORTED;
    RdcText name = base->range.first->as.text;
    const RdcNativeSig *sig = ctx->function(ctx->data, name);
    if (!sig || !sig->native_abi || sig->ret_result || sig->ret_void ||
        !rdc_native_c_type(sig->ret_native)) return RDC_EMIT_UNSUPPORTED;
    if (sig->count && !sig->params) return RDC_EMIT_INVALID_ARGUMENT;
    const RdcArg *arg = e->as.sequence.args;
    if ((arg != NULL) != (sig->count != 0)) return RDC_EMIT_UNSUPPORTED;
    TRY(put(value, "rd_impl_"));
    TRY(rdc_emit_identifier(value, name));
    TRY(put(value, "("));
    if (arg) return push(stack, (Frame){.expr = e, .sig = sig, .arg = arg});
    *kind = sig->ret_native;
    return put(value, ")");
}

static RdcEmitStatus enter(Stack *stack, const RdcExpr *e, RdcCode *value) {
    Frame f = {.expr = e, .start = value->len};
    if (e->kind == RDC_EXPR_UNARY) {
        if (!e->range.first) return RDC_EMIT_INVALID_ARGUMENT;
        switch (e->range.first->kind) {
        case RDC_MINUS: TRY(put(value, "(-(")); break;
        case RDC_BANG: TRY(put(value, "(!(")); break;
        default: return RDC_EMIT_UNSUPPORTED;
        }
    } else {
        if (!e->as.pair.op) return RDC_EMIT_INVALID_ARGUMENT;
        switch (e->as.pair.op->kind) {
        case RDC_PLUS: case RDC_MINUS: case RDC_STAR: case RDC_SLASH: case RDC_PERCENT:
            TRY(put(value, "(("));
            break;
        default:
            /* Decline logical operators before looking at either operand. */
            if (!comparison(e->as.pair.op->kind)) return RDC_EMIT_UNSUPPORTED;
        }
    }
    f.operands = value->len;
    return push(stack, f);
}

/* Floating-point expressions can stay inline. Integer arithmetic moves the
 * operands to a statement, so keep them adjacent and remember the split. */
static RdcEmitStatus between(Frame *f, RdcCode *value, RdcNativeKind kind) {
    f->left = kind;
    f->middle = value->len;
    RdcTokenKind op = f->expr->as.pair.op->kind;
    const char *cmp = comparison(op);
    if (cmp) return put(value, cmp);
    if (kind == RDC_NATIVE_I64) return RDC_EMIT_OK;
    if (kind != RDC_NATIVE_F64) return RDC_EMIT_UNSUPPORTED;
    switch (op) {
    case RDC_PLUS: return put(value, ") + (");
    case RDC_MINUS: return put(value, ") - (");
    case RDC_STAR: return put(value, ") * (");
    case RDC_SLASH: return put(value, ") / (");
    default: return RDC_EMIT_UNSUPPORTED;
    }
}

typedef char TempName[sizeof "_n4294967295"];

static RdcEmitStatus fresh(RdcEmitter *g, TempName tmp) {
    if (g->tmp == UINT32_MAX) return RDC_EMIT_NO_MEMORY;
    int n = snprintf(tmp, sizeof(TempName), "_n%" PRIu32, ++g->tmp);
    return n < 0 || (size_t)n >= sizeof(TempName) ? RDC_EMIT_INVALID_ARGUMENT : RDC_EMIT_OK;
}

static bool is_call(const RdcExpr *e) {
    while (e->kind == RDC_EXPR_GROUP) e = e->as.inner;
    return e->kind == RDC_EXPR_CALL;
}

static RdcEmitStatus capture(RdcEmitter *g, TempName name, RdcText *operand) {
    TRY(fresh(g, name));
    TRY(put(&g->statements, "    int64_t "));
    TRY(put(&g->statements, name));
    TRY(put(&g->statements, " = "));
    TRY(rdc_code_append(&g->statements, *operand));
    TRY(put(&g->statements, ";\n"));
    *operand = (RdcText){name, strlen(name)};
    return RDC_EMIT_OK;
}

static RdcEmitStatus check_zero(RdcCode *s, RdcText b) {
    TRY(put(s, "    if (("));
    TRY(rdc_code_append(s, b));
    return put(s, ") == 0) rd_abort(\"division by zero\");\n");
}

static RdcEmitStatus integer(RdcEmitter *g, const Frame *f, RdcCode *value) {
    RdcCode *s = &g->statements;
    bool unary = f->expr->kind == RDC_EXPR_UNARY;
    size_t split = unary ? value->len : f->middle;
    RdcText a = {value->data + f->operands, split - f->operands};
    RdcText b = {value->data + split, value->len - split};
    RdcTokenKind op = unary ? RDC_MINUS : f->expr->as.pair.op->kind;
    bool divide = op == RDC_SLASH || op == RDC_PERCENT;
    if (divide) TRY(check_zero(s, b));
    TempName left, right, tmp;
    /* C11 6.5.5 also requires a representable quotient for remainder.
     * Capture inline calls so extra guards never repeat their effects.
     * The reference evaluates a divisor call at the zero check and again
     * at the operation. Its second result must also be safe to divide by. */
    if (unary || divide) {
        if (is_call(unary ? f->expr->as.inner : f->expr->as.pair.left))
            TRY(capture(g, left, &a));
        if (divide && is_call(f->expr->as.pair.right)) {
            TRY(capture(g, right, &b));
            TRY(check_zero(s, b));
        }
        TRY(put(s, "    if (("));
        TRY(rdc_code_append(s, a));
        TRY(put(s, ") == INT64_MIN"));
        if (divide) {
            TRY(put(s, " && ("));
            TRY(rdc_code_append(s, b));
            TRY(put(s, ") == -1"));
        }
        TRY(put(s, ") rd_abort(\"integer overflow\");\n"));
    }
    TRY(fresh(g, tmp));
    TRY(put(s, "    int64_t "));
    TRY(put(s, tmp));
    if (unary || divide) {
        TRY(put(s, unary ? " = -(" : " = ("));
        TRY(rdc_code_append(s, a));
        if (divide) {
            TRY(put(s, op == RDC_SLASH ? ") / (" : ") % ("));
            TRY(rdc_code_append(s, b));
        }
        TRY(put(s, ");\n"));
    } else {
        TRY(put(s, ";\n    if (__builtin_"));
        TRY(put(s, op == RDC_PLUS ? "add" : op == RDC_MINUS ? "sub" : "mul"));
        TRY(put(s, "_overflow("));
        TRY(rdc_code_append(s, a));
        TRY(put(s, ", "));
        TRY(rdc_code_append(s, b));
        TRY(put(s, ", &"));
        TRY(put(s, tmp));
        TRY(put(s, ")) rd_abort(\"integer overflow\");\n"));
    }
    truncate_code(value, f->start);
    return put(value, tmp);
}

static RdcEmitStatus finish(RdcEmitter *g, const Frame *f, RdcCode *value,
                            RdcNativeKind *kind) {
    if (f->expr->kind == RDC_EXPR_UNARY) {
        bool logical = f->expr->range.first->kind == RDC_BANG;
        if (logical != (*kind == RDC_NATIVE_BOOL)) return RDC_EMIT_UNSUPPORTED;
    } else {
        if (f->left != *kind) return RDC_EMIT_UNSUPPORTED;
        if (comparison(f->expr->as.pair.op->kind)) {
            *kind = RDC_NATIVE_BOOL;
            return RDC_EMIT_OK;
        }
    }
    if (*kind == RDC_NATIVE_I64) return integer(g, f, value);
    return put(value, "))");
}

static RdcEmitStatus walk(RdcEmitter *g, const RdcScalarContext *ctx,
                          const RdcExpr *e, RdcCode *value, RdcNativeKind *kind,
                          Stack *stack) {
    for (;;) {
        if (!e) return RDC_EMIT_INVALID_ARGUMENT;
        switch (e->kind) {
        case RDC_EXPR_GROUP:
            e = e->as.inner;
            continue;
        case RDC_EXPR_UNARY: case RDC_EXPR_BINARY:
            TRY(enter(stack, e, value));
            e = e->kind == RDC_EXPR_UNARY ? e->as.inner : e->as.pair.left;
            continue;
        case RDC_EXPR_ATOM:
            TRY(leaf(ctx, e, value, kind));
            break;
        case RDC_EXPR_FIELD:
            TRY(member(g, ctx, e, value, kind));
            break;
        case RDC_EXPR_CALL:
            TRY(call(stack, ctx, e, value, kind));
            if (e->as.sequence.args) {
                e = e->as.sequence.args->value;
                continue;
            }
            break;
        default: return RDC_EMIT_UNSUPPORTED;
        }
        for (;;) {
            if (!stack->len) return RDC_EMIT_OK;
            Frame *f = &stack->items[stack->len - 1];
            if (f->expr->kind == RDC_EXPR_CALL) {
                if (*kind != f->sig->params[f->index]) return RDC_EMIT_UNSUPPORTED;
                ++f->index;
                f->arg = f->arg->next;
                if (f->arg) {
                    if (f->index >= f->sig->count) return RDC_EMIT_UNSUPPORTED;
                    TRY(put(value, ", "));
                    e = f->arg->value;
                    break;
                }
                if (f->index != f->sig->count) return RDC_EMIT_UNSUPPORTED;
                TRY(put(value, ")"));
                *kind = f->sig->ret_native;
                stack->len--;
                continue;
            }
            if (f->expr->kind == RDC_EXPR_BINARY && f->left == RDC_NATIVE_NONE) {
                TRY(between(f, value, *kind));
                e = f->expr->as.pair.right;
                break;
            }
            TRY(finish(g, f, value, kind));
            stack->len--;
        }
    }
}

static RdcEmitStatus emit_scalar(RdcEmitter *g, const RdcScalarContext *ctx,
                                 const RdcExpr *expr, RdcCode *value,
                                 RdcNativeKind *kind, bool fallback) {
    if (!kind) return RDC_EMIT_INVALID_ARGUMENT;
    *kind = RDC_NATIVE_NONE;
    if (!g || !value || value == &g->statements) return RDC_EMIT_INVALID_ARGUMENT;
    size_t start = value->len, statements = g->statements.len;
    uint32_t tmp = g->tmp;
    Stack stack = {0};
    RdcEmitStatus status = walk(g, ctx, expr, value, kind, &stack);
    free(stack.items);
    while (status != RDC_EMIT_OK) {
        truncate_code(value, start);
        truncate_code(&g->statements, statements);
        g->tmp = tmp;
        *kind = RDC_NATIVE_NONE;
        if (!fallback || status != RDC_EMIT_UNSUPPORTED) break;
        fallback = false;
        status = boxed(g, ctx, expr, value);
    }
    return status;
}

RdcEmitStatus rdc_emit_native_scalar(RdcEmitter *g, const RdcScalarContext *ctx,
                                     const RdcExpr *expr, RdcCode *value,
                                     RdcNativeKind *kind) {
    return emit_scalar(g, ctx, expr, value, kind, false);
}

RdcEmitStatus rdc_emit_scalar_or_boxed(RdcEmitter *g, const RdcScalarContext *ctx,
                                      const RdcExpr *expr, RdcCode *value,
                                      RdcNativeKind *kind) {
    return emit_scalar(g, ctx, expr, value, kind, true);
}
