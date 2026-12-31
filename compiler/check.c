#include "check.h"
#include "methods.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const RdcTy integer = {.kind = RDC_TY_I64};
static const RdcTy floating = {.kind = RDC_TY_F64};
static const RdcTy boolean = {.kind = RDC_TY_BOOL};
static const RdcTy string = {.kind = RDC_TY_STR};
static const RdcTy duration = {.kind = RDC_TY_DURATION};
static const RdcTy unit = {.kind = RDC_TY_VOID};
static const RdcTy error_type = {.kind = RDC_TY_ERROR};
static const RdcTy unknown = {.kind = RDC_TY_UNKNOWN};
static const RdcTy unknown_result = {RDC_TY_RESULT, .as.inner = &unknown};
static const RdcTy unknown_handle = {RDC_TY_HANDLE, .as.inner = &unknown};

#define TEXT(s) ((RdcText){s, sizeof(s) - 1})
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* Names, diagnostic text and declaration arrays need stable addresses.
 * The allocation after this header can hold any of the declaration types. */
struct RdcCheckStorage {
    _Alignas(max_align_t) struct RdcCheckStorage *next;
};

struct RdcCheckType {
    struct RdcCheckType *next;
    RdcTy ty;
};

static RdcCheckStatus save_type(RdcChecker *c, RdcTy ty, const RdcTy **out) {
    struct RdcCheckType *node = malloc(sizeof *node);
    if (!node) return RDC_CHECK_NO_MEMORY;
    node->next = c->types;
    node->ty = ty;
    c->types = node;
    *out = &node->ty;
    return RDC_CHECK_OK;
}

static void discard_types(RdcChecker *c, struct RdcCheckType *mark) {
    while (c->types != mark) {
        struct RdcCheckType *p = c->types;
        c->types = p->next;
        free(p);
    }
}

static void discard_storage(RdcChecker *c, struct RdcCheckStorage *mark) {
    while (c->storage != mark) {
        struct RdcCheckStorage *p = c->storage;
        c->storage = p->next;
        free(p);
    }
}

void rdc_checker_free(RdcChecker *c) {
    rdc_scopes_free(&c->scopes);
    rdc_scopes_free(&c->variants);
    rdc_scopes_free(&c->functions);
    rdc_scopes_free(&c->named_types);
    discard_storage(c, NULL);
    discard_types(c, NULL);
    free(c->diagnostics.items);
    *c = (RdcChecker){0};
}

static void *reserve(RdcChecker *c, size_t count, size_t size) {
    if (!count || count > (SIZE_MAX - sizeof(struct RdcCheckStorage)) / size) return NULL;
    struct RdcCheckStorage *p = malloc(sizeof *p + count * size);
    if (!p) return NULL;
    p->next = c->storage;
    c->storage = p;
    return p + 1;
}

static char *reserve_text(RdcChecker *c, size_t len) {
    if (len == SIZE_MAX) return NULL;
    char *bytes = reserve(c, len + 1, 1);
    if (bytes) bytes[len] = 0;
    return bytes;
}

static RdcText display(RdcChecker *c, const RdcTy *ty) {
    size_t len = rdc_ty_display(ty, NULL, 0);
    char *buf = reserve_text(c, len);
    if (!buf || rdc_ty_display(ty, buf, len + 1) != len) return (RdcText){0};
    return (RdcText){buf, len};
}

static RdcText join(RdcChecker *c, const RdcText *parts, size_t count) {
    size_t len = 0;
    for (size_t i = 0; i < count; ++i) {
        if (!parts[i].data || parts[i].len > SIZE_MAX - len) return (RdcText){0};
        len += parts[i].len;
    }
    char *buf = reserve_text(c, len);
    if (!buf) return (RdcText){0};
    size_t pos = 0;
    for (size_t i = 0; i < count; ++i) {
        memcpy(buf + pos, parts[i].data, parts[i].len);
        pos += parts[i].len;
    }
    return (RdcText){buf, len};
}

#define JOIN(c, ...) \
    join(c, (RdcText[]){__VA_ARGS__}, sizeof((RdcText[]){__VA_ARGS__}) / sizeof(RdcText))

static void *grow(void *items, size_t *capacity, size_t size) {
    if (*capacity > SIZE_MAX / size / 2) return NULL;
    size_t next = *capacity ? *capacity * 2 : 8;
    void *p = realloc(items, next * size);
    if (p) *capacity = next;
    return p;
}

static RdcCheckStatus report(RdcChecker *c, RdcDiagnostic d) {
    if (!d.code.data || !d.message.data || !d.fix.data) return RDC_CHECK_NO_MEMORY;
    RdcDiagnostics *ds = &c->diagnostics;
    if (ds->count == c->capacity) {
        RdcDiagnostic *p = grow(ds->items, &c->capacity, sizeof *p);
        if (!p) return RDC_CHECK_NO_MEMORY;
        ds->items = p;
    }
    d.file = c->file;
    ds->items[ds->count++] = d;
    return RDC_CHECK_OK;
}

RdcCheckStatus rdc_expect_ty(RdcChecker *c, RdcSpan span, const RdcTy *expected,
                             const RdcTy *actual, RdcText what) {
    if (expected->kind == RDC_TY_UNKNOWN || actual->kind == RDC_TY_UNKNOWN ||
        rdc_ty_equal(expected, actual)) return RDC_CHECK_OK;
    struct RdcCheckStorage *mark = c->storage;
    RdcText e = display(c, expected), a = display(c, actual);
    RdcText fix;
    if (rdc_ty_is_numeric(expected) && actual->kind == RDC_TY_STR) {
        fix = JOIN(c, TEXT("convert the value with `"), e,
                   TEXT(".parse(...)`, or change the declared type to `str`"));
    } else if (expected->kind == RDC_TY_STR && (rdc_ty_is_numeric(actual) ||
               actual->kind == RDC_TY_BOOL || actual->kind == RDC_TY_DURATION)) {
        fix = JOIN(c, TEXT("convert the value with `str(...)`, or change the declared type to `"),
                   a, TEXT("`"));
    } else if (expected->kind == RDC_TY_HANDLE && actual->kind == RDC_TY_HANDLE &&
               expected->as.inner->kind == RDC_TY_UNKNOWN) {
        fix = JOIN(c, TEXT("change the declared type to `"), a, TEXT("`"));
    } else {
        fix = JOIN(c, TEXT("change the declared type to `"), a, TEXT("`, or convert the "),
                   what.len ? what : TEXT(""), TEXT(" to `"), e, TEXT("`"));
    }
    RdcCheckStatus status = report(c, (RdcDiagnostic){
        .span = span, .code = TEXT("E0301"), .expected = e, .actual = a,
        .message = JOIN(c, TEXT("expected "), e, TEXT(", got "), a), .fix = fix
    });
    if (status != RDC_CHECK_OK) discard_storage(c, mark);
    return status;
}

static bool equal(RdcText a, RdcText b) {
    return a.len == b.len && (!a.len || !memcmp(a.data, b.data, a.len));
}

static RdcCheckedStruct *find_struct(RdcChecker *c, RdcText name) {
    for (size_t i = 0; i < c->struct_count; ++i)
        if (equal(c->structs[i].ty.as.name, name)) return &c->structs[i];
    return NULL;
}

static RdcCheckedEnum *find_enum(RdcChecker *c, RdcText name) {
    for (size_t i = 0; i < c->enum_count; ++i)
        if (equal(c->enums[i].ty.as.name, name)) return &c->enums[i];
    return NULL;
}

static const RdcTy *named_type(RdcChecker *c, RdcText name) {
    const RdcCheckedStruct *s = find_struct(c, name);
    if (s) return &s->ty;
    const RdcCheckedEnum *e = find_enum(c, name);
    if (e) return &e->ty;
    const RdcBinding *decl = rdc_scopes_lookup(&c->named_types, name);
    return decl ? decl->ty : NULL;
}

/* Bare names skip payload variants. A call sees the first matching
 * variant, even if a later variant of the same enum has no payload.
 * Across enums, use declaration order for Rust's HashMap iteration ties. */
static const RdcTy *variant_type(const RdcChecker *c, RdcText name,
                                 const RdcCheckedVariant **constructor) {
    if (constructor) *constructor = NULL;
    for (size_t i = 0; i < c->enum_count; ++i) {
        const RdcCheckedEnum *e = &c->enums[i];
        for (size_t j = 0; j < e->variant_count; ++j) {
            const RdcCheckedVariant *v = &e->variants[j];
            if (!equal(v->name, name) || (!constructor && v->payload_count)) continue;
            if (constructor) *constructor = v;
            return &e->ty;
        }
    }
    const RdcBinding *b = rdc_scopes_lookup(&c->variants, name);
    return b && (constructor || b->ty->kind == RDC_TY_ENUM) ? b->ty : NULL;
}

static const RdcBuiltinField *find_field(const RdcBuiltinField *fields, size_t count,
                                         RdcText name) {
    for (size_t i = 0; i < count; ++i)
        if (equal(fields[i].name, name)) return &fields[i];
    return NULL;
}

/* Lexer identifiers are ASCII. Skip equal prefixes and bound edits by
 * the reference cutoffs (three for names, eight for stdlib members). */
static size_t distance(RdcText a, RdcText b, size_t limit) {
    if ((a.len > b.len ? a.len - b.len : b.len - a.len) >= limit) return limit;
    while (a.len && b.len && *a.data == *b.data) {
        ++a.data;
        ++b.data;
        --a.len;
        --b.len;
    }
    if (!a.len || !b.len) return a.len + b.len;
    if (limit <= 1) return limit;
    RdcText x = {a.data + 1, a.len - 1}, y = {b.data + 1, b.len - 1};
    size_t sub = distance(x, y, limit - 1);
    size_t del = distance(x, b, limit - 1);
    size_t ins = distance(a, y, limit - 1);
    size_t best = sub < del ? sub : del;
    return 1 + (best < ins ? best : ins);
}

static const RdcText modules[] = {
    {"fs", 2}, {"env", 3}, {"proc", 4}, {"time", 4}, {"json", 4}, {"http", 4}, {"task", 4}
};

static bool is_module(RdcText name) {
    for (size_t i = 0; i < COUNT(modules); ++i)
        if (equal(name, modules[i])) return true;
    return false;
}

static void consider(RdcText name, RdcText candidate, size_t *limit, RdcText *best) {
    size_t d = distance(name, candidate, *limit);
    if (d < *limit) {
        *limit = d;
        *best = candidate;
    }
}

static RdcText name_fix(RdcChecker *c, RdcText name) {
    if (equal(name, TEXT("i64")))
        return TEXT("i64 is a type, not a value; convert with `i64.parse(s)` or `i64.from_f64(x)`");
    if (equal(name, TEXT("f64")))
        return TEXT("f64 is a type, not a value; convert with `f64.parse(s)` or `f64.from_i64(x)`");
    if (equal(name, TEXT("str"))) return TEXT("str is a type, not a value; convert with `str(x)`");
    if (equal(name, TEXT("bool"))) return TEXT("bool is a type, not a value; write `true` or `false`");
    if (equal(name, TEXT("void"))) return TEXT("void is a return type, not a value");
    if (equal(name, TEXT("Duration")))
        return TEXT("Duration is a type, not a value; write a duration literal such as `1s`");

    /* As in closest_within, the first candidate wins a tie. Table order
     * is declaration order here and HashMap iteration order in Rust. */
    RdcText best = {0};
    size_t limit = 3;
    for (size_t i = 0; i < c->functions.count; ++i)
        consider(name, c->functions.bindings[i].name, &limit, &best);
    consider(name, TEXT("print"), &limit, &best);
    consider(name, TEXT("Error"), &limit, &best);
    consider(name, TEXT("str"), &limit, &best);
    for (size_t i = 0; i < COUNT(modules); ++i)
        consider(name, modules[i], &limit, &best);
    for (size_t i = 0; i < c->scopes.count; ++i)
        consider(name, c->scopes.bindings[i].name, &limit, &best);
    if (best.data) return JOIN(c, TEXT("did you mean `"), best, TEXT("`?"));
    return TEXT("declare it before use, or check the spelling");
}

