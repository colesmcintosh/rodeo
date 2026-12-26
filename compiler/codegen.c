#include "codegen.h"

#include <float.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef RDC_CODEGEN_REALLOC
#define RDC_CODEGEN_REALLOC realloc
#endif

#define TRY(call) do {                               \
    RdcEmitStatus status_ = (call);                  \
    if (status_ != RDC_EMIT_OK) return status_;      \
} while (0)

void rdc_code_free(RdcCode *out) {
    free(out->data);
    *out = (RdcCode){0};
}

static void set_length(RdcCode *out, size_t length) {
    out->len = length;
    if (out->data) out->data[length] = '\0';
}

static RdcEmitStatus reserve(RdcCode *out, size_t extra) {
    if (extra >= SIZE_MAX - out->len) return RDC_EMIT_NO_MEMORY;
    size_t need = out->len + extra + 1;
    if (need <= out->capacity) return RDC_EMIT_OK;
    size_t cap = out->capacity ? out->capacity : 128;
    while (cap < need) cap = cap > SIZE_MAX / 2 ? need : cap * 2;
    char *p = RDC_CODEGEN_REALLOC(out->data, cap);
    if (!p) return RDC_EMIT_NO_MEMORY;
    out->data = p;
    out->capacity = cap;
    return RDC_EMIT_OK;
}

RdcEmitStatus rdc_code_append(RdcCode *out, RdcText text) {
    if (!out || (!text.data && text.len)) return RDC_EMIT_INVALID_ARGUMENT;
    TRY(reserve(out, text.len));
    if (text.len) memcpy(out->data + out->len, text.data, text.len);
    set_length(out, out->len + text.len);
    return RDC_EMIT_OK;
}

static RdcEmitStatus literal(RdcCode *out, const char *s) {
    return rdc_code_append(out, (RdcText){s, strlen(s)});
}

/* Only bounded numeric fields and fixed compiler strings use this helper.
 * Source text always goes through the length-delimited append path. */
static RdcEmitStatus format(RdcCode *out, const char *fmt, ...) {
    char bytes[128];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(bytes, sizeof bytes, fmt, args);
    va_end(args);
    if (n < 0 || (size_t)n >= sizeof bytes) return RDC_EMIT_UNSUPPORTED;
    return rdc_code_append(out, (RdcText){bytes, (size_t)n});
}

RdcEmitStatus rdc_emit_identifier(RdcCode *out, RdcText name) {
    TRY(rdc_code_append(out, name));
    for (size_t i = out->len - name.len; i < out->len; ++i) {
        if (out->data[i] == '.') out->data[i] = '_';
    }
    return RDC_EMIT_OK;
}

RdcEmitStatus rdc_escape_c(RdcCode *out, RdcText decoded) {
    if (!out || (!decoded.data && decoded.len)) return RDC_EMIT_INVALID_ARGUMENT;
    if (decoded.len >= SIZE_MAX - out->len) return RDC_EMIT_NO_MEMORY;
    static const char escapes[UCHAR_MAX + 1] = {
        ['\\'] = '\\', ['"'] = '"', ['\n'] = 'n', ['\t'] = 't', ['\r'] = 'r'
    };
    size_t n = decoded.len;
    for (size_t i = 0; i < decoded.len; ++i) {
        if (!escapes[(unsigned char)decoded.data[i]]) continue;
        if (++n >= SIZE_MAX - out->len) return RDC_EMIT_NO_MEMORY;
    }
    TRY(reserve(out, n));
    char *p = out->data + out->len;
    for (size_t i = 0; i < decoded.len; ++i) {
        char c = decoded.data[i];
        char escaped = escapes[(unsigned char)c];
        if (escaped) {
            *p++ = '\\';
            *p++ = escaped;
        } else {
            *p++ = c == 1 ? '{' : c == 2 ? '}' : c;
        }
    }
    set_length(out, out->len + n);
    return RDC_EMIT_OK;
}

/* Rust's f64 Debug uses the shortest round trip, breaking decimal ties
 * upward in magnitude. Work from the exact binary64 decimal expansion so
 * printf's own rounding cannot turn a near tie into a tie. */
