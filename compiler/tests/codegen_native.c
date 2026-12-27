#include "../codegen_native.h"

#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef RDC_SCALAR_ALLOC_TEST
static size_t attempts, fail_at;
void *test_realloc(void *ptr, size_t size);
void *test_realloc(void *ptr, size_t size) {
    if (++attempts == fail_at) return NULL;
    return realloc(ptr, size);
}
#define RDC_CODEGEN_REALLOC test_realloc
#endif
/* Use the same internal f64 writer the full emitter will pass. */
#include "../codegen.c"

static RdcEmitter g;
static RdcCode value;
static RdcNativeKind kind;
static size_t lookups;

typedef struct Binding {
    RdcText name;
    RdcNativeKind type;
    const struct Binding *parent;
} Binding;

static RdcNativeKind lookup(void *data, RdcText name) {
    lookups++;
    for (const Binding *b = data; b; b = b->parent)
        if (b->name.len == name.len && !memcmp(b->name.data, name.data, name.len))
            return b->type; /* NONE also shadows outer names. */
    return RDC_NATIVE_NONE;
}

static Binding x = {{"x", 1}, RDC_NATIVE_I64, NULL};
static Binding f = {{"f", 1}, RDC_NATIVE_F64, &x};
static Binding flag = {{"flag", 4}, RDC_NATIVE_BOOL, &f};
static RdcNativeContext scope = {.unbox = true, .native = lookup, .data = &flag};
static const RdcScalarContext ctx = {.scope = &scope, .floating = floating};

static void clear(void) {
    rdc_code_free(&g.statements);
    rdc_code_free(&value);
    g.tmp = 0;
}

static void equal(const RdcCode *code, const char *expected) {
    assert(code->len == strlen(expected));
    if (code->data) assert(!memcmp(code->data, expected, code->len + 1));
    else assert(!code->len);
}

static RdcEmitStatus emit_in(const char *src, const RdcScalarContext *context, bool either) {
    RdcLexed l;
    RdcParsedExpr parsed;
    assert(rdc_lex(src, strlen(src), &l) == RDC_LEX_OK && !l.error_count);
    assert(rdc_parse_expression(&l, &parsed) == RDC_PARSE_OK);
    assert(!parsed.error.code.data && parsed.root);
    RdcEmitStatus status = either
        ? rdc_emit_scalar_or_boxed(&g, context, parsed.root, &value, &kind)
        : rdc_emit_native_scalar(&g, context, parsed.root, &value, &kind);
    rdc_expr_free(&parsed);
    rdc_lex_free(&l);
    return status;
}

static RdcEmitStatus emit(const char *src) {
    return emit_in(src, &ctx, false);
}

static void simple(const char *src, RdcNativeKind want, const char *expected) {
    assert(emit(src) == RDC_EMIT_OK && kind == want);
    assert(!g.statements.len && !g.tmp);
    equal(&value, expected);
    clear();
}