static RdcCheckStatus identifier(RdcChecker *c, const RdcToken *token, const RdcTy **out) {
    RdcText name = token->as.text;
    const RdcBinding *b = rdc_scopes_lookup(&c->scopes, name);
    if (!b) {
        *out = variant_type(c, name, NULL);
        if (*out) return RDC_CHECK_OK;
        b = rdc_scopes_lookup(&c->functions, name);
    }
    if (b) {
        *out = b->ty;
        return RDC_CHECK_OK;
    }
    *out = &unknown;
    if (is_module(name)) return RDC_CHECK_OK;
    /* len is the only unqualified suggest_stdlib match. */
    bool len = equal(name, TEXT("len"));
    return report(c, (RdcDiagnostic){
        .span = token->span, .code = len ? TEXT("E0224") : TEXT("E0221"),
        .message = JOIN(c, TEXT("unknown name `"), name, TEXT("`")),
        .fix = len ? TEXT("use `xs.len()` as a method") : name_fix(c, name)
    });
}

static RdcCheckStatus invalid_interpolation(RdcChecker *c, RdcText expr, RdcSpan span) {
    return report(c, (RdcDiagnostic){
        .span = span, .code = TEXT("E0255"),
        .message = JOIN(c, TEXT("invalid interpolation `{"), expr, TEXT("}`")),
        .fix = TEXT("use `{name}`, `{name.field}`, `{xs[0]}`, `{s.trim()}`, or `{f(x)}`")
    });
}

static RdcCheckStatus check_interp_expr(RdcChecker *c, RdcText expr, RdcSpan span) {
    RdcLexed lex;
    RdcLexStatus ls = rdc_lex(expr.data, expr.len, &lex);
    if (ls == RDC_LEX_NO_MEMORY) return RDC_CHECK_NO_MEMORY;
    RdcParsedInterpolation parsed = {0};
    RdcCheckStatus status = RDC_CHECK_OK;
    if (ls != RDC_LEX_OK || lex.error_count) {
        status = invalid_interpolation(c, expr, span);
    } else if (rdc_parse_interpolation(&lex, &parsed) != RDC_PARSE_OK) {
        status = RDC_CHECK_NO_MEMORY; /* rdc_lex always supplied an EOF token */
    } else if (parsed.errors) {
        /* Parser and semantic diagnostics are relative to the embedded
         * expression. Copy parser text before releasing its arena. */
        for (const RdcBlockError *e = parsed.errors; e; e = e->next) {
            RdcExprError d = e->diagnostic;
            status = report(c, (RdcDiagnostic){
                .span = d.span, .code = JOIN(c, d.code),
                .message = JOIN(c, d.message), .fix = JOIN(c, d.fix)
            });
            if (status != RDC_CHECK_OK) break;
        }
    } else if (!parsed.root) {
        status = invalid_interpolation(c, expr, span);
    } else {
        const RdcTy *ty;
        status = rdc_check_expr(c, parsed.root, &ty);
        if (status == RDC_CHECK_OK && ty->kind != RDC_TY_I64 && ty->kind != RDC_TY_F64 &&
            ty->kind != RDC_TY_BOOL && ty->kind != RDC_TY_STR && ty->kind != RDC_TY_DURATION &&
            ty->kind != RDC_TY_UNKNOWN) {
            status = report(c, (RdcDiagnostic){
                .span = span, .code = TEXT("E0256"),
                .message = JOIN(c, TEXT("cannot interpolate "), display(c, ty)),
                .fix = TEXT("interpolate i64, f64, bool, str, Duration, or a field of those types")
            });
        }
    }
    rdc_interpolation_free(&parsed);
    rdc_lex_free(&lex);
    return status;
}

static RdcCheckStatus check_interpolation(RdcChecker *c, RdcText text, RdcSpan span) {
    /* The lexer has already replaced escaped braces. The reference stops
     * at the first closing brace, even for a nested opener or quoted text. */
    for (size_t i = 0; i < text.len; ++i) {
        if (text.data[i] != '{') continue;
        size_t start = ++i;
        while (i < text.len && text.data[i] != '}') ++i;
        if (i == text.len) return report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0253"),
            .message = TEXT("unterminated interpolation in string"),
            .fix = TEXT("close `{` with `}` or write `\\{` for a literal brace")
        });
        RdcCheckStatus status;
        if (i == start) {
            status = report(c, (RdcDiagnostic){
                .span = span, .code = TEXT("E0254"), .message = TEXT("empty interpolation `{}`"),
                .fix = TEXT("put a name or field inside `{}`, or write `\\{\\}`")
            });
        } else {
            status = check_interp_expr(c, (RdcText){text.data + start, i - start}, span);
        }
        if (status != RDC_CHECK_OK) return status;
    }
    return RDC_CHECK_OK;
}

static RdcCheckStatus atom(RdcChecker *c, const RdcToken *token, const RdcTy **out) {
    switch (token->kind) {
    case RDC_INT: *out = &integer; break;
    case RDC_FLOAT: *out = &floating; break;
    case RDC_TRUE: case RDC_FALSE: *out = &boolean; break;
    case RDC_DURATION: *out = &duration; break;
    case RDC_STR:
        *out = &string;
        return check_interpolation(c, token->as.text, token->span);
    case RDC_IDENT: return identifier(c, token, out);
    default: return RDC_CHECK_UNIMPLEMENTED;
    }
    return RDC_CHECK_OK;
}

static RdcCheckStatus unary(RdcChecker *c, const RdcExpr *expr, const RdcTy *inner,
                            const RdcTy **out) {
    RdcSpan span = rdc_range_span(expr->range);
    switch (expr->range.first->kind) {
    case RDC_BANG:
        *out = &boolean;
        return rdc_expect_ty(c, span, &boolean, inner, TEXT("!"));
    case RDC_MINUS: {
        if (rdc_ty_is_numeric(inner) || inner->kind == RDC_TY_UNKNOWN) {
            *out = inner;
            return RDC_CHECK_OK;
        }
        *out = &unknown;
        RdcText actual = display(c, inner);
        return report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0231"), .expected = TEXT("i64 or f64"),
            .actual = actual, .message = JOIN(c, TEXT("cannot negate "), actual),
            .fix = TEXT("negate an i64 or f64")
        });
    }
    default: return RDC_CHECK_UNIMPLEMENTED;
    }
}

static RdcCheckStatus binary(RdcChecker *c, const RdcExpr *expr, const RdcTy *left,
                             const RdcTy *right, const RdcTy **out) {
    RdcSpan span = rdc_range_span(expr->range);
    RdcTokenKind op = expr->as.pair.op->kind;
    *out = &boolean;
    switch (op) {
    case RDC_PLUS: case RDC_MINUS: case RDC_STAR: case RDC_SLASH: {
        if (left->kind == right->kind &&
            (rdc_ty_is_numeric(left) || (op == RDC_PLUS && left->kind == RDC_TY_STR))) {
            *out = left;
            return RDC_CHECK_OK;
        }
        *out = &unknown;
        RdcText a = display(c, left), b = display(c, right);
        return report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0232"), .expected = a, .actual = b,
            .message = JOIN(c, TEXT("cannot apply arithmetic to "), a, TEXT(" and "), b),
            .fix = TEXT("use matching i64 or f64 operands")
        });
    }
    case RDC_PERCENT: {
        if (left->kind == RDC_TY_I64 && right->kind == RDC_TY_I64) {
            *out = left;
            return RDC_CHECK_OK;
        }
        *out = &unknown;
        RdcText a = display(c, left), b = display(c, right);
        return report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0232"), .expected = a, .actual = b,
            .message = JOIN(c, TEXT("cannot apply `%` to "), a, TEXT(" and "), b),
            .fix = TEXT("use i64 operands")
        });
    }
    case RDC_EQEQ: case RDC_BANGEQ:
        return rdc_expect_ty(c, span, left, right, TEXT("comparison"));
    case RDC_LT: case RDC_LTEQ: case RDC_GT: case RDC_GTEQ: {
        if (left->kind == right->kind && (rdc_ty_is_numeric(left) ||
            left->kind == RDC_TY_DURATION || left->kind == RDC_TY_STR))
            return RDC_CHECK_OK;
        RdcText a = display(c, left), b = display(c, right);
        return report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0233"),
            .message = JOIN(c, TEXT("cannot compare "), a, TEXT(" and "), b),
            .fix = TEXT("compare matching i64, f64, str, or Duration values")
        });
    }
    case RDC_AMPAMP: case RDC_PIPEPIPE: {
        RdcCheckStatus status = rdc_expect_ty(c, span, &boolean, left, TEXT("logical operand"));
        if (status != RDC_CHECK_OK) return status;
        return rdc_expect_ty(c, span, &boolean, right, TEXT("logical operand"));
    }
    default: return RDC_CHECK_UNIMPLEMENTED;
    }
}

/* Collection entries consume the parser's nesting budget, unlike flat
 * operator and postfix chains. Only recurse into these bounded children. */
static RdcCheckStatus collection(RdcChecker *c, const RdcExpr *expr,
                                 const RdcTy *expected, const RdcTy **out) {
    bool map = expr->kind == RDC_EXPR_MAP;
    RdcTyKind kind = map ? RDC_TY_MAP : RDC_TY_LIST;
    const RdcArg *item = expr->as.sequence.args;
    const RdcTy *key = &unknown, *value = &unknown;
    RdcSpan span = rdc_range_span(expr->range);
    RdcCheckStatus status;
    if (expected && expected->kind == kind) {
        if (map) key = expected->as.map.key;
        value = map ? expected->as.map.value : expected->as.inner;
    } else if (item) {
        size_t before = c->diagnostics.count;
        if (map) {
            status = rdc_check_expr(c, item->key, &key);
            if (status != RDC_CHECK_OK) return status;
        }
        status = rdc_check_expr(c, item->value, &value);
        if (status != RDC_CHECK_OK) return status;
        /* The reference checks the first entry again with its own types.
         * Replay it if it produced diagnostics (including duplicates).
         * A clean entry already matches. Rewalking it can double the work
         * at every level of nested [expr][0]. */
        if (c->diagnostics.count == before) item = item->next;
    }

    if (!expr->as.sequence.args && (map ? key : value)->kind == RDC_TY_UNKNOWN) {
        status = report(c, (RdcDiagnostic){
            .span = span, .code = map ? TEXT("E0226") : TEXT("E0225"),
            .message = map ? TEXT("cannot infer the type of an empty map")
                           : TEXT("cannot infer the type of an empty list"),
            .fix = map ? TEXT("add a type, for example `let m: {str: i64} = {}`")
                       : TEXT("add a type, for example `let xs: [i64] = []`")
        });
        if (status != RDC_CHECK_OK) return status;
    }
    if (map && key->kind != RDC_TY_STR && key->kind != RDC_TY_I64 &&
        key->kind != RDC_TY_UNKNOWN) {
        status = report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0227"),
            .message = JOIN(c, TEXT("map keys must be str or i64, got "), display(c, key)),
            .fix = TEXT("use `{str: V}` or `{i64: V}`")
        });
        if (status != RDC_CHECK_OK) return status;
    }

    for (; item; item = item->next) {
        struct RdcCheckType *mark = c->types;
        const RdcTy *kt = NULL, *vt;
        if (map) {
            status = rdc_check_expr_expected(c, item->key, key, &kt);
            if (status != RDC_CHECK_OK) return status;
        }
        status = rdc_check_expr_expected(c, item->value, value, &vt);
        if (status != RDC_CHECK_OK) return status;
        /* Check both expressions before reporting either mismatch. */
        if (map) {
            status = rdc_expect_ty(c, rdc_range_span(item->key->range), key, kt, TEXT("map key"));
            if (status != RDC_CHECK_OK) return status;
        }
        status = rdc_expect_ty(c, rdc_range_span(item->value->range), value, vt,
                               map ? TEXT("map value") : TEXT("list element"));
        if (status != RDC_CHECK_OK) return status;
        discard_types(c, mark); /* Only the inferred or expected children escape. */
    }
    if (expected && expected->kind == kind) {
        *out = expected;
        return RDC_CHECK_OK;
    }
    return save_type(c, map ? (RdcTy){RDC_TY_MAP, .as.map = {key, value}}
                            : (RdcTy){RDC_TY_LIST, .as.inner = value}, out);
}