static RdcEmitStatus floating(RdcCode *out, double x) {
    if (!isfinite(x)) return RDC_EMIT_UNSUPPORTED;
    if (signbit(x)) {
        TRY(literal(out, "-"));
        x = -x;
    }
    if (x == 0) return literal(out, "0.0");
    _Static_assert(FLT_RADIX == 2 && DBL_MANT_DIG == 53 && DBL_MIN_EXP == -1021,
                   "expected an f64 host");
    enum { precision = DBL_MANT_DIG - DBL_MIN_EXP };
    char exact[precision + 16];
    int len = snprintf(exact, sizeof exact, "%.*e", precision, x);
    if (len < precision + 5 || (size_t)len >= sizeof exact || exact[1] != '.' ||
        exact[precision + 2] != 'e') return RDC_EMIT_UNSUPPORTED;
    int exponent = atoi(exact + precision + 3);
    exact[1] = exact[0]; /* significant digits now start at index 1 */
    uint64_t prefix = 0;
    for (int n = 1; n <= DBL_DECIMAL_DIG; ++n) {
        prefix = prefix * 10 + (unsigned)(exact[n] - '0');
        bool up = exact[n + 1] >= '5';
        /* At powers of two, the two rounding boundaries can be at different
         * distances. Try both adjacent decimals, nearest first. */
        for (int pass = 0; pass < 2; ++pass, up = !up) {
            char trial[32];
            int size = snprintf(trial, sizeof trial, "%" PRIu64 "e%d", prefix + up,
                                exponent + 1 - n);
            if (size < 0 || (size_t)size >= sizeof trial) return RDC_EMIT_UNSUPPORTED;
            if (strtod(trial, NULL) != x) continue;
            if (trial[n] != 'e') { /* 99... rounds up to 10... */
                ++exponent;
                n = 1;
            }
            if (exponent < -4 || exponent >= 16)
                return format(out, "%c%s%.*se%d", trial[0], n > 1 ? "." : "",
                              n - 1, trial + 1, exponent);
            int point = exponent + 1;
            if (point <= 0) return format(out, "0.%.*d%.*s", -point, 0, n, trial);
            if (point >= n) return format(out, "%.*s%.*d.0", n, trial, point - n, 0);
            return format(out, "%.*s.%.*s", point, trial, n - point, trial + point);
        }
    }
    return RDC_EMIT_UNSUPPORTED;
}

static RdcEmitStatus atom(RdcCode *out, const RdcToken *token) {
    if (!token) return RDC_EMIT_INVALID_ARGUMENT;
    switch (token->kind) {
    case RDC_IDENT:
        return rdc_emit_identifier(out, token->as.text);
    case RDC_INT:
        return format(out, "rd_i64(%" PRId64 ")", token->as.integer);
    case RDC_FLOAT:
        TRY(literal(out, "rd_f64("));
        TRY(floating(out, token->as.floating));
        return literal(out, ")");
    case RDC_TRUE: return literal(out, "rd_bool(1)");
    case RDC_FALSE: return literal(out, "rd_bool(0)");
    case RDC_DURATION: {
        static const int64_t scale[] = {1, 1000, 60000, 3600000};
        unsigned unit = token->as.duration.unit;
        if (unit >= sizeof scale / sizeof scale[0]) return RDC_EMIT_INVALID_ARGUMENT;
        int64_t amount = token->as.duration.amount, factor = scale[unit];
        if (amount < 0 || amount > INT64_MAX / factor) return RDC_EMIT_INVALID_ARGUMENT;
        return format(out, "rd_dur(%" PRId64 ")", amount * factor);
    }
    case RDC_STR: {
        RdcText text = token->as.text;
        if (!text.data && text.len) return RDC_EMIT_INVALID_ARGUMENT;
        if (text.len > INT64_MAX) return RDC_EMIT_NO_MEMORY;
        if (text.len && memchr(text.data, '{', text.len)) return RDC_EMIT_UNSUPPORTED;
        TRY(literal(out, "rd_str_static(\""));
        TRY(rdc_escape_c(out, text));
        return format(out, "\", %zu)", text.len);
    }
    default: return RDC_EMIT_UNSUPPORTED;
    }
}

static const char *binary_c(RdcTokenKind op) {
    switch (op) {
    case RDC_PLUS: return "rd_add(";
    case RDC_MINUS: return "rd_sub(";
    case RDC_STAR: return "rd_mul(";
    case RDC_SLASH: return "rd_div(";
    case RDC_PERCENT: return "rd_rem(";
    case RDC_EQEQ: return "rd_eq(";
    case RDC_BANGEQ: return "rd_ne(";
    case RDC_LT: return "rd_lt(";
    case RDC_LTEQ: return "rd_le(";
    case RDC_GT: return "rd_gt(";
    case RDC_GTEQ: return "rd_ge(";
    default: return NULL;
    }
}

/* Flat infix chains have no parser depth limit. Keep continuations on the
 * heap. Byte offsets remain valid when the output buffers grow. */
typedef struct {
    const RdcExpr *expr;
    enum { ENTER, AFTER_LEFT, FINISH } step;
    size_t start;
    uint32_t tmp;
} Frame;

typedef struct {
    Frame *items;
    size_t len, capacity;
} Stack;