static void exact(void) {
    simple("9223372036854775807", RDC_NATIVE_I64, "9223372036854775807");
    simple("(((x)))", RDC_NATIVE_I64, "_nv_x");
    simple("0.00001", RDC_NATIVE_F64, "1e-5");
    simple("10000000000000000.0", RDC_NATIVE_F64, "1e16");
    simple("-f", RDC_NATIVE_F64, "(-(_nv_f))");
    simple("f + 1.0 * f", RDC_NATIVE_F64, "((_nv_f) + (((1.0) * (_nv_f))))");
    simple("(f - 2.0) / f", RDC_NATIVE_F64, "((((_nv_f) - (2.0))) / (_nv_f))");
    simple("!(flag == !true)", RDC_NATIVE_BOOL, "(!(_nv_flag == (!(1))))");
    simple("false != true", RDC_NATIVE_BOOL, "0 != 1");
    simple("x < 0", RDC_NATIVE_BOOL, "_nv_x < 0");
    simple("x <= 1", RDC_NATIVE_BOOL, "_nv_x <= 1");
    simple("f > 0.0", RDC_NATIVE_BOOL, "_nv_f > 0.0");
    simple("f >= 1.0", RDC_NATIVE_BOOL, "_nv_f >= 1.0");
    /* The reference elides source groups even in nested comparisons. */
    simple("(x < 3) == true", RDC_NATIVE_BOOL, "_nv_x < 3 == 1");

    g.tmp = 9;
    assert(emit("-((x + 2) * x) / (x - 3) % 5 == 0") == RDC_EMIT_OK);
    assert(kind == RDC_NATIVE_BOOL && g.tmp == 15);
    equal(&value, "_n15 == 0");
    equal(&g.statements,
          "    int64_t _n10;\n"
          "    if (__builtin_add_overflow(_nv_x, 2, &_n10)) rd_abort(\"integer overflow\");\n"
          "    int64_t _n11;\n"
          "    if (__builtin_mul_overflow(_n10, _nv_x, &_n11)) rd_abort(\"integer overflow\");\n"
          "    if ((_n11) == INT64_MIN) rd_abort(\"integer overflow\");\n"
          "    int64_t _n12 = -(_n11);\n"
          "    int64_t _n13;\n"
          "    if (__builtin_sub_overflow(_nv_x, 3, &_n13)) rd_abort(\"integer overflow\");\n"
          "    if ((_n13) == 0) rd_abort(\"division by zero\");\n"
          "    if ((_n12) == INT64_MIN && (_n13) == -1) rd_abort(\"integer overflow\");\n"
          "    int64_t _n14 = (_n12) / (_n13);\n"
          "    if ((5) == 0) rd_abort(\"division by zero\");\n"
          "    if ((_n14) == INT64_MIN && (5) == -1) rd_abort(\"integer overflow\");\n"
          "    int64_t _n15 = (_n14) % (5);\n");
    clear();
}

static void prefix(void) {
    g.tmp = 7;
    assert(rdc_code_append(&g.statements, (RdcText){"pre", 3}) == RDC_EMIT_OK);
    assert(rdc_code_append(&value, (RdcText){"out", 3}) == RDC_EMIT_OK);
}

static void unchanged(void) {
    assert(kind == RDC_NATIVE_NONE && g.tmp == 7);
    equal(&g.statements, "pre");
    equal(&value, "out");
}

static void fallback(void) {
    prefix();
    lookups = 0;
    assert(emit("flag || (x / 0 == 0)") == RDC_EMIT_UNSUPPORTED);
    assert(emit("flag && unknown") == RDC_EMIT_UNSUPPORTED);
    assert(!lookups);
    unchanged();
    const char *cases[] = {
        "unknown", "x.y", "f(x)", "foo()?", "xs[2]", "[1]", "{}", "S { x: 3 }",
        "1s", "\"txt\"", "1 + 2.0", "false + true", "!x", "!f", "-flag", "f % f",
        "(x + 1) / call()", "(-x == 2) == (flag && true)", "(x * x) != (f + f)",
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        assert(emit(cases[i]) == RDC_EMIT_UNSUPPORTED);
        unchanged();
    }
    RdcExpr bad = {.kind = RDC_EXPR_UNARY};
    assert(rdc_emit_native_scalar(&g, &ctx, &bad, &value, &kind) == RDC_EMIT_INVALID_ARGUMENT);
    assert(rdc_emit_native_scalar(&g, &ctx, NULL, &value, &kind) == RDC_EMIT_INVALID_ARGUMENT);
    assert(rdc_emit_native_scalar(&g, &ctx, &bad, &g.statements, &kind) == RDC_EMIT_INVALID_ARGUMENT);
    RdcToken token = {.kind = RDC_FLOAT, .as.floating = INFINITY};
    RdcExpr atom_expr = {.kind = RDC_EXPR_ATOM, .range = {&token, &token}};
    assert(rdc_emit_native_scalar(&g, &ctx, &atom_expr, &value, &kind) == RDC_EMIT_UNSUPPORTED);
    token.as.floating = DBL_TRUE_MIN;
    assert(rdc_emit_native_scalar(&g, NULL, &atom_expr, &value, &kind) == RDC_EMIT_UNSUPPORTED);
    unchanged();
    assert(rdc_emit_native_scalar(&g, &ctx, &atom_expr, &value, &kind) == RDC_EMIT_OK);
    equal(&value, "out5e-324");
    clear();

    g.tmp = UINT32_MAX - 1;
    assert(emit("x * x + 1") == RDC_EMIT_NO_MEMORY);
    assert(g.tmp == UINT32_MAX - 1 && !value.len && !g.statements.len && kind == RDC_NATIVE_NONE);
    assert(emit("x + 1") == RDC_EMIT_OK && g.tmp == UINT32_MAX);
    equal(&value, "_n4294967295");
    clear();
}