static RdcCheckStatus index_expr(RdcChecker *c, const RdcExpr *expr, const RdcTy *base,
                                 const RdcTy *index, const RdcTy **out) {
    RdcSpan span = rdc_range_span(expr->as.pair.right->range);
    if (base->kind == RDC_TY_LIST) {
        *out = base->as.inner;
        return rdc_expect_ty(c, span, &integer, index, TEXT("index"));
    }
    if (base->kind == RDC_TY_MAP) {
        *out = base->as.map.value;
        return rdc_expect_ty(c, span, base->as.map.key, index, TEXT("map key"));
    }
    *out = &unknown;
    return report(c, (RdcDiagnostic){
        .span = rdc_range_span(expr->range), .code = TEXT("E0222"),
        .message = JOIN(c, TEXT("cannot index "), display(c, base)),
        .fix = TEXT("index a list or map")
    });
}

static RdcCheckStatus try_expr(RdcChecker *c, const RdcExpr *expr, const RdcTy *operand,
                               const RdcTy **out) {
    RdcSpan span = rdc_range_span(expr->range);
    if (!rdc_ty_is_result(c->current_ret)) {
        RdcCheckStatus status = report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0234"),
            .message = TEXT("`?` requires the enclosing function to return `!T`"),
            .fix = TEXT("change the return type to `!void` or another `!T`")
        });
        if (status != RDC_CHECK_OK) return status;
    }
    *out = rdc_ty_result_inner(operand);
    if (*out) return RDC_CHECK_OK;
    *out = &unknown;
    RdcText actual = display(c, operand);
    return report(c, (RdcDiagnostic){
        .span = span, .code = TEXT("E0235"), .expected = TEXT("!T"), .actual = actual,
        .message = JOIN(c, TEXT("`?` needs a `!T` value, got "), actual),
        .fix = TEXT("use `?` only on a call or value whose type is `!T`")
    });
}

static size_t argument_count(const RdcExpr *call) {
    size_t got = 0;
    for (const RdcArg *arg = call->as.sequence.args; arg; arg = arg->next) ++got;
    return got;
}

static RdcCheckStatus arity(RdcChecker *c, const RdcExpr *call, size_t count) {
    size_t got = argument_count(call);
    if (got == count) return RDC_CHECK_OK;
    char a[sizeof(size_t) * CHAR_BIT + 1], b[sizeof a];
    snprintf(a, sizeof a, "%zu", count);
    snprintf(b, sizeof b, "%zu", got);
    RdcText wanted = {a, strlen(a)}, actual = {b, strlen(b)};
    return report(c, (RdcDiagnostic){
        .span = rdc_range_span(call->range), .code = TEXT("E0252"),
        .message = JOIN(c, TEXT("expected "), wanted, TEXT(" argument(s), got "), actual),
        .fix = JOIN(c, TEXT("pass "), wanted, TEXT(" argument(s)"))
    });
}

static RdcSpan argument_span(const RdcArg *arg) {
    RdcSpan span = rdc_range_span(arg->value->range);
    if (arg->name) span.start = arg->name->span.start;
    return span;
}

static RdcCheckStatus check_value(RdcChecker *c, const RdcExpr *value, RdcSpan span,
                                 const RdcTy *param, RdcText what) {
    struct RdcCheckType *mark = c->types;
    const RdcTy *actual;
    RdcCheckStatus status = rdc_check_expr_expected(c, value, param, &actual);
    if (status == RDC_CHECK_OK && param)
        status = rdc_expect_ty(c, span, param, actual, what);
    discard_types(c, mark);
    return status;
}

static RdcCheckStatus check_argument(RdcChecker *c, const RdcArg *arg,
                                     const RdcTy *param, RdcText what) {
    return check_value(c, arg->value, argument_span(arg), param, what);
}

/* A missing signature still requires checking all argument expressions. */
static RdcCheckStatus arguments(RdcChecker *c, const RdcExpr *call, const RdcTy *fn) {
    if (fn) {
        if (fn->as.fn.count > SIZE_MAX / sizeof(RdcTy)) return RDC_CHECK_NO_MEMORY;
        RdcCheckStatus status = arity(c, call, fn->as.fn.count);
        if (status != RDC_CHECK_OK) return status;
    }
    size_t i = 0;
    for (const RdcArg *arg = call->as.sequence.args; arg; arg = arg->next, ++i) {
        const RdcTy *param = fn && i < fn->as.fn.count ? &fn->as.fn.params[i] : NULL;
        RdcCheckStatus status = check_argument(c, arg, param, TEXT("argument"));
        if (status != RDC_CHECK_OK) return status;
    }
    return RDC_CHECK_OK;
}

static RdcCheckStatus function_call(RdcChecker *c, const RdcExpr *call, const RdcTy *callee,
                                    const RdcTy **out) {
    if (callee->kind == RDC_TY_FN) {
        *out = callee->as.fn.ret;
        return arguments(c, call, callee);
    }
    *out = &unknown;
    if (callee->kind == RDC_TY_UNKNOWN) return arguments(c, call, NULL);
    return report(c, (RdcDiagnostic){
        .span = rdc_range_span(call->range), .code = TEXT("E0246"),
        .message = JOIN(c, TEXT("cannot call "), display(c, callee)),
        .fix = TEXT("call a function or method")
    });
}

/* The two string-producing special cases precede ordinary name lookup. */
static RdcCheckStatus string_call(RdcChecker *c, const RdcExpr *call, bool json,
                                  const RdcTy **out) {
    const RdcArg *arg = call->as.sequence.args;
    RdcSpan span = rdc_range_span(call->range);
    *out = &string;
    if (!arg || arg->next) {
        return report(c, (RdcDiagnostic){
            .span = span, .code = json ? TEXT("E0237") : TEXT("E0238"),
            .message = json ? TEXT("`json.stringify` takes one argument")
                            : TEXT("`str` takes one argument"),
            .fix = json ? TEXT("write `json.stringify(value)`") : TEXT("write `str(value)`")
        });
    }
    const RdcTy *ty;
    RdcCheckStatus status = rdc_check_expr(c, arg->value, &ty);
    if (status != RDC_CHECK_OK || json || rdc_ty_is_comparable(ty)) return status;
    return report(c, (RdcDiagnostic){
        .span = span, .code = TEXT("E0239"),
        .message = JOIN(c, TEXT("cannot convert "), display(c, ty), TEXT(" with `str(...)`")),
        .fix = TEXT("convert i64, f64, bool, str, or Duration")
    });
}

static bool is_ident(const RdcExpr *expr) {
    return expr->kind == RDC_EXPR_ATOM && expr->range.first->kind == RDC_IDENT;
}

/* The parser restricts struct literal names to Ident or Ident.Ident.
 * Callers checking a field expression first test for an identifier base. */
static RdcText qualified_name(RdcChecker *c, const RdcExpr *field) {
    return JOIN(c, field->range.first->as.text, TEXT("."), field->range.last->as.text);
}

static RdcCheckStatus struct_literal(RdcChecker *c, const RdcExpr *expr, const RdcTy **out) {
    const RdcExpr *base = expr->as.sequence.base;
    struct RdcCheckStorage *mark = c->storage;
    RdcText name = is_ident(base) ? base->range.first->as.text : qualified_name(c, base);
    if (!name.data) return RDC_CHECK_NO_MEMORY;
    const RdcCheckedStruct *s = find_struct(c, name);
    RdcSpan span = rdc_range_span(expr->range);
    if (!s) {
        *out = &unknown;
        return report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0228"),
            .message = JOIN(c, TEXT("unknown struct `"), name, TEXT("`")),
            .fix = TEXT("declare the struct or fix the type name")
        });
    }
    discard_storage(c, mark);
    name = s->ty.as.name;
    *out = equal(name, TEXT("Error")) ? &error_type : &s->ty;
    /* Repeated names are legal here. Check every value against the first
     * matching declaration, with the value's span excluding its label. */
    const RdcArg *args = expr->as.sequence.args;
    for (const RdcArg *a = args; a; a = a->next) {
        RdcText key = a->name->as.text;
        RdcSpan value = rdc_range_span(a->value->range);
        const RdcBuiltinField *f = find_field(s->fields, s->field_count, key);
        if (!f) {
            RdcCheckStatus status = report(c, (RdcDiagnostic){
                .span = value, .code = TEXT("E0229"),
                .message = JOIN(c, TEXT("struct `"), name, TEXT("` has no field `"), key, TEXT("`")),
                .fix = TEXT("remove this field or use a declared field name")
            });
            if (status != RDC_CHECK_OK) return status;
        }
        RdcCheckStatus status = check_value(c, a->value, value, f ? f->ty : NULL,
                                           TEXT("struct field"));
        if (status != RDC_CHECK_OK) return status;
    }
    for (size_t i = 0; i < s->field_count; ++i) {
        RdcText key = s->fields[i].name;
        const RdcArg *a = args;
        while (a && !equal(key, a->name->as.text)) a = a->next;
        if (a) continue;
        RdcCheckStatus status = report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0230"),
            .message = JOIN(c, TEXT("missing field `"), key, TEXT("` in `"), name, TEXT("` literal")),
            .fix = JOIN(c, TEXT("add `"), key, TEXT(": ...`"))
        });
        if (status != RDC_CHECK_OK) return status;
    }
    return RDC_CHECK_OK;
}

/* Neither constructor infers T from its payload or its own type arguments. */
static RdcCheckStatus result_call(RdcChecker *c, const RdcExpr *call, bool ok,
                                  const RdcTy *expected, const RdcTy **out) {
    *out = rdc_ty_is_result(expected) ? expected : &unknown_result;
    const RdcArg *arg = call->as.sequence.args;
    if (!arg || arg->next) {
        return report(c, (RdcDiagnostic){
            .span = rdc_range_span(call->range), .code = ok ? TEXT("E0240") : TEXT("E0241"),
            .message = ok ? TEXT("`Ok` takes one value") : TEXT("`Err` takes one Error"),
            .fix = ok ? TEXT("write `Ok(value)`") : TEXT("write `Err(Error(\"msg\"))`")
        });
    }
    if (!ok) return check_argument(c, arg, &error_type, TEXT("Err"));
    if (is_ident(arg->value) && equal(arg->value->range.first->as.text, TEXT("void"))) {
        return report(c, (RdcDiagnostic){
            .span = argument_span(arg), .code = TEXT("E0246"),
            .message = TEXT("`void` is not a value, so `Ok(value: void)` is invalid"),
            .fix = TEXT("a `!void` function succeeds with `return` or by reaching the end of the body")
        });
    }
    return check_argument(c, arg, (*out)->as.inner, TEXT("Ok"));
}

/* The parser bounds annotation depth. Only task.Handle consumes an argument
 * of a named type, and the reference uses just its first argument. */