static RdcEmitStatus push(Stack *stack, const RdcExpr *expr, size_t start) {
    if (!expr) return RDC_EMIT_INVALID_ARGUMENT;
    if (stack->len == stack->capacity) {
        if (stack->capacity > SIZE_MAX / sizeof(Frame) / 2) return RDC_EMIT_NO_MEMORY;
        size_t cap = stack->capacity ? 2 * stack->capacity : 32;
        Frame *p = RDC_CODEGEN_REALLOC(stack->items, cap * sizeof *p);
        if (!p) return RDC_EMIT_NO_MEMORY;
        stack->items = p;
        stack->capacity = cap;
    }
    stack->items[stack->len++] = (Frame){.expr = expr, .start = start};
    return RDC_EMIT_OK;
}

/* Each operand's statements are already in place. Move just its value into
 * the assignment, leaving the surrounding expression intact. Emit the guard
 * before traversing the right operand so even nested statements are lazy. */
static RdcEmitStatus short_circuit(RdcEmitter *g, RdcCode *value, Frame *f, bool and_op) {
    RdcCode *s = &g->statements;
    RdcText operand = {value->data + f->start, value->len - f->start};
    if (f->step == AFTER_LEFT) {
        if (g->tmp == UINT32_MAX) return RDC_EMIT_NO_MEMORY;
        f->tmp = ++g->tmp;
        TRY(format(s, "    RdVal _sc%" PRIu32 " = ", f->tmp));
        TRY(rdc_code_append(s, operand));
        TRY(format(s, ";\n    if (_sc%" PRIu32 ".tag != RD_BOOL) rd_abort(\"%s needs bool\");\n",
                   f->tmp, and_op ? "&&" : "||"));
        TRY(format(s, "    if (%s_sc%" PRIu32 ".as.b) {\n", and_op ? "" : "!", f->tmp));
        set_length(value, f->start);
        return RDC_EMIT_OK;
    }
    TRY(format(s, "        _sc%" PRIu32 " = ", f->tmp));
    TRY(rdc_code_append(s, operand));
    TRY(literal(s, ";\n    }\n"));
    set_length(value, f->start);
    return format(value, "_sc%" PRIu32, f->tmp);
}

static RdcEmitStatus walk(RdcEmitter *g, const RdcExpr *expr, RdcCode *value, Stack *stack) {
    TRY(push(stack, expr, value->len));
    while (stack->len) {
        Frame *f = &stack->items[stack->len - 1];
        const RdcExpr *e = f->expr;
        switch (e->kind) {
        case RDC_EXPR_ATOM:
            TRY(atom(value, e->range.first));
            break;
        case RDC_EXPR_GROUP:
            if (!e->as.inner) return RDC_EMIT_INVALID_ARGUMENT;
            f->expr = e->as.inner;
            continue;
        case RDC_EXPR_UNARY:
            if (f->step == ENTER) {
                if (!e->range.first) return RDC_EMIT_INVALID_ARGUMENT;
                switch (e->range.first->kind) {
                case RDC_MINUS: TRY(literal(value, "rd_neg(")); break;
                case RDC_BANG: TRY(literal(value, "rd_not(")); break;
                default: return RDC_EMIT_UNSUPPORTED;
                }
                f->step = FINISH;
                TRY(push(stack, e->as.inner, value->len));
                continue;
            }
            TRY(literal(value, ")"));
            break;
        case RDC_EXPR_BINARY: {
            if (!e->as.pair.op) return RDC_EMIT_INVALID_ARGUMENT;
            RdcTokenKind op = e->as.pair.op->kind;
            bool lazy = op == RDC_AMPAMP || op == RDC_PIPEPIPE;
            if (f->step == ENTER) {
                if (!lazy) {
                    const char *function = binary_c(op);
                    if (!function) return RDC_EMIT_UNSUPPORTED;
                    TRY(literal(value, function));
                }
                f->step = AFTER_LEFT;
                TRY(push(stack, e->as.pair.left, value->len));
                continue;
            }
            if (lazy) TRY(short_circuit(g, value, f, op == RDC_AMPAMP));
            else TRY(literal(value, f->step == AFTER_LEFT ? ", " : ")"));
            if (f->step == AFTER_LEFT) {
                f->step = FINISH;
                TRY(push(stack, e->as.pair.right, value->len));
                continue;
            }
            break;
        }
        default: return RDC_EMIT_UNSUPPORTED;
        }
        --stack->len;
    }
    return RDC_EMIT_OK;
}

RdcEmitStatus rdc_emit_boxed(RdcEmitter *g, const RdcExpr *expr, RdcCode *value) {
    if (!g || !value || value == &g->statements) return RDC_EMIT_INVALID_ARGUMENT;
    size_t statements_start = g->statements.len, value_start = value->len;
    uint32_t tmp = g->tmp;
    Stack stack = {0};
    RdcEmitStatus status = walk(g, expr, value, &stack);
    free(stack.items);
    if (status != RDC_EMIT_OK) {
        set_length(&g->statements, statements_start);
        set_length(value, value_start);
        g->tmp = tmp;
    }
    return status;
}
