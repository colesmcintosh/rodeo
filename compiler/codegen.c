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

/* Match builtin_c before method_c. An empty module means a bare builtin,
 * NULL means a method. Arity excludes the receiver. */
static const struct {
    const char *module, *name, *symbol;
    size_t arity;
} dispatch[] = {
    {"", "print", "rd_print", 1},
    {"", "str", "rd_str_of", 1},
    {"i64", "parse", "rd_i64_parse", 1},
    {"f64", "parse", "rd_f64_parse", 1},
    {"i64", "from_f64", "rd_i64_from_f64", 1},
    {"f64", "from_i64", "rd_f64_from_i64", 1},
    {"fs", "read", "rd_fs_read", 1},
    {"fs", "write", "rd_fs_write", 2},
    {"fs", "append", "rd_fs_append", 2},
    {"fs", "exists", "rd_fs_exists", 1},
    {"fs", "remove", "rd_fs_remove", 1},
    {"fs", "mkdir", "rd_fs_mkdir", 1},
    {"fs", "walk", "rd_fs_walk", 1},
    {"env", "args", "rd_env_args", 0},
    {"env", "get", "rd_env_get", 1},
    {"env", "get_or", "rd_env_get_or", 2},
    {"env", "cwd", "rd_env_cwd", 0},
    {"proc", "run", "rd_proc_run", 1},
    {"time", "sleep", "rd_time_sleep", 1},
    {"time", "now_ms", "rd_time_now_ms", 0},
    {"time", "duration_ms", "rd_time_duration_ms", 1},
    {"http", "get", "rd_http_get", 1},
    {"http", "get_timeout", "rd_http_get_timeout", 2},
    {"http", "post", "rd_http_post", 2},
    {"http", "post_timeout", "rd_http_post_timeout", 3},
    {"task", "join", NULL, 1}, /* never fall through to list.join */
    {NULL, "len", "rd_list_len", 0},
    {NULL, "push", "rd_list_push", 1},
    {NULL, "join", "rd_str_join", 1},
    {NULL, "fmt", "rd_num_fmt", 1},
    {NULL, "get", "rd_list_get_ok", 1},
    {NULL, "slice", "rd_list_slice", 2},
    {NULL, "contains", "rd_list_contains", 1},
    {NULL, "get_or", "rd_map_get_or", 2},
    {NULL, "has", "rd_map_has", 1},
    {NULL, "keys", "rd_map_keys", 0},
    {NULL, "set", "rd_map_set", 2},
    {NULL, "lines", "rd_str_lines", 0},
    {NULL, "split", "rd_str_split", 1},
    {NULL, "trim", "rd_str_trim", 0},
    {NULL, "starts_with", "rd_str_starts_with", 1},
    {NULL, "ends_with", "rd_str_ends_with", 1},
    {NULL, "replace", "rd_str_replace", 2},
    {NULL, "lower", "rd_str_lower", 0},
    {NULL, "upper", "rd_str_upper", 0},
    {NULL, "to_i64", "rd_str_to_i64", 0},
    {NULL, "to_f64", "rd_str_to_f64", 0},
};

static bool named(RdcText text, const char *name) {
    return text.len == strlen(name) && (!text.len || !memcmp(text.data, name, text.len));
}

static const RdcToken *ident(const RdcExpr *expr) {
    if (!expr || expr->kind != RDC_EXPR_ATOM) return NULL;
    const RdcToken *t = expr->range.first;
    return t && t->kind == RDC_IDENT ? t : NULL;
}

/* Flat infix and method chains have no parser depth limit. Keep continuations
 * on the heap. Byte offsets remain valid when the output buffers grow. */
typedef struct {
    const RdcExpr *expr;
    enum { ENTER, AFTER_LEFT, ARGUMENTS, FINISH } step;
    size_t start;
    uint32_t tmp;
    const RdcArg *next;
    const RdcExpr *receiver;
} Frame;

typedef struct {
    Frame *items;
    size_t len, capacity;
    RdcCode arguments; /* pending method arguments, in stack order */
} Stack;