static RdcCheckStatus resolve_type(RdcChecker *c, const RdcType *type, const RdcTy **out) {
    const RdcTy *inner, *value;
    RdcCheckStatus status;
    switch (type->kind) {
    case RDC_TYPE_LIST:
    case RDC_TYPE_RESULT:
        status = resolve_type(c, type->children, &inner);
        if (status != RDC_CHECK_OK) return status;
        return save_type(c, (RdcTy){
            .kind = type->kind == RDC_TYPE_LIST ? RDC_TY_LIST : RDC_TY_RESULT,
            .as.inner = inner
        }, out);
    case RDC_TYPE_MAP:
        status = resolve_type(c, type->children, &inner);
        if (status != RDC_CHECK_OK) return status;
        status = resolve_type(c, type->children->next, &value);
        if (status != RDC_CHECK_OK) return status;
        return save_type(c, (RdcTy){RDC_TY_MAP, .as.map = {inner, value}}, out);
    case RDC_TYPE_NAMED: break;
    default: return RDC_CHECK_UNIMPLEMENTED;
    }

    RdcText name = type->range.first->as.text;
    struct RdcCheckStorage *mark = c->storage;
    if (type->member) {
        name = JOIN(c, name, TEXT("."), type->member->as.text);
        if (!name.data) return RDC_CHECK_NO_MEMORY;
    }
    if (equal(name, TEXT("i64"))) *out = &integer;
    else if (equal(name, TEXT("f64"))) *out = &floating;
    else if (equal(name, TEXT("bool"))) *out = &boolean;
    else if (equal(name, TEXT("str"))) *out = &string;
    else if (equal(name, TEXT("void"))) *out = &unit;
    else if (equal(name, TEXT("Duration"))) *out = &duration;
    else if (equal(name, TEXT("Error"))) *out = &error_type;
    else if (equal(name, TEXT("task.Handle"))) {
        discard_storage(c, mark);
        if (type->children) {
            status = resolve_type(c, type->children, &inner);
        } else {
            inner = &unknown;
            status = report(c, (RdcDiagnostic){
                .span = rdc_range_span(type->range), .code = TEXT("E0260"),
                .message = TEXT("task.Handle needs its result type"),
                .fix = TEXT("task.Handle needs its result type, e.g. task.Handle<i64>")
            });
        }
        if (status != RDC_CHECK_OK) return status;
        return save_type(c, (RdcTy){RDC_TY_HANDLE, .as.inner = inner}, out);
    } else {
        *out = named_type(c, name);
        if (!*out) {
            *out = &unknown;
            return report(c, (RdcDiagnostic){
                .span = rdc_range_span(type->range), .code = TEXT("E0259"),
                .message = JOIN(c, TEXT("unknown type `"), name, TEXT("`")),
                .fix = TEXT("use a primitive, `[T]`, `{K: V}`, `!T`, or a declared struct/enum")
            });
        }
    }
    discard_storage(c, mark);
    return RDC_CHECK_OK;
}

static RdcCheckStatus json_parse(RdcChecker *c, const RdcExpr *call, const RdcTy **out) {
    const RdcType *type = call->as.sequence.types;
    if (!type || type->next) {
        *out = &unknown;
        return report(c, (RdcDiagnostic){
            .span = rdc_range_span(call->range), .code = TEXT("E0236"),
            .message = TEXT("`json.parse` needs one type argument"),
            .fix = TEXT("write `json.parse<T>(s)`")
        });
    }
    const RdcTy *inner;
    RdcCheckStatus status = resolve_type(c, type, &inner);
    if (status != RDC_CHECK_OK) return status;
    status = save_type(c, (RdcTy){RDC_TY_RESULT, .as.inner = inner}, out);
    if (status != RDC_CHECK_OK) return status;
    const RdcTy fn = {RDC_TY_FN, .as.fn = {&string, 1, *out}};
    return arguments(c, call, &fn);
}

static RdcText payload_fix(RdcChecker *c, const RdcCheckedVariant *v, bool pattern) {
    size_t count = v->payload_count;
    if (count > (SIZE_MAX / sizeof(RdcText) - 3) / 4) return (RdcText){0};
    size_t n = 3 + count * 4;
    RdcText *parts = malloc(n * sizeof *parts);
    if (!parts) return (RdcText){0};
    parts[0] = TEXT("write `");
    parts[1] = v->name;
    parts[2] = TEXT("(");
    for (size_t i = 0; i < count; ++i) {
        parts[3 + i * 4] = v->payload[i].name;
        parts[4 + i * 4] = TEXT(": ");
        parts[5 + i * 4] = pattern ? display(c, v->payload[i].ty) : TEXT("value");
        parts[6 + i * 4] = i + 1 < count ? TEXT(", ") : TEXT(")`");
    }
    RdcText fix = join(c, parts, n);
    free(parts);
    return fix;
}

static RdcCheckStatus variant_call(RdcChecker *c, const RdcExpr *call, RdcText name,
                                   const RdcCheckedVariant *v) {
    RdcSpan span = rdc_range_span(call->range);
    if (!v || !v->payload_count)
        return report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0245"),
            .message = JOIN(c, TEXT("variant `"), name, TEXT("` has no payload")),
            .fix = JOIN(c, TEXT("write `"), name, TEXT("` without parentheses"))
        });
    /* Wrong arity skips all arguments. A wrong label still checks its
     * value against the type at that position. */
    if (argument_count(call) != v->payload_count) {
        char digits[sizeof(size_t) * CHAR_BIT + 1];
        snprintf(digits, sizeof digits, "%zu", v->payload_count);
        RdcText number = {digits, strlen(digits)};
        return report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0244"),
            .message = JOIN(c, TEXT("variant `"), name, TEXT("` takes "), number,
                            v->payload_count == 1 ? TEXT(" payload field") : TEXT(" payload fields")),
            .fix = payload_fix(c, v, false)
        });
    }
    size_t i = 0;
    for (const RdcArg *arg = call->as.sequence.args; arg; arg = arg->next, ++i) {
        const RdcBuiltinField *f = &v->payload[i];
        if (!arg->name || !equal(arg->name->as.text, f->name)) {
            RdcCheckStatus status = report(c, (RdcDiagnostic){
                .span = argument_span(arg), .code = TEXT("E0244"),
                .message = JOIN(c, TEXT("variant `"), name, TEXT("` expects field `"),
                                f->name, TEXT("`")),
                .fix = JOIN(c, TEXT("write `"), f->name, TEXT(": ...`"))
            });
            if (status != RDC_CHECK_OK) return status;
        }
        RdcCheckStatus status = check_argument(c, arg, f->ty, TEXT("variant payload"));
        if (status != RDC_CHECK_OK) return status;
    }
    return RDC_CHECK_OK;
}

/* Task and sort callbacks must be bare identifiers. Look up the declaration directly,
 * even when a local binding shadows the name. Labels only affect spans. */
static RdcCheckStatus named_callback(RdcChecker *c, const RdcArg *arg, RdcText message,
                                     RdcText unknown_fix, const RdcTy **fn) {
    *fn = NULL;
    if (!is_ident(arg->value)) return report(c, (RdcDiagnostic){
        .span = argument_span(arg), .code = TEXT("E0248"),
        .message = message,
        .fix = TEXT("pass a function name, not a closure")
    });
    RdcText name = arg->value->range.first->as.text;
    const RdcBinding *binding = rdc_scopes_lookup(&c->functions, name);
    if (!binding || binding->ty->kind != RDC_TY_FN) return report(c, (RdcDiagnostic){
        .span = argument_span(arg), .code = TEXT("E0221"),
        .message = JOIN(c, TEXT("unknown name `"), name, TEXT("`")),
        .fix = unknown_fix
    });
    *fn = binding->ty;
    return RDC_CHECK_OK;
}

static RdcCheckStatus task_spawn(RdcChecker *c, const RdcExpr *call, const RdcTy **out) {
    const RdcArg *arg = call->as.sequence.args;
    *out = &unknown_handle;
    if (argument_count(call) != 2) return report(c, (RdcDiagnostic){
        .span = rdc_range_span(call->range), .code = TEXT("E0247"),
        .message = TEXT("`task.spawn` takes a function and one argument"),
        .fix = TEXT("write `task.spawn(work, arg)` with a named function")
    });
    const RdcTy *fn;
    RdcCheckStatus status = named_callback(c, arg, TEXT("`task.spawn` needs a named function"),
                                           TEXT("declare the function before spawning it"), &fn);
    if (status != RDC_CHECK_OK || !fn) return status;
    if (fn->as.fn.count != 1) {
        status = report(c, (RdcDiagnostic){
            .span = argument_span(arg), .code = TEXT("E0249"),
            .message = JOIN(c, TEXT("`"), arg->value->range.first->as.text,
                            TEXT("` must take exactly one argument to be spawned")),
            .fix = TEXT("give the function a single parameter")
        });
    } else {
        status = check_argument(c, arg->next, fn->as.fn.params, TEXT("task argument"));
    }
    if (status != RDC_CHECK_OK) return status;
    return save_type(c, (RdcTy){RDC_TY_HANDLE, .as.inner = fn->as.fn.ret}, out);
}

static RdcCheckStatus task_join(RdcChecker *c, const RdcExpr *call, const RdcTy **out) {
    const RdcArg *arg = call->as.sequence.args;
    RdcSpan span = rdc_range_span(call->range);
    *out = &unknown;
    if (!arg || arg->next) return report(c, (RdcDiagnostic){
        .span = span, .code = TEXT("E0242"), .message = TEXT("`task.join` takes one handle"),
        .fix = TEXT("write `task.join(h)`")
    });
    const RdcTy *ty;
    RdcCheckStatus status = rdc_check_expr(c, arg->value, &ty);
    if (status != RDC_CHECK_OK) return status;
    if (ty->kind == RDC_TY_HANDLE) {
        *out = ty->as.inner;
        return RDC_CHECK_OK;
    }
    RdcText actual = display(c, ty);
    return report(c, (RdcDiagnostic){
        .span = span, .code = TEXT("E0243"), .expected = TEXT("task.Handle<T>"), .actual = actual,
        .message = JOIN(c, TEXT("`task.join` needs a handle, got "), actual),
        .fix = TEXT("pass the value returned by `task.spawn`")
    });
}

static RdcCheckStatus task_map(RdcChecker *c, const RdcExpr *call, const RdcTy **out) {
    const RdcArg *arg = call->as.sequence.args;
    size_t n = argument_count(call);
    *out = &unknown;
    if (n != 2 && n != 3) return report(c, (RdcDiagnostic){
        .span = rdc_range_span(call->range), .code = TEXT("E0250"),
        .message = TEXT("`task.map` takes a list, a function, and an optional worker count"),
        .fix = TEXT("write `task.map(xs, work)` or `task.map(xs, work, workers)`")
    });
    /* Check workers first, then infer the list without a hint. Only a known
     * callback triggers the list and parameter checks. */
    const RdcArg *callback = arg->next;
    if (callback->next) {
        RdcCheckStatus status = check_argument(c, callback->next, &integer, TEXT("task.map workers"));
        if (status != RDC_CHECK_OK) return status;
    }
    const RdcTy *list, *fn;
    RdcCheckStatus status = rdc_check_expr(c, arg->value, &list);
    if (status != RDC_CHECK_OK) return status;
    status = named_callback(c, callback, TEXT("`task.map` needs a named function"),
                            TEXT("declare the function before mapping it"), &fn);
    if (status != RDC_CHECK_OK || !fn) return status;
    if (list->kind != RDC_TY_LIST) {
        RdcText actual = display(c, list);
        return report(c, (RdcDiagnostic){
            .span = argument_span(arg), .code = TEXT("E0251"), .expected = TEXT("[T]"),
            .actual = actual, .message = JOIN(c, TEXT("`task.map` needs a list, got "), actual),
            .fix = TEXT("pass a `[T]` as the first argument")
        });
    }
    if (fn->as.fn.count != 1) {
        status = report(c, (RdcDiagnostic){
            .span = argument_span(callback), .code = TEXT("E0249"),
            .message = JOIN(c, TEXT("`"), callback->value->range.first->as.text,
                            TEXT("` must take exactly one argument")),
            .fix = TEXT("give the function a single parameter")
        });
    } else {
        status = rdc_expect_ty(c, argument_span(arg), fn->as.fn.params, list->as.inner,
                               TEXT("task.map element"));
    }
    if (status != RDC_CHECK_OK) return status;
    return save_type(c, (RdcTy){RDC_TY_LIST, .as.inner = fn->as.fn.ret}, out);
}

/* Resolve syntax-directed calls first. Otherwise schedule the callee or
 * receiver on the iterative traversal stack. Only json.parse uses type args. */