static void sibling_scopes(void) {
    /* The frozen emitter keeps a stale native v in the second branch.
     * The caller here installs just the binding visible at each use. */
    const char src[] =
        "fn main() -> !void {\n"
        "  if true { let v: bool = json.parse<bool>(\"true\")?\n print(json.stringify(v)) }\n"
        "  if true { let v: [i64] = json.parse<[i64]>(\"[7]\")?\n print(json.stringify(v)) }\n"
        "}";
    RdcLexed l;
    RdcParsedProgram p;
    assert(rdc_lex(src, strlen(src), &l) == RDC_LEX_OK && !l.error_count);
    assert(rdc_parse_program(&l, &p) == RDC_PARSE_OK && !p.errors);
    const RdcStmt *first = p.items->as.function.body->statements;
    for (const RdcStmt *s = first; s; s = s->next) {
        const RdcStmt *let = s->as.control.body->statements;
        const RdcExpr *arg = let->next->as.expr->as.sequence.args->value->as.sequence.args->value;
        Binding v = {let->as.binding.name->as.text, rdc_native_local(&scope, let->as.binding.type),
                     &flag};
        scope.data = &v;
        RdcEmitStatus status = rdc_emit_native_scalar(&g, &ctx, arg, &value, &kind);
        if (s == first) {
            assert(status == RDC_EMIT_OK && kind == RDC_NATIVE_BOOL);
            equal(&value, "_nv_v");
        } else {
            assert(status == RDC_EMIT_UNSUPPORTED && kind == RDC_NATIVE_NONE && !value.len);
        }
        clear();
        scope.data = &flag;
    }
    scope.unbox = false;
    const RdcStmt *binding = first->as.control.body->statements;
    Binding retained = {{"flag", 4}, rdc_native_local(&scope, binding->as.binding.type), &flag};
    scope.data = &retained;
    assert(emit("flag") == RDC_EMIT_UNSUPPORTED); /* snapshot keeps a boxed local */
    simple("x", RDC_NATIVE_I64, "_nv_x"); /* native parameter remains accessible */
    scope = (RdcNativeContext){.unbox = true, .native = lookup, .data = &flag};
    rdc_program_free(&p);
    rdc_lex_free(&l);
}

typedef struct {
    bool shadowed;
    size_t fallbacks;
    RdcEmitStatus failure;
} Fixture;

static bool named(RdcText name, const char *s) {
    return name.len == strlen(s) && !memcmp(name.data, s, name.len);
}

static const RdcNativeSig *signature(void *data, RdcText name) {
    const Fixture *fixture = data;
    static RdcNativeKind params[] = {RDC_NATIVE_I64, RDC_NATIVE_BOOL};
    static const RdcNativeSig id = {.params = params, .count = 1,
        .ret_native = RDC_NATIVE_I64, .native_abi = true};
    static const RdcNativeSig pick = {.params = params, .count = 2,
        .ret_native = RDC_NATIVE_I64, .native_abi = true};
    static const RdcNativeSig zero = {.ret_native = RDC_NATIVE_I64, .native_abi = true};
    static const RdcNativeSig boxed = {.ret_native = RDC_NATIVE_I64};
    static const RdcNativeSig result = {.ret_result = true};
    static const RdcNativeSig nothing = {.native_abi = true, .ret_void = true};
    if (named(name, "id")) return fixture->shadowed ? NULL : &id;
    if (named(name, "pick")) return &pick;
    if (named(name, "zero")) return &zero;
    if (named(name, "boxed")) return &boxed;
    if (named(name, "result")) return &result;
    if (named(name, "nothing")) return &nothing;
    return NULL;
}