static RdcEmitStatus begin_call(const RdcEmitter *g, RdcCode *value, Frame *f) {
    const RdcExpr *call = f->expr, *callee = call->as.sequence.base;
    if (!callee) return RDC_EMIT_INVALID_ARGUMENT;
    if (call->as.sequence.types) return RDC_EMIT_UNSUPPORTED;
    f->next = call->as.sequence.args;
    size_t arity = 0;
    for (const RdcArg *a = f->next; a; a = a->next) {
        if (a->name) return RDC_EMIT_UNSUPPORTED;
        if (!a->value || a->key) return RDC_EMIT_INVALID_ARGUMENT;
        ++arity;
    }

    bool field = callee->kind == RDC_EXPR_FIELD;
    const RdcToken *member = field ? callee->range.last : ident(callee);
    if (!member || member->kind != RDC_IDENT) return RDC_EMIT_UNSUPPORTED;
    RdcText name = member->as.text;
    const RdcToken *module = field ? ident(callee->as.inner) : NULL;
    if (!name.data || !name.len || (field && !callee->as.inner) ||
        (module && !module->as.text.data)) return RDC_EMIT_INVALID_ARGUMENT;

    for (size_t i = 0; i < sizeof dispatch / sizeof dispatch[0]; ++i) {
        if (!named(name, dispatch[i].name)) continue;
        const char *qualifier = dispatch[i].module;
        if (!qualifier) {
            if (!field) continue;
            f->receiver = callee->as.inner;
        } else if (*qualifier) {
            if (!module || !named(module->as.text, qualifier)) continue;
        } else if (field) continue;
        if (!dispatch[i].symbol || arity != dispatch[i].arity) return RDC_EMIT_UNSUPPORTED;
        /* Leave possible get_or/update fusion to the specialized path. */
        if (named(name, "set")) {
            const RdcExpr *rhs = f->next->next->value;
            if (rhs->kind == RDC_EXPR_BINARY && rhs->as.pair.left &&
                rhs->as.pair.left->kind == RDC_EXPR_CALL) return RDC_EMIT_UNSUPPORTED;
        }
        return literal(value, dispatch[i].symbol);
    }
    if (field || named(name, "Ok") || named(name, "Err") || named(name, "Error") ||
        !g->is_boxed_fn || !g->is_boxed_fn(g->context, name, arity))
        return RDC_EMIT_UNSUPPORTED;
    TRY(literal(value, "rd_fn_"));
    return rdc_emit_identifier(value, name);
}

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
        case RDC_EXPR_CALL: {
            if (f->step == ENTER) {
                TRY(begin_call(g, value, f));
                TRY(literal(value, "("));
                f->step = ARGUMENTS;
                f->start = value->len;
            }
            if (f->next) {
                if (f->next != e->as.sequence.args) TRY(literal(value, ", "));
                const RdcExpr *arg = f->next->value;
                f->next = f->next->next;
                TRY(push(stack, arg, value->len));
                continue;
            }
            /* emit_call_typed visits arguments before the receiver, but
             * places the receiver first in C. Save only argument bytes so
             * a long method chain never copies its growing receiver. */
            RdcCode *saved = &stack->arguments;
            if (f->receiver && f->step == ARGUMENTS) {
                size_t offset = saved->len;
                if (e->as.sequence.args) {
                    RdcText args = {value->data + f->start, value->len - f->start};
                    TRY(rdc_code_append(saved, args));
                    set_length(value, f->start);
                }
                f->start = offset;
                f->step = FINISH;
                TRY(push(stack, f->receiver, value->len));
                continue;
            }
            if (f->receiver && e->as.sequence.args) {
                TRY(literal(value, ", "));
                RdcText args = {saved->data + f->start, saved->len - f->start};
                TRY(rdc_code_append(value, args));
                set_length(saved, f->start);
            }
            TRY(literal(value, ")"));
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
    rdc_code_free(&stack.arguments);
    free(stack.items);
    if (status != RDC_EMIT_OK) {
        set_length(&g->statements, statements_start);
        set_length(value, value_start);
        g->tmp = tmp;
    }
    return status;
}