static RdcCheckStatus begin_call(RdcChecker *c, const RdcExpr *call, const RdcTy *expected,
                                const RdcExpr **next, const RdcTy **out) {
    const RdcExpr *callee = call->as.sequence.base;
    bool field = callee->kind == RDC_EXPR_FIELD;
    const RdcExpr *base = field ? callee->as.inner : callee;
    if (is_ident(base)) {
        struct RdcCheckStorage *mark = c->storage;
        RdcText name = base->range.first->as.text;
        if (field) {
            name = qualified_name(c, callee);
            if (!name.data) return RDC_CHECK_NO_MEMORY;
        }
        if (equal(name, TEXT("json.parse"))) {
            discard_storage(c, mark);
            return json_parse(c, call, out);
        }
        if (equal(name, TEXT("Ok")) || equal(name, TEXT("Err")))
            return result_call(c, call, equal(name, TEXT("Ok")), expected, out);
        if (equal(name, TEXT("task.spawn"))) {
            discard_storage(c, mark);
            return task_spawn(c, call, out);
        }
        if (equal(name, TEXT("task.join"))) {
            discard_storage(c, mark);
            return task_join(c, call, out);
        }
        if (equal(name, TEXT("task.map"))) {
            discard_storage(c, mark);
            return task_map(c, call, out);
        }
        if (equal(name, TEXT("str")) || equal(name, TEXT("json.stringify"))) {
            discard_storage(c, mark);
            return string_call(c, call, field, out);
        }
        const RdcCheckedVariant *constructor;
        const RdcTy *variant = variant_type(c, name, &constructor);
        if (variant) {
            if (variant->kind != RDC_TY_ENUM) return RDC_CHECK_UNIMPLEMENTED;
            *out = variant;
            return variant_call(c, call, name, constructor);
        }
        /* Only a qualified function bypasses lexical lookup of the base. */
        const RdcBinding *fn = field ? rdc_scopes_lookup(&c->functions, name) : NULL;
        discard_storage(c, mark);
        if (fn) return function_call(c, call, fn->ty, out);
    }
    *next = base;
    return RDC_CHECK_OK;
}

static RdcText member_fix(RdcChecker *c, RdcText module, RdcText name) {
    RdcText best = {0};
    size_t limit = 8;
    for (size_t i = 0; i < c->functions.count; ++i)
        consider(name, c->functions.bindings[i].name, &limit, &best);
    if (best.data) return JOIN(c, TEXT("did you mean `"), best, TEXT("`?"));
    if (equal(name, TEXT("fs.read_text")) || equal(name, TEXT("fs.read_lines")) ||
        equal(name, TEXT("fs.read_file"))) return TEXT("use `fs.read(path)`");
    if (equal(name, TEXT("fs.write_text")) || equal(name, TEXT("fs.write_file")))
        return TEXT("use `fs.write(path, contents)`");
    if (equal(name, TEXT("proc.shell")) || equal(name, TEXT("proc.exec")))
        return TEXT("use `proc.run([\"cmd\", \"arg\"])` with an argument list");
    if (equal(name, TEXT("http.get_with_timeout"))) return TEXT("use `http.get_timeout(url, 5s)`");
    if (equal(name, TEXT("time.sleep_secs")) || equal(name, TEXT("time.sleep_ms")))
        return TEXT("use `time.sleep(1s)` with a duration literal");
    return JOIN(c, TEXT("use a declared `"), module, TEXT("` function"));
}

static RdcCheckStatus unknown_member(RdcChecker *c, const RdcExpr *field, RdcText name) {
    if (!name.data) return RDC_CHECK_NO_MEMORY;
    return report(c, (RdcDiagnostic){
        .span = rdc_range_span(field->range), .code = TEXT("E0224"),
        .message = JOIN(c, TEXT("unknown stdlib member `"), name, TEXT("`")),
        .fix = member_fix(c, field->range.first->as.text, name)
    });
}

/* A standalone qualified function or module name takes precedence over
 * lexical bindings. Only other fields need to evaluate their receiver. */
static RdcCheckStatus begin_field(RdcChecker *c, const RdcExpr *field,
                                  const RdcExpr **next, const RdcTy **out) {
    const RdcExpr *base = field->as.inner;
    if (is_ident(base)) {
        struct RdcCheckStorage *mark = c->storage;
        RdcText name = qualified_name(c, field);
        if (!name.data) return RDC_CHECK_NO_MEMORY;
        const RdcBinding *fn = rdc_scopes_lookup(&c->functions, name);
        if (!fn && is_module(base->range.first->as.text)) {
            *out = &unknown;
            return unknown_member(c, field, name);
        }
        discard_storage(c, mark);
        if (fn) {
            *out = fn->ty;
            return RDC_CHECK_OK;
        }
    }
    *next = base;
    return RDC_CHECK_OK;
}

static RdcCheckStatus data_field(RdcChecker *c, const RdcExpr *field, const RdcTy *recv,
                                 const RdcTy **out) {
    RdcText name = field->range.last->as.text;
    *out = &unknown;
    if (recv->kind == RDC_TY_UNKNOWN) return RDC_CHECK_OK;
    bool error = recv->kind == RDC_TY_ERROR;
    bool structure = error || recv->kind == RDC_TY_STRUCT;
    if (structure) {
        const RdcCheckedStruct *s = find_struct(c, error ? TEXT("Error") : recv->as.name);
        const RdcBuiltinField *f = s ? find_field(s->fields, s->field_count, name) : NULL;
        if (f) {
            *out = f->ty;
            return RDC_CHECK_OK;
        }
    }
    return report(c, (RdcDiagnostic){
        .span = rdc_range_span(field->range), .code = structure ? TEXT("E0257") : TEXT("E0258"),
        .message = JOIN(c, TEXT("`"), display(c, recv), TEXT("` has no field `"), name, TEXT("`")),
        .fix = error ? TEXT("use `error.msg` or `error.code`")
             : structure ? TEXT("use a declared field name")
             : TEXT("use a method call like `value.len()` or a struct field")
    });
}

static RdcCheckStatus field_type(RdcChecker *c, const RdcExpr *field, const RdcTy *recv,
                                 const RdcTy **out) {
    RdcMethodSig sig;
    if (!rdc_method_sig(recv, field->range.last->as.text, &sig))
        return data_field(c, field, recv, out);
    /* Unlike a direct method call, the function value escapes this frame. */
    RdcMethodSig *saved = reserve(c, 1, sizeof *saved);
    if (!saved) return RDC_CHECK_NO_MEMORY;
    *saved = sig;
    return save_type(c, (RdcTy){
        RDC_TY_FN, .as.fn = {saved->params, saved->count, &saved->ret}
    }, out);
}

static RdcCheckStatus check_sort_by(RdcChecker *c, const RdcExpr *call, const RdcTy *recv,
                                    const RdcTy **out) {
    RdcSpan span = rdc_range_span(call->range);
    if (recv->kind != RDC_TY_LIST) {
        *out = &unknown;
        return report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0258"),
            .message = JOIN(c, TEXT("`"), display(c, recv), TEXT("` has no method `sort_by`")),
            .fix = TEXT("use `sort_by` on a list")
        });
    }
    *out = &unit;
    const RdcArg *arg = call->as.sequence.args;
    if (!arg || arg->next) return report(c, (RdcDiagnostic){
        .span = span, .code = TEXT("E0244"),
        .message = TEXT("`sort_by` takes one named function"),
        .fix = TEXT("write `xs.sort_by(key)`")
    });
    const RdcTy *fn;
    RdcCheckStatus status = named_callback(c, arg, TEXT("`sort_by` needs a named function"),
                                           TEXT("declare the key function before sorting"), &fn);
    if (status != RDC_CHECK_OK || !fn) return status;

    /* Unlike expect_ty, the parameter check requires exact equality even
     * for unknown. Both signature errors can occur on the same argument. */
    RdcText name = arg->value->range.first->as.text;
    span = argument_span(arg);
    if (fn->as.fn.count != 1 || !rdc_ty_equal(fn->as.fn.params, recv->as.inner)) {
        RdcText elem = display(c, recv->as.inner);
        status = report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0301"),
            .message = JOIN(c, TEXT("`"), name, TEXT("` must take one "), elem),
            .fix = JOIN(c, TEXT("write `fn "), name, TEXT("(x: "), elem, TEXT(") -> ...`"))
        });
        if (status != RDC_CHECK_OK) return status;
    }
    if (!rdc_ty_is_comparable(fn->as.fn.ret)) return report(c, (RdcDiagnostic){
        .span = span, .code = TEXT("E0301"),
        .message = JOIN(c, TEXT("sort key `"), name, TEXT("` must return an orderable type")),
        .fix = TEXT("return i64, f64, bool, str, or Duration")
    });
    return RDC_CHECK_OK;
}

static RdcCheckStatus method_call(RdcChecker *c, const RdcExpr *call, const RdcTy *recv,
                                  size_t before, const RdcTy **out) {
    const RdcExpr *field = call->as.sequence.base;
    const RdcExpr *base = field->as.inner;
    RdcText name = field->range.last->as.text;
    if (equal(name, TEXT("sort_by"))) return check_sort_by(c, call, recv, out);
    RdcMethodSig sig;
    if (rdc_method_sig(recv, name, &sig)) {
        RdcTy fn = {RDC_TY_FN, .as.fn = {sig.params, sig.count, &sig.ret}};
        RdcCheckStatus status = arguments(c, call, &fn);
        if (status != RDC_CHECK_OK) return status;
        return save_type(c, sig.ret, out);
    }
    *out = &unknown;
    RdcCheckStatus status = RDC_CHECK_OK;
    if (recv->kind != RDC_TY_UNKNOWN) {
        status = report(c, (RdcDiagnostic){
            .span = rdc_range_span(call->range), .code = TEXT("E0258"),
            .message = JOIN(c, TEXT("`"), display(c, recv), TEXT("` has no method `"),
                            name, TEXT("`")),
            .fix = TEXT("use a method that exists on this type, such as `len()` or `push()`")
        });
    } else if (is_ident(base) && is_module(base->range.first->as.text)) {
        status = unknown_member(c, field, qualified_name(c, field));
    } else {
        /* Rust falls back to checking the field, rechecking its unknown
         * base. Replay that range of diagnostics without recursive descent. */
        size_t end = c->diagnostics.count;
        for (size_t i = before; i < end; ++i) {
            status = report(c, c->diagnostics.items[i]);
            if (status != RDC_CHECK_OK) return status;
        }
    }
    if (status != RDC_CHECK_OK) return status;
    return arguments(c, call, NULL);
}

/* Visit children left to right without recursing down unbounded chains. */
typedef struct {
    const RdcExpr *expr;
    const RdcTy *left;
    size_t before;
} Frame;

/* Each successive method on an unknown result doubles the receiver's
 * diagnostics. Reject an unrepresentable array before expanding the chain. */
static bool replay_fits(const Frame *stack, size_t depth, size_t count) {
    size_t added = count - stack[depth - 1].before;
    if (!added) return true;
    while (depth) {
        const RdcExpr *call = stack[--depth].expr;
        if (call->kind == RDC_EXPR_FIELD) continue; /* unknown stays unknown */
        if (call->kind != RDC_EXPR_CALL || call->as.sequence.base->kind != RDC_EXPR_FIELD)
            break;
        /* sort_by diagnoses an unknown receiver without replaying it. */
        if (equal(call->as.sequence.base->range.last->as.text, TEXT("sort_by"))) break;
        if (added > SIZE_MAX / sizeof(RdcDiagnostic) / 2) return false;
        added *= 2;
    }
    return true;
}

RdcCheckStatus rdc_check_expr(RdcChecker *c, const RdcExpr *expr, const RdcTy **out) {
    return rdc_check_expr_expected(c, expr, NULL, out);
}