static RdcNativeKind field(void *data, const RdcExpr *base, RdcText member, size_t *offset) {
    (void)data;
    if (!named(base->range.first->as.text, "row")) return RDC_NATIVE_NONE;
    if (named(member, "n")) { *offset = 10; return RDC_NATIVE_I64; }
    if (named(member, "score")) { *offset = 1; return RDC_NATIVE_F64; }
    if (named(member, "flag")) { *offset = 2; return RDC_NATIVE_BOOL; }
    return RDC_NATIVE_NONE;
}

static RdcEmitStatus fallback_value(void *data, RdcEmitter *emitter,
                                    const RdcExpr *expr, RdcCode *out) {
    Fixture *fixture = data;
    if (expr->kind == RDC_EXPR_ATOM && named(expr->range.first->as.text, "row"))
        return rdc_emit_boxed(emitter, expr, out);
    /* Sentinel for an external boxed emitter. Check that a failed attempt
     * cannot leak its prelude or temporary number into this callback. */
    fixture->fallbacks++;
    assert(emitter->tmp == 7);
    equal(&emitter->statements, "pre");
    equal(out, "out");
    emitter->tmp++;
    TRY(literal(&emitter->statements, " boxed;"));
    TRY(literal(out, "result"));
    return fixture->failure;
}

static void calls(void) {
    Fixture fixture = {0};
    RdcScalarContext c = {.scope = &scope, .floating = floating, .data = &fixture,
                          .function = signature, .field = field, .boxed = fallback_value};
    assert(emit_in("pick(id(zero()), row.flag)", &c, true) == RDC_EMIT_OK);
    assert(!fixture.fallbacks && kind == RDC_NATIVE_I64);
    equal(&value, "rd_impl_pick(rd_impl_id(rd_impl_zero()), row.as.st->fields[2].as.b)");
    clear();
    assert(emit_in("row.n", &c, false) == RDC_EMIT_OK && kind == RDC_NATIVE_I64);
    equal(&value, "row.as.st->fields[10].as.i");
    clear();
    assert(emit_in("row.score", &c, false) == RDC_EMIT_OK && kind == RDC_NATIVE_F64);
    equal(&value, "row.as.st->fields[1].as.f");
    clear();
    const char *decline[] = {
        "unknown()", "main()", "id()", "zero(1)", "id(x, 2)", "pick(x)", "id(f)",
        "nothing()", "result()", "boxed()", "(id)(x)", "row.id(x)", "xs[id(1)]",
        "id(xs[x])", "row.text", "id(x).n", "row[0].n", "flag && id(x) == 0",
        "pick(x + 1, unknown())", "pick(id(x + 1), id(1))", "id(result()?)"
    };
    prefix();
    for (size_t i = 0; i < sizeof decline / sizeof *decline; i++) {
        assert(emit_in(decline[i], &c, false) == RDC_EMIT_UNSUPPORTED);
        unchanged();
    }
    fixture.shadowed = true; /* a local named rd_impl_id blocks this helper */
    assert(emit_in("id(x)", &c, false) == RDC_EMIT_UNSUPPORTED);
    fixture.shadowed = false;
    scope.unbox = false;
    Binding saved = {{"v", 1}, RDC_NATIVE_NONE, &flag};
    scope.data = &saved;
    assert(emit_in("id(v)", &c, false) == RDC_EMIT_UNSUPPORTED);
    assert(!fixture.fallbacks);
    fixture.failure = RDC_EMIT_NO_MEMORY;
    assert(emit_in("pick(x + 1, v)", &c, true) == RDC_EMIT_NO_MEMORY);
    unchanged();
    fixture.failure = RDC_EMIT_OK;
    assert(emit_in("pick(x + 1, v)", &c, true) == RDC_EMIT_OK);
    assert(kind == RDC_NATIVE_NONE && fixture.fallbacks == 2 && g.tmp == 8);
    equal(&g.statements, "pre boxed;");
    equal(&value, "outresult");
    clear();
    assert(emit_in("id(x)", &c, false) == RDC_EMIT_OK); /* retained local, native param */
    equal(&value, "rd_impl_id(_nv_x)");
    clear();
    scope.data = &flag;
    scope.unbox = true;
    g.tmp = UINT32_MAX - 2;
    assert(emit_in("id(x) / id(x)", &c, true) == RDC_EMIT_NO_MEMORY);
    assert(!g.statements.len && !value.len && !kind && g.tmp == UINT32_MAX - 2);
    clear();

    /* Stack growth while a call is awaiting its child. */
    char src[1000] = "x";
    for (int i = 0; i < 80; i++) {
        memmove(src + 3, src, strlen(src) + 1);
        memcpy(src, "id(", 3);
        strcat(src, ")");
    }
    assert(emit_in(src, &c, false) == RDC_EMIT_OK);
    assert(value.len == 80 * strlen("rd_impl_id()") + strlen("_nv_x"));
    clear();
}