RdcCheckStatus rdc_check_expr_expected(RdcChecker *c, const RdcExpr *expr,
                                       const RdcTy *expected, const RdcTy **out) {
    struct RdcCheckStorage *mark = c->storage;
    struct RdcCheckType *type_mark = c->types;
    size_t count = c->diagnostics.count;
    Frame *stack = NULL;
    size_t depth = 0, capacity = 0;
    const RdcTy *ty = NULL;
    RdcCheckStatus status = RDC_CHECK_OK;
    for (;;) {
        if (expr->kind == RDC_EXPR_GROUP) {
            expr = expr->as.inner;
            continue;
        }
        bool single = expr->kind == RDC_EXPR_UNARY || expr->kind == RDC_EXPR_TRY;
        const RdcExpr *next = NULL;
        if (single) next = expr->as.inner;
        else if (expr->kind == RDC_EXPR_BINARY || expr->kind == RDC_EXPR_INDEX)
            next = expr->as.pair.left;
        else if (expr->kind == RDC_EXPR_CALL)
            status = begin_call(c, expr, expected, &next, &ty);
        else if (expr->kind == RDC_EXPR_FIELD)
            status = begin_field(c, expr, &next, &ty);
        else if (expr->kind == RDC_EXPR_STRUCT)
            status = struct_literal(c, expr, &ty);
        else if (expr->kind == RDC_EXPR_ATOM)
            status = atom(c, expr->range.first, &ty);
        else if (expr->kind == RDC_EXPR_LIST || expr->kind == RDC_EXPR_MAP)
            status = collection(c, expr, expected, &ty);
        else status = RDC_CHECK_UNIMPLEMENTED;
        if (status != RDC_CHECK_OK) break;
        if (next) {
            if (depth == capacity) {
                Frame *p = grow(stack, &capacity, sizeof *p);
                if (!p) {
                    status = RDC_CHECK_NO_MEMORY;
                    break;
                }
                stack = p;
            }
            stack[depth++] = (Frame){expr, NULL, c->diagnostics.count};
            expr = next;
            expected = NULL;
            continue;
        }
        while (status == RDC_CHECK_OK && depth) {
            Frame *frame = &stack[depth - 1];
            if (frame->expr->kind == RDC_EXPR_UNARY) {
                status = unary(c, frame->expr, ty, &ty);
            } else if (frame->expr->kind == RDC_EXPR_TRY) {
                status = try_expr(c, frame->expr, ty, &ty);
            } else if (frame->expr->kind == RDC_EXPR_FIELD) {
                status = field_type(c, frame->expr, ty, &ty);
            } else if (frame->expr->kind == RDC_EXPR_CALL) {
                if (frame->expr->as.sequence.base->kind != RDC_EXPR_FIELD)
                    status = function_call(c, frame->expr, ty, &ty);
                else if (ty->kind == RDC_TY_UNKNOWN && !replay_fits(stack, depth, c->diagnostics.count))
                    status = RDC_CHECK_NO_MEMORY;
                else
                    status = method_call(c, frame->expr, ty, frame->before, &ty);
            } else if (!frame->left) {
                frame->left = ty;
                expr = frame->expr->as.pair.right;
                expected = frame->expr->kind == RDC_EXPR_BINARY ? ty : NULL;
                break;
            } else if (frame->expr->kind == RDC_EXPR_INDEX) {
                status = index_expr(c, frame->expr, frame->left, ty, &ty);
            } else {
                status = binary(c, frame->expr, frame->left, ty, &ty);
            }
            --depth;
        }
        if (status != RDC_CHECK_OK || !depth) break;
    }
    free(stack);
    if (status != RDC_CHECK_OK) {
        c->diagnostics.count = count;
        discard_storage(c, mark);
        discard_types(c, type_mark);
        ty = NULL;
    }
    *out = ty;
    return status;
}

/* Declaration collection follows Checker::collect. These seven signatures
 * supplement the ordinary library registry even though calls are special. */
static const RdcTy unknown_pair[] = {{.kind = RDC_TY_UNKNOWN}, {.kind = RDC_TY_UNKNOWN}};

#define SPECIAL(name, params, n, ret) \
    {{name, sizeof(name) - 1}, {RDC_TY_FN, .as.fn = {params, n, ret}}}
static const RdcBuiltinFn special_functions[] = {
    SPECIAL("json.parse", &string, 1, &unknown_result),
    SPECIAL("json.stringify", &unknown, 1, &string),
    SPECIAL("task.spawn", unknown_pair, 2, &unknown_handle),
    SPECIAL("task.join", &unknown, 1, &unknown),
    SPECIAL("task.map", unknown_pair, 2, &unknown),
    SPECIAL("Ok", &unknown, 1, &unknown_result),
    SPECIAL("Err", &error_type, 1, &unknown_result)
};
#undef SPECIAL

static RdcCheckStatus collect_builtins(RdcChecker *c, const RdcItem *items) {
    /* Allocate stable slots, but don't expose a name until its declaration
     * has been resolved. A duplicate reuses the original type's address. */
    size_t structs = rdc_builtin_struct_count, enums = 0;
    for (const RdcItem *item = items; item; item = item->next) {
        if (item->kind == RDC_ITEM_STRUCT) {
            if (structs == SIZE_MAX) return RDC_CHECK_NO_MEMORY;
            ++structs;
        }
        if (item->kind == RDC_ITEM_ENUM) ++enums;
    }
    /* The builtin Error declaration always occupies a struct slot. */
    c->structs = reserve(c, structs, sizeof *c->structs);
    if (!c->structs) return RDC_CHECK_NO_MEMORY;
    c->enums = reserve(c, enums, sizeof *c->enums);
    if (enums && !c->enums) return RDC_CHECK_NO_MEMORY;
    for (size_t i = 0; i < rdc_builtin_struct_count; ++i) {
        const RdcBuiltinStruct *s = &rdc_builtin_structs[i];
        c->structs[c->struct_count++] = (RdcCheckedStruct){
            {RDC_TY_STRUCT, .as.name = s->name}, s->fields, s->field_count
        };
    }
    for (size_t i = 0; i < rdc_builtin_function_count + COUNT(special_functions); ++i) {
        const RdcBuiltinFn *fn = i < rdc_builtin_function_count ? &rdc_builtin_functions[i]
                               : &special_functions[i - rdc_builtin_function_count];
        if (rdc_scopes_declare(&c->functions, fn->name, &fn->signature, false) != RDC_DECLARE_OK)
            return RDC_CHECK_NO_MEMORY;
    }
    return RDC_CHECK_OK;
}

static size_t field_count(const RdcField *fields) {
    size_t count = 0;
    for (; fields; fields = fields->next) ++count;
    return count;
}

static RdcCheckStatus collect_fields(RdcChecker *c, const RdcField *fields, bool payload,
                                     const RdcBuiltinField **out, size_t *count) {
    *count = field_count(fields);
    RdcBuiltinField *result = reserve(c, *count, sizeof *result);
    if (*count && !result) return RDC_CHECK_NO_MEMORY;
    size_t i = 0;
    for (const RdcField *f = fields; f; f = f->next, ++i) {
        RdcText name = JOIN(c, f->name->as.text);
        if (!name.data) return RDC_CHECK_NO_MEMORY;
        if (!payload && find_field(result, i, name)) {
            RdcCheckStatus status = report(c, (RdcDiagnostic){
                .span = f->name->span, .code = TEXT("E0202"),
                .message = JOIN(c, TEXT("duplicate field `"), name, TEXT("`")),
                .fix = TEXT("remove the duplicate field")
            });
            if (status != RDC_CHECK_OK) return status;
        }
        result[i].name = name;
        RdcCheckStatus status = resolve_type(c, f->type, &result[i].ty);
        if (status != RDC_CHECK_OK) return status;
    }
    *out = result;
    return RDC_CHECK_OK;
}

static RdcCheckStatus collect_enum(RdcChecker *c, const RdcVariant *variants,
                                   RdcCheckedEnum *out) {
    size_t count = 0;
    for (const RdcVariant *v = variants; v; v = v->next) ++count;
    RdcCheckedVariant *result = reserve(c, count, sizeof *result);
    if (count && !result) return RDC_CHECK_NO_MEMORY;
    size_t i = 0;
    for (const RdcVariant *v = variants; v; v = v->next, ++i) {
        RdcText name = JOIN(c, v->name->as.text);
        if (!name.data) return RDC_CHECK_NO_MEMORY;
        if (equal(name, TEXT("Ok")) || equal(name, TEXT("Err"))) {
            RdcCheckStatus status = report(c, (RdcDiagnostic){
                .span = v->name->span, .code = TEXT("E0203"),
                .message = JOIN(c, TEXT("`"), name, TEXT("` is reserved for `!T` matching")),
                .fix = TEXT("rename this variant; match `!T` with `Ok` and `Err`")
            });
            if (status != RDC_CHECK_OK) return status;
        }
        result[i].name = name;
        RdcCheckStatus status = collect_fields(c, v->payload, true, &result[i].payload,
                                               &result[i].payload_count);
        if (status != RDC_CHECK_OK) return status;
    }
    out->variants = result;
    out->variant_count = count;
    return RDC_CHECK_OK;
}

static RdcCheckStatus collect_function(RdcChecker *c, const RdcItem *item, RdcText name,
                                       const RdcBinding *previous) {
    size_t count = field_count(item->as.function.params);
    RdcTy *params = reserve(c, count, sizeof *params);
    if (count && !params) return RDC_CHECK_NO_MEMORY;
    size_t i = 0;
    for (const RdcField *p = item->as.function.params; p; p = p->next) {
        const RdcTy *ty;
        RdcCheckStatus status = resolve_type(c, p->type, &ty);
        if (status != RDC_CHECK_OK) return status;
        params[i++] = *ty;
    }
    const RdcTy *ret, *signature;
    RdcCheckStatus status = resolve_type(c, item->as.function.ret, &ret);
    if (status != RDC_CHECK_OK) return status;
    status = save_type(c, (RdcTy){RDC_TY_FN, .as.fn = {params, count, ret}}, &signature);
    if (status != RDC_CHECK_OK) return status;
    if (previous) {
        /* Function references are global. Unlike lexical declarations,
         * duplicate functions replace the old signature after diagnosis. */
        c->functions.bindings[previous - c->functions.bindings].ty = signature;
    } else if (rdc_scopes_declare(&c->functions, name, signature, false) != RDC_DECLARE_OK) {
        return RDC_CHECK_NO_MEMORY;
    }
    return RDC_CHECK_OK;
}

static RdcCheckStatus collect_item(RdcChecker *c, const RdcItem *item) {
    RdcText name = JOIN(c, item->name->as.text);
    if (!name.data) return RDC_CHECK_NO_MEMORY;
    bool function = item->kind == RDC_ITEM_FN;
    bool structure = item->kind == RDC_ITEM_STRUCT;
    const RdcBinding *fn = function ? rdc_scopes_lookup(&c->functions, name) : NULL;
    RdcCheckedStruct *s = structure ? find_struct(c, name) : NULL;
    RdcCheckedEnum *e = item->kind == RDC_ITEM_ENUM ? find_enum(c, name) : NULL;
    if (fn || s || e) {
        RdcCheckStatus status = report(c, (RdcDiagnostic){
            .span = rdc_range_span(item->range), .code = fn ? TEXT("E0204") : TEXT("E0201"),
            .message = JOIN(c, fn ? TEXT("duplicate function `") : TEXT("duplicate type `"),
                            name, TEXT("`")),
            .fix = fn ? TEXT("rename this function")
                 : s ? TEXT("rename this struct") : TEXT("rename this enum")
        });
        if (status != RDC_CHECK_OK) return status;
    }
    if (function) return collect_function(c, item, name, fn);
    if (structure) {
        RdcCheckedStruct decl = {.ty = {RDC_TY_STRUCT, .as.name = name}};
        RdcCheckStatus status = collect_fields(c, item->as.fields, false, &decl.fields,
                                               &decl.field_count);
        if (status != RDC_CHECK_OK) return status;
        if (!s) s = &c->structs[c->struct_count++];
        *s = decl;
        return RDC_CHECK_OK;
    }
    if (item->kind == RDC_ITEM_ENUM) {
        RdcCheckedEnum decl = {.ty = {RDC_TY_ENUM, .as.name = name}};
        RdcCheckStatus status = collect_enum(c, item->as.variants, &decl);
        if (status != RDC_CHECK_OK) return status;
        if (!e) e = &c->enums[c->enum_count++];
        *e = decl;
        return RDC_CHECK_OK;
    }
    return RDC_CHECK_UNIMPLEMENTED;
}

/* Locals borrow name tokens only for the duration of this function. The
 * checker owns resolved types, including types saved for the REPL. */
static RdcCheckStatus declare_local(RdcChecker *c, RdcText name, const RdcTy *ty,
                                    bool mutable, RdcSpan span) {
    RdcDeclareStatus status = rdc_scopes_declare(&c->scopes, name, ty, mutable);
    if (status == RDC_DECLARE_OK) return RDC_CHECK_OK;
    if (status == RDC_DECLARE_NO_MEMORY) return RDC_CHECK_NO_MEMORY;
    return report(c, (RdcDiagnostic){
        .span = span, .code = TEXT("E0260"),
        .message = JOIN(c, TEXT("`"), name, TEXT("` is already declared in this block")),
        .fix = TEXT("use a different name, or assign with `=` if it is `var`")
    });
}

static RdcCheckStatus check_lvalue(RdcChecker *c, const RdcExpr *expr, const RdcTy **out) {
    RdcSpan span = rdc_range_span(expr->range);
    *out = &unknown;
    if (is_ident(expr)) {
        RdcText name = expr->range.first->as.text;
        const RdcBinding *b = rdc_scopes_lookup(&c->scopes, name);
        if (!b) return report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0221"),
            .message = JOIN(c, TEXT("unknown name `"), name, TEXT("`")),
            .fix = TEXT("declare it with `let` or `var` before assigning")
        });
        *out = b->ty;
        if (b->mutable) return RDC_CHECK_OK;
        return report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0220"),
            .message = JOIN(c, TEXT("cannot reassign `let` binding `"), name, TEXT("`")),
            .fix = JOIN(c, TEXT("declare `"), name, TEXT("` with `var` if it must be reassigned"))
        });
    }
    /* Only direct assignments check mutability. Fields skip method and
     * module lookup, while index targets follow ordinary index typing. */
    if (expr->kind == RDC_EXPR_FIELD) {
        const RdcTy *base;
        RdcCheckStatus status = rdc_check_expr(c, expr->as.inner, &base);
        if (status != RDC_CHECK_OK) return status;
        return data_field(c, expr, base, out);
    }
    if (expr->kind == RDC_EXPR_INDEX) return rdc_check_expr(c, expr, out);
    return report(c, (RdcDiagnostic){
        .span = span, .code = TEXT("E0223"),
        .message = TEXT("invalid assignment target"),
        .fix = TEXT("assign to a name, field, or index")
    });
}

static bool implicit_return(const RdcTy *ty) {
    return ty->kind == RDC_TY_VOID || (rdc_ty_is_result(ty) && ty->as.inner->kind == RDC_TY_VOID);
}

static RdcCheckStatus check_return(RdcChecker *c, const RdcExpr *value, RdcSpan span) {
    const RdcTy *expected = c->current_ret;
    if (!value) {
        if (implicit_return(expected)) return RDC_CHECK_OK;
        RdcText name = display(c, expected);
        return report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0209"),
            .message = JOIN(c, TEXT("expected a return value of type "), name),
            .fix = JOIN(c, TEXT("write `return ...` with a "), name, TEXT(" value"))
        });
    }
    bool is_void = expected->kind == RDC_TY_VOID;
    const RdcTy *actual;
    RdcCheckStatus status = rdc_check_expr_expected(c, value, is_void ? NULL : expected, &actual);
    if (status != RDC_CHECK_OK) return status;
    if (is_void) return report(c, (RdcDiagnostic){
        .span = span, .code = TEXT("E0210"),
        .message = JOIN(c, TEXT("void function cannot return "), display(c, actual)),
        .fix = TEXT("remove the return value, or change the function return type")
    });
    /* A !T function also accepts T, but inference uses the full !T hint. */
    if (rdc_ty_is_result(expected) && rdc_ty_equal(expected->as.inner, actual))
        return RDC_CHECK_OK;
    return rdc_expect_ty(c, span, expected, actual, TEXT("return"));
}

/* Pass the enclosing context by value so exiting a nested block, including
 * on failure, restores the caller's loop and REPL rules. */
typedef struct {
    bool repl_main, in_loop;
} BlockContext;

static RdcCheckStatus check_block(RdcChecker *c, const RdcBlock *block, bool new_scope,
                                  BlockContext context, bool *returns);

static RdcCheckStatus check_if(RdcChecker *c, const RdcStmt *stmt, BlockContext context,
                               bool *returns) {
    /* The parser bounds block depth but allows unbounded else-if chains. */
    bool all = true;
    for (;;) {
        RdcCheckStatus status = check_value(c, stmt->as.control.condition,
                                            rdc_range_span(stmt->range), &boolean,
                                            TEXT("if condition"));
        if (status != RDC_CHECK_OK) return status;
        bool branch;
        status = check_block(c, stmt->as.control.body, true, context, &branch);
        if (status != RDC_CHECK_OK) return status;
        all = all && branch;
        if (stmt->as.control.else_if) {
            stmt = stmt->as.control.else_if;
            continue;
        }
        if (!stmt->as.control.otherwise) {
            *returns = false;
            return RDC_CHECK_OK;
        }
        status = check_block(c, stmt->as.control.otherwise, true, context, &branch);
        if (status == RDC_CHECK_OK) *returns = all && branch;
        return status;
    }
}

static RdcCheckStatus check_iterator(RdcChecker *c, const RdcStmt *stmt, const RdcTy *ty) {
    const RdcExpr *iter = stmt->as.loop.iter, *end = stmt->as.loop.end;
    RdcSpan span = rdc_range_span(stmt->range);
    const RdcTy *actual;
    if (end) {
        /* As in ForIter::Range, both diagnostics cover the dots through
         * the end expression. Check both expressions before mismatches. */
        RdcSpan range = rdc_range_span((RdcRange){iter->range.last + 1, end->range.last});
        const RdcTy *limit;
        RdcCheckStatus status = rdc_check_expr_expected(c, iter, &integer, &actual);
        if (status != RDC_CHECK_OK) return status;
        status = rdc_check_expr_expected(c, end, &integer, &limit);
        if (status != RDC_CHECK_OK) return status;
        status = rdc_expect_ty(c, range, &integer, actual, TEXT("range start"));
        if (status != RDC_CHECK_OK) return status;
        status = rdc_expect_ty(c, range, &integer, limit, TEXT("range end"));
        if (status != RDC_CHECK_OK) return status;
        return rdc_expect_ty(c, span, &integer, ty, TEXT("range loop variable"));
    }
    const RdcTy list = {RDC_TY_LIST, .as.inner = ty};
    RdcCheckStatus status = rdc_check_expr_expected(c, iter, &list, &actual);
    if (status != RDC_CHECK_OK) return status;
    if (actual->kind == RDC_TY_LIST)
        return rdc_expect_ty(c, span, ty, actual->as.inner, TEXT("loop variable"));
    RdcText name = display(c, actual);
    return report(c, (RdcDiagnostic){
        .span = span, .code = TEXT("E0212"), .expected = TEXT("[T]"), .actual = name,
        .message = JOIN(c, TEXT("`for` needs a list, got "), name),
        .fix = TEXT("iterate a `[T]` value, or use `for i: i64 in a..b`")
    });
}

static RdcCheckStatus check_for(RdcChecker *c, const RdcStmt *stmt, BlockContext context) {
    const RdcTy *ty;
    RdcCheckStatus status = resolve_type(c, stmt->as.loop.type, &ty);
    if (status != RDC_CHECK_OK) return status;
    struct RdcCheckType *mark = c->types;
    status = check_iterator(c, stmt, ty);
    discard_types(c, mark);
    if (status != RDC_CHECK_OK) return status;

    /* The iterator sees the enclosing scope. The filter and body share
     * a single scope with the immutable loop variable. */
    if (!rdc_scopes_push(&c->scopes)) return RDC_CHECK_NO_MEMORY;
    RdcSpan span = rdc_range_span(stmt->range);
    status = declare_local(c, stmt->as.loop.name->as.text, ty, false, span);
    if (status == RDC_CHECK_OK && stmt->as.loop.filter)
        status = check_value(c, stmt->as.loop.filter, span, &boolean, TEXT("where clause"));
    if (status == RDC_CHECK_OK) {
        context.in_loop = true;
        bool ignored;
        status = check_block(c, stmt->as.loop.body, false, context, &ignored);
    }
    rdc_scopes_pop(&c->scopes);
    return status;
}

static RdcCheckStatus bind_pattern(RdcChecker *c, RdcSpan span, const RdcPayload *binding,
                                   const RdcTy *expected, RdcText what) {
    const RdcTy *ty;
    RdcCheckStatus status = resolve_type(c, binding->type, &ty);
    if (status != RDC_CHECK_OK) return status;
    status = rdc_expect_ty(c, span, expected, ty, what);
    if (status != RDC_CHECK_OK) return status;
    /* Even a mismatched annotation determines the name's type in this arm. */
    return declare_local(c, binding->name->as.text, ty, false, span);
}

static RdcCheckStatus result_pattern(RdcChecker *c, const RdcMatchArm *arm, const RdcTy *inner) {
    RdcSpan span = rdc_range_span(arm->pattern);
    RdcText name = arm->pattern.first->as.text;
    bool ok = equal(name, TEXT("Ok"));
    if (!ok && !equal(name, TEXT("Err"))) return report(c, (RdcDiagnostic){
        .span = span, .code = TEXT("E0215"),
        .message = JOIN(c, TEXT("`!T` is matched with `Ok` and `Err`, not `"), name, TEXT("`")),
        .fix = TEXT("use `Ok(value: T)` and `Err(error: Error)`")
    });
    /* Result patterns use only the first binding and permit renaming it. */
    if (arm->bindings)
        return bind_pattern(c, span, arm->bindings, ok ? inner : &error_type,
                            ok ? TEXT("Ok payload") : TEXT("Err payload"));
    if (ok && inner->kind == RDC_TY_VOID) return RDC_CHECK_OK;
    return report(c, (RdcDiagnostic){
        .span = span, .code = TEXT("E0214"),
        .message = ok ? TEXT("Ok payload must be typed") : TEXT("Err payload must be typed"),
        .fix = ok ? JOIN(c, TEXT("write `Ok(value: "), display(c, inner), TEXT(")`"))
                  : TEXT("write `Err(error: Error)`")
    });
}

static RdcCheckStatus enum_pattern(RdcChecker *c, const RdcMatchArm *arm,
                                   const RdcCheckedEnum *e) {
    RdcSpan span = rdc_range_span(arm->pattern);
    RdcText name = arm->pattern.first->as.text;
    size_t i = 0;
    while (i < e->variant_count && !equal(e->variants[i].name, name)) ++i;
    if (i == e->variant_count) return report(c, (RdcDiagnostic){
        .span = span, .code = TEXT("E0217"),
        .message = JOIN(c, TEXT("enum `"), e->ty.as.name, TEXT("` has no variant `"), name, TEXT("`")),
        .fix = TEXT("use one of the declared variants")
    });
    const RdcCheckedVariant *v = &e->variants[i];
    if (!v->payload_count) {
        if (!arm->bindings) return RDC_CHECK_OK;
        return report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0216"),
            .message = JOIN(c, TEXT("variant `"), name, TEXT("` has no payload")),
            .fix = JOIN(c, TEXT("write `"), name, TEXT("`"))
        });
    }
    if (!arm->bindings) return report(c, (RdcDiagnostic){
        .span = span, .code = TEXT("E0214"),
        .message = JOIN(c, TEXT("variant `"), name, TEXT("` needs a typed payload")),
        .fix = payload_fix(c, v, true)
    });
    if (field_count(arm->bindings) != v->payload_count) {
        char digits[sizeof(size_t) * CHAR_BIT + 1];
        snprintf(digits, sizeof digits, "%zu", v->payload_count);
        RdcText number = {digits, strlen(digits)};
        RdcCheckStatus status = report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0214"),
            .message = JOIN(c, TEXT("variant `"), name, TEXT("` has "), number, TEXT(" payload fields")),
            .fix = payload_fix(c, v, true)
        });
        if (status != RDC_CHECK_OK) return status;
    }
    /* After an arity error only the overlapping pairs are checked and bound. */
    const RdcPayload *b = arm->bindings;
    for (i = 0; b && i < v->payload_count; b = b->next, ++i) {
        const RdcBuiltinField *f = &v->payload[i];
        if (!equal(f->name, b->name->as.text)) {
            RdcCheckStatus status = report(c, (RdcDiagnostic){
                .span = span, .code = TEXT("E0214"),
                .message = JOIN(c, TEXT("payload field `"), f->name, TEXT("` expected, got `"),
                                b->name->as.text, TEXT("`")),
                .fix = JOIN(c, TEXT("bind `"), f->name, TEXT("`"))
            });
            if (status != RDC_CHECK_OK) return status;
        }
        RdcCheckStatus status = bind_pattern(c, span, b, f->ty, TEXT("match payload"));
        if (status != RDC_CHECK_OK) return status;
    }
    return RDC_CHECK_OK;
}