static void chains(void) {
    enum { COUNT = 20000 };
    static char src[2 * COUNT + 2];
    for (size_t i = 0; i < sizeof src - 1; ++i) src[i] = i % 2 ? '+' : 'x';
    assert(emit(src) == RDC_EMIT_OK && kind == RDC_NATIVE_I64 && g.tmp == COUNT);
    equal(&value, "_n20000");
    assert(strstr(g.statements.data, "__builtin_add_overflow(_n19999, _nv_x, &_n20000)"));
    clear();
    for (size_t i = 0; i < sizeof src - 1; i += 2) src[i] = 'f';
    assert(emit(src) == RDC_EMIT_OK && kind == RDC_NATIVE_F64 && !g.tmp);
    assert(value.len == COUNT * (sizeof("(() + (_nv_f))") - 1) + 5);
    clear();
    src[2 * COUNT] = 'x';
    prefix();
    assert(emit(src) == RDC_EMIT_UNSUPPORTED);
    unchanged();
    clear();
}

#ifdef RDC_SCALAR_ALLOC_TEST
static void failures(void) {
    Fixture fixture = {0};
    RdcScalarContext c = {.scope = &scope, .data = &fixture, .function = signature,
                          .field = field, .boxed = fallback_value};
    const char *calls_src =
        "pick(-id(row.n) / id(x + 1), id(id(id(id(id(id(id(id(id(id(id(id(id(id(id(x"
        "))))))))))))))) > 0)";
    for (size_t i = 1; ; i++) {
        prefix();
        attempts = 0;
        fail_at = i;
        RdcEmitStatus status = emit_in(calls_src, &c, true);
        fail_at = 0;
        assert(!fixture.fallbacks);
        if (status == RDC_EMIT_OK) {
            assert(attempts == i - 1 && attempts >= 4 && kind == RDC_NATIVE_I64);
            printf("%zu call allocation failures verified\n", attempts);
            clear();
            break;
        }
        assert(status == RDC_EMIT_NO_MEMORY);
        unchanged();
        assert(emit_in(calls_src, &c, true) == RDC_EMIT_OK && kind == RDC_NATIVE_I64);
        clear();
    }
    const char *src = "(x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x > 0)"
                      " == (f+f+f+f+f+f+f+f+f+f+f+f+f+f+f+0.5 > 1.0)";
    for (size_t i = 1; ; i++) {
        prefix();
        attempts = 0;
        fail_at = i;
        RdcEmitStatus status = emit(src);
        fail_at = 0;
        if (status == RDC_EMIT_OK) {
            assert(attempts == i - 1 && attempts >= 8);
            assert(kind == RDC_NATIVE_BOOL && g.tmp == 40);
            printf("%zu allocation failures verified\n", attempts);
            clear();
            return;
        }
        assert(status == RDC_EMIT_NO_MEMORY);
        unchanged();
        assert(emit(src) == RDC_EMIT_OK && kind == RDC_NATIVE_BOOL && g.tmp == 40);
        clear();
    }
}
#endif

int main(void) {
    exact();
    fallback();
    sibling_scopes();
    calls();
    chains();
#ifdef RDC_SCALAR_ALLOC_TEST
    failures();
#endif
    return 0;
}