static RdcCheckStatus check_pattern(RdcChecker *c, const RdcMatchArm *arm, const RdcTy *ty,
                                    const RdcCheckedEnum *e) {
    RdcSpan span = rdc_range_span(arm->pattern);
    switch (arm->kind) {
    case RDC_PATTERN_WILDCARD:
        return RDC_CHECK_OK;
    case RDC_PATTERN_BOOL:
        return rdc_expect_ty(c, span, &boolean, ty, TEXT("match"));
    case RDC_PATTERN_VARIANT:
        if (rdc_ty_is_result(ty)) return result_pattern(c, arm, ty->as.inner);
        if (ty->kind == RDC_TY_ENUM) return e ? enum_pattern(c, arm, e) : RDC_CHECK_OK;
        return report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0218"),
            .message = JOIN(c, TEXT("cannot match on "), display(c, ty)),
            .fix = TEXT("match an enum, `bool`, or `!T` value")
        });
    }
    return RDC_CHECK_UNIMPLEMENTED;
}

/* A recognized name counts even if its payload was ill-typed. Preserve
 * declaration order, including repeated names in the missing-arm list. */
static RdcCheckStatus check_exhaustive(RdcChecker *c, const RdcStmt *stmt, const RdcTy *ty,
                                       const RdcCheckedEnum *e) {
    if (!e && ty->kind != RDC_TY_BOOL && !rdc_ty_is_result(ty)) return RDC_CHECK_OK;
    size_t count = e ? e->variant_count : 2;
    if (!count) return RDC_CHECK_OK;
    if (count > SIZE_MAX / sizeof(RdcText) / 2) return RDC_CHECK_NO_MEMORY;
    RdcText *parts = malloc(2 * count * sizeof *parts);
    if (!parts) return RDC_CHECK_NO_MEMORY;
    size_t n = 0;
    for (size_t i = 0; i < count; ++i) {
        RdcText needed;
        if (e) needed = e->variants[i].name;
        else if (ty->kind == RDC_TY_BOOL) needed = i ? TEXT("false") : TEXT("true");
        else needed = i ? TEXT("Err") : TEXT("Ok");
        const RdcMatchArm *a = stmt->as.match.arms;
        for (; a; a = a->next) {
            const RdcToken *p = a->pattern.first;
            if (ty->kind == RDC_TY_BOOL) {
                if (p->kind == (i ? RDC_FALSE : RDC_TRUE)) break;
            } else if (a->kind == RDC_PATTERN_VARIANT && equal(p->as.text, needed)) break;
        }
        if (a) continue;
        if (n) parts[n++] = TEXT(", ");
        parts[n++] = needed;
    }
    RdcText missing = n ? join(c, parts, n) : (RdcText){0};
    free(parts);
    if (!n) return RDC_CHECK_OK;
    return report(c, (RdcDiagnostic){
        .span = rdc_range_span(stmt->range), .code = TEXT("E0219"),
        .message = JOIN(c, TEXT("non-exhaustive match; missing "), missing),
        .fix = JOIN(c, TEXT("add arms for "), missing)
    });
}

static RdcCheckStatus check_stmt(RdcChecker *c, const RdcStmt *stmt, BlockContext context,
                                 bool *returns);

static RdcCheckStatus check_match(RdcChecker *c, const RdcStmt *stmt, BlockContext context,
                                  bool *returns) {
    const RdcTy *ty;
    RdcCheckStatus status = rdc_check_expr(c, stmt->as.match.value, &ty);
    if (status != RDC_CHECK_OK) return status;
    const RdcCheckedEnum *e = ty->kind == RDC_TY_ENUM ? find_enum(c, ty->as.name) : NULL;
    bool wildcard = false;
    /* All arm bodies must return, independently of exhaustiveness. This
     * includes the reference's vacuously true result for an empty match. */
    *returns = true;
    for (const RdcMatchArm *a = stmt->as.match.arms; a; a = a->next) {
        if (!rdc_scopes_push(&c->scopes)) return RDC_CHECK_NO_MEMORY;
        if (a->kind == RDC_PATTERN_WILDCARD) wildcard = true;
        status = check_pattern(c, a, ty, e);
        bool branch;
        if (status == RDC_CHECK_OK) {
            status = a->block ? check_block(c, a->block, false, context, &branch)
                              : check_stmt(c, a->statement, context, &branch);
        }
        rdc_scopes_pop(&c->scopes);
        if (status != RDC_CHECK_OK) return status;
        if (!branch) *returns = false;
    }
    return wildcard ? RDC_CHECK_OK : check_exhaustive(c, stmt, ty, e);
}

static RdcCheckStatus check_stmt(RdcChecker *c, const RdcStmt *stmt, BlockContext context,
                                 bool *returns) {
    RdcSpan span = rdc_range_span(stmt->range);
    const RdcTy *ty;
    RdcCheckStatus status;
    *returns = false;
    switch (stmt->kind) {
    case RDC_STMT_LET:
    case RDC_STMT_VAR:
        status = resolve_type(c, stmt->as.binding.type, &ty);
        if (status != RDC_CHECK_OK) return status;
        status = check_value(c, stmt->as.binding.value, span, ty, TEXT("binding"));
        if (status != RDC_CHECK_OK) return status;
        return declare_local(c, stmt->as.binding.name->as.text, ty,
                             stmt->kind == RDC_STMT_VAR, span);
    case RDC_STMT_ASSIGN:
        status = check_lvalue(c, stmt->as.assign.target, &ty);
        if (status != RDC_CHECK_OK) return status;
        return check_value(c, stmt->as.assign.value, span, ty, TEXT("assignment"));
    case RDC_STMT_RETURN:
        *returns = true;
        return check_return(c, stmt->as.expr, span);
    case RDC_STMT_BREAK:
    case RDC_STMT_CONTINUE:
        if (context.in_loop) return RDC_CHECK_OK;
        return report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0211"),
            .message = TEXT("`break`/`continue` used outside a loop"),
            .fix = TEXT("move this inside `for` or `while`")
        });
    case RDC_STMT_IF:
        return check_if(c, stmt, context, returns);
    case RDC_STMT_WHILE: {
        status = check_value(c, stmt->as.control.condition, span, &boolean, TEXT("while condition"));
        if (status != RDC_CHECK_OK) return status;
        context.in_loop = true;
        bool ignored;
        return check_block(c, stmt->as.control.body, true, context, &ignored);
    }
    case RDC_STMT_FOR:
        return check_for(c, stmt, context);
    case RDC_STMT_MATCH:
        return check_match(c, stmt, context, returns);
    case RDC_STMT_EXPR:
        status = rdc_check_expr(c, stmt->as.expr, &ty);
        if (status != RDC_CHECK_OK) return status;
        if (context.repl_main && !c->scopes.depth) c->last_expr_ty = ty;
        else if (rdc_ty_is_result(ty)) return report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0213"),
            .message = JOIN(c, TEXT("unused `"), display(c, ty), TEXT("` value")),
            .fix = TEXT("consume it with `?`, `match`, or `return`")
        });
        return RDC_CHECK_OK;
    default:
        return RDC_CHECK_UNIMPLEMENTED;
    }
}

static RdcCheckStatus check_block(RdcChecker *c, const RdcBlock *block, bool new_scope,
                                  BlockContext context, bool *returns) {
    if (new_scope && !rdc_scopes_push(&c->scopes)) return RDC_CHECK_NO_MEMORY;
    RdcCheckStatus status = RDC_CHECK_OK;
    *returns = false;
    for (const RdcStmt *s = block->statements; s; s = s->next) {
        bool statement_returns;
        status = check_stmt(c, s, context, &statement_returns);
        if (status != RDC_CHECK_OK) break;
        /* Keep checking even after a statement that always returns. */
        if (statement_returns) *returns = true;
    }
    if (new_scope) rdc_scopes_pop(&c->scopes);
    return status;
}

static RdcCheckStatus check_fn(RdcChecker *c, const RdcItem *fn, bool repl_main) {
    /* Resolve the original annotations again with all declarations visible.
     * A later function of the same name may have replaced its signature. */
    RdcCheckStatus status = resolve_type(c, fn->as.function.ret, &c->current_ret);
    if (status != RDC_CHECK_OK) return status;
    for (const RdcField *p = fn->as.function.params; p; p = p->next) {
        const RdcTy *ty;
        status = resolve_type(c, p->type, &ty);
        if (status != RDC_CHECK_OK) return status;
        status = declare_local(c, p->name->as.text, ty, false, p->name->span);
        if (status != RDC_CHECK_OK) return status;
    }
    const RdcBlock *body = fn->as.function.body;
    bool returns;
    status = check_block(c, body, false, (BlockContext){.repl_main = repl_main}, &returns);
    if (status != RDC_CHECK_OK || returns || implicit_return(c->current_ret)) return status;
    RdcText ret = display(c, c->current_ret);
    return report(c, (RdcDiagnostic){
        .span = rdc_range_span(body->range), .code = TEXT("E0208"),
        .message = JOIN(c, TEXT("function `"), fn->name->as.text, TEXT("` must return "), ret),
        .fix = JOIN(c, TEXT("add `return ...` with a value of type "), ret)
    });
}

static RdcCheckStatus check_main(RdcChecker *c, const RdcItem *fn) {
    RdcSpan span = rdc_range_span(fn->range);
    if (fn->as.function.params) {
        RdcCheckStatus status = report(c, (RdcDiagnostic){
            .span = span, .code = TEXT("E0205"), .message = TEXT("`main` takes no parameters"),
            .fix = TEXT("use `env.args()` to read command-line arguments")
        });
        if (status != RDC_CHECK_OK) return status;
    }
    const RdcTy *ret;
    RdcCheckStatus status = resolve_type(c, fn->as.function.ret, &ret);
    if (status != RDC_CHECK_OK || implicit_return(ret)) return status;
    return report(c, (RdcDiagnostic){
        .span = span, .code = TEXT("E0206"),
        .message = TEXT("`main` must return `void` or `!void`"),
        .fix = TEXT("change the return type to `!void`")
    });
}

static RdcCheckStatus check_functions(RdcChecker *c, const RdcItem *items, bool repl) {
    bool has_main = false;
    for (const RdcItem *fn = items; fn; fn = fn->next) {
        if (fn->kind != RDC_ITEM_FN) continue;
        struct RdcCheckType *mark = c->types;
        bool main = equal(fn->name->as.text, TEXT("main"));
        if (main) {
            has_main = true;
            RdcCheckStatus status = check_main(c, fn);
            if (status != RDC_CHECK_OK) return status;
        }
        RdcCheckStatus status = check_fn(c, fn, repl && main);
        rdc_scopes_free(&c->scopes);
        c->current_ret = NULL;
        if (status != RDC_CHECK_OK) return status;
        if (!(repl && main)) discard_types(c, mark);
    }
    if (has_main) return RDC_CHECK_OK;
    return report(c, (RdcDiagnostic){
        .span = {{0, 1, 1}, {0, 1, 1}}, .code = TEXT("E0207"),
        .message = TEXT("missing `main`"), .fix = TEXT("add `fn main() -> !void { ... }`")
    });
}

static RdcCheckStatus run_checker(RdcChecker *c, const RdcParsedProgram *program,
                                  bool bodies, bool repl) {
    if (program->errors) return RDC_CHECK_UNIMPLEMENTED;
    RdcChecker next = {.file = c->file};
    RdcCheckStatus status = collect_builtins(&next, program->items);
    for (const RdcItem *item = program->items; item && status == RDC_CHECK_OK; item = item->next)
        status = collect_item(&next, item);
    if (bodies && status == RDC_CHECK_OK) status = check_functions(&next, program->items, repl);
    if (status != RDC_CHECK_OK) {
        rdc_checker_free(&next);
        return status;
    }
    rdc_checker_free(c);
    *c = next;
    return RDC_CHECK_OK;
}

RdcCheckStatus rdc_checker_collect(RdcChecker *c, const RdcParsedProgram *program) {
    return run_checker(c, program, false, false);
}

RdcCheckStatus rdc_check_program(RdcChecker *c, const RdcParsedProgram *program, bool repl) {
    return run_checker(c, program, true, repl);
}
