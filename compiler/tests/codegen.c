/* Test the emitter in isolation, including every failed allocation on a
 * successful path. The differential probe links the ordinary translation unit. */
#include "../codegen.h"

#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static size_t attempts, fail_at;

static void *test_realloc(void *ptr, size_t size) {
    if (++attempts == fail_at) return NULL;
    return realloc(ptr, size);
}

#define RDC_CODEGEN_REALLOC test_realloc
#include "../codegen.c"

#define TEXT(s) ((RdcText){(s), sizeof(s) - 1})

static void check(const RdcCode *code, RdcText expected) {
    assert(code->len == expected.len);
    assert(code->data && !code->data[code->len]);
    assert(!memcmp(code->data, expected.data, expected.len));
}

static void buffers(void) {
    RdcCode out = {0};
    assert(rdc_code_append(&out, (RdcText){0}) == RDC_EMIT_OK);
    check(&out, TEXT(""));
    assert(rdc_code_append(&out, TEXT("x.")) == RDC_EMIT_OK);
    assert(rdc_emit_identifier(&out, TEXT("pkg.a.b_1")) == RDC_EMIT_OK);
    assert(rdc_escape_c(&out, TEXT("\\\"\n\t\r\1🐎\2\0x")) == RDC_EMIT_OK);
    assert(rdc_code_append(&out, (RdcText){"", SIZE_MAX}) == RDC_EMIT_NO_MEMORY);
    assert(rdc_escape_c(&out, (RdcText){NULL, 3}) == RDC_EMIT_INVALID_ARGUMENT);
    check(&out, TEXT("x.pkg_a_b_1\\\\\\\"\\n\\t\\r{🐎}\0x"));
    rdc_code_free(&out);
    assert(!out.data && !out.capacity && !out.len);
    rdc_code_free(&out);
    fail_at = attempts + 1;
    assert(rdc_escape_c(&out, TEXT("a\"b")) == RDC_EMIT_NO_MEMORY);
    assert(!out.data && !out.capacity && !out.len);
    fail_at = 0;
}

static RdcEmitStatus emit(RdcEmitter *g, RdcText src, RdcCode *out) {
    RdcLexed lexed;
    RdcParsedExpr parsed;
    assert(rdc_lex(src.data, src.len, &lexed) == RDC_LEX_OK && !lexed.error_count);
    assert(rdc_parse_expression(&lexed, &parsed) == RDC_PARSE_OK);
    assert(parsed.root && !parsed.error.code.data);
    RdcEmitStatus status = rdc_emit_boxed(g, parsed.root, out);
    rdc_expr_free(&parsed);
    rdc_lex_free(&lexed);
    return status;
}

static bool boxed_function(const void *context, RdcText name, size_t arity) {
    return name.len == 1 && name.data[0] == 'f' && arity == *(const size_t *)context;
}

static void calls(void) {
    size_t arity = 2;
    RdcEmitter g = {.is_boxed_fn = boxed_function, .context = &arity};
    RdcCode v = {0};
    const struct { RdcText src, expected; } examples[] = {
        {TEXT("print(str(f(x, y,)))"), TEXT("rd_print(rd_str_of(rd_fn_f(x, y)))")},
        {TEXT("env.get(k)"), TEXT("rd_env_get(k)")},
        {TEXT("env.get_or(k, d)"), TEXT("rd_env_get_or(k, d)")},
        {TEXT("m.get_or(k, d)"), TEXT("rd_map_get_or(m, k, d)")},
        {TEXT("m.set(k, v)"), TEXT("rd_map_set(m, k, v)")},
        {TEXT("m.set(k, x + y)"), TEXT("rd_map_set(m, k, rd_add(x, y))")},
        {TEXT("m.keys().get(i)"), TEXT("rd_list_get_ok(rd_map_keys(m), i)")},
        {TEXT("xs.push(f(x, y))"), TEXT("rd_list_push(xs, rd_fn_f(x, y))")},
        {TEXT("fs.write(p, s)"), TEXT("rd_fs_write(p, s)")},
        {TEXT("proc.run(xs)"), TEXT("rd_proc_run(xs)")},
        {TEXT("http.get(u)"), TEXT("rd_http_get(u)")},
        {TEXT("http.post_timeout(u, b, d)"), TEXT("rd_http_post_timeout(u, b, d)")},
        {TEXT("time.now_ms()"), TEXT("rd_time_now_ms()")},
        {TEXT("s.replace(a, b).slice(z, y)"), TEXT("rd_list_slice(rd_str_replace(s, a, b), z, y)")},
        {TEXT("s.split(\"a\0b\").join(d)"),
         TEXT("rd_str_join(rd_str_split(s, rd_str_static(\"a\0b\", 3)), d)")},
    };
    for (size_t i = 0; i < sizeof examples / sizeof examples[0]; ++i) {
        assert(emit(&g, examples[i].src, &v) == RDC_EMIT_OK);
        check(&v, examples[i].expected);
        rdc_code_free(&v);
    }
    assert(!g.statements.len && !g.tmp);
    assert(rdc_code_append(&v, TEXT("prefix")) == RDC_EMIT_OK);
    RdcText unsupported[] = {
        TEXT("native(x)"), TEXT("Variant(x)"), TEXT("f(x)"), TEXT("f(a: x, b: y)"),
        TEXT("f<T>(x, y)"), TEXT("(f)(x, y)"), TEXT("f(x, y)()"), TEXT("print()"),
        TEXT("str(x, y)"), TEXT("s.len(x)"), TEXT("Ok(x)"), TEXT("Err(e)"),
        TEXT("Error(msg)"), TEXT("i64.parse(s)?"), TEXT("json.parse<i64>(s)"),
        TEXT("json.stringify(x)"), TEXT("task.spawn(f, x)"), TEXT("task.join(t)"),
        TEXT("task.map(xs, f, n)"), TEXT("xs.sort()"), TEXT("xs.sort_by(f)"),
        TEXT("m.set(k, m.get_or(k, z) + x)"), TEXT("o.other(x)"),
        TEXT("f(x && y, native(t))"), TEXT("unknown().replace(str(x || y), s)"),
    };
    for (size_t i = 0; i < sizeof unsupported / sizeof unsupported[0]; ++i) {
        assert(emit(&g, unsupported[i], &v) == RDC_EMIT_UNSUPPORTED);
        check(&v, TEXT("prefix"));
        assert(!g.tmp && !g.statements.len);
    }
    arity = 0;
    assert(emit(&g, TEXT("f()"), &v) == RDC_EMIT_OK);
    check(&v, TEXT("prefixrd_fn_f()"));
    rdc_code_free(&v);
    rdc_code_free(&g.statements);
}

static void large_calls(void) {
    enum { count = 20000 };
    size_t arity = count;
    RdcEmitter g = {.is_boxed_fn = boxed_function, .context = &arity};
    RdcCode v = {0};
    static char src[1 + count * (sizeof(".replace(x,y)") - 1)];
    src[0] = 's';
    size_t len = 1;
    for (size_t i = 0; i < count; ++i) {
        memcpy(src + len, ".replace(x,y)", sizeof(".replace(x,y)") - 1);
        len += sizeof(".replace(x,y)") - 1;
    }
    assert(emit(&g, (RdcText){src, len}, &v) == RDC_EMIT_OK);
    assert(v.len == 1 + count * (sizeof("rd_str_replace(, x, y)") - 1));
    assert(v.data[count * (sizeof("rd_str_replace(") - 1)] == 's');
    rdc_code_free(&v);
    memcpy(src, "f(", 2);
    len = 2;
    for (size_t i = 0; i < count; ++i) {
        src[len++] = 'x';
        src[len++] = i + 1 == count ? ')' : ',';
    }
    assert(emit(&g, (RdcText){src, len}, &v) == RDC_EMIT_OK);
    assert(v.len == sizeof("rd_fn_f()") - 1 + 3 * count - 2);
    assert(!memcmp(v.data + v.len - 5, "x, x)", 5));
    rdc_code_free(&v);
    rdc_code_free(&g.statements);
}

static void expressions(void) {
    RdcEmitter g = {0};
    RdcCode v = {0};
    assert(emit(&g, TEXT("-((1 + 2) * x)"), &v) == RDC_EMIT_OK);
    check(&v, TEXT("rd_neg(rd_mul(rd_add(rd_i64(1), rd_i64(2)), x))"));
    rdc_code_free(&v);
    assert(emit(&g, TEXT("\"\\{🐎\\}\\n\0x\""), &v) == RDC_EMIT_OK);
    check(&v, TEXT("rd_str_static(\"{🐎}\\n\0x\", 9)"));
    rdc_code_free(&v);
    assert(emit(&g, TEXT("!(x || false)"), &v) == RDC_EMIT_OK);
    check(&v, TEXT("rd_not(_sc1)"));
    check(&g.statements, TEXT("    RdVal _sc1 = x;\n"
                              "    if (_sc1.tag != RD_BOOL) rd_abort(\"|| needs bool\");\n"
                              "    if (!_sc1.as.b) {\n"
                              "        _sc1 = rd_bool(0);\n"
                              "    }\n"));
    size_t len = g.statements.len;
    RdcText unsupported[] = {
        TEXT("a.b"), TEXT("xs[0]"), TEXT("f()?"), TEXT("[]"), TEXT("{}"),
        TEXT("T { x: 1 }"), TEXT("\"hello {name}\""), TEXT("x && (y || f())"),
    };
    for (size_t i = 0; i < sizeof unsupported / sizeof unsupported[0]; ++i) {
        assert(emit(&g, unsupported[i], &v) == RDC_EMIT_UNSUPPORTED);
        assert(g.tmp == 1 && g.statements.len == len && !g.statements.data[len]);
        check(&v, TEXT("rd_not(_sc1)"));
    }
    assert(rdc_emit_boxed(&g, NULL, &v) == RDC_EMIT_INVALID_ARGUMENT);
    RdcExpr recovered = {.kind = RDC_EXPR_RECOVERED};
    assert(rdc_emit_boxed(&g, &recovered, &v) == RDC_EMIT_UNSUPPORTED);
    g.tmp = UINT32_MAX;
    assert(emit(&g, TEXT("true && x"), &v) == RDC_EMIT_NO_MEMORY);
    assert(g.tmp == UINT32_MAX && g.statements.len == len);
    check(&v, TEXT("rd_not(_sc1)"));
    rdc_code_free(&v);
    rdc_code_free(&g.statements);
}

static void limits(void) {
    RdcEmitter g = {0};
    RdcCode v = {0};
    RdcToken token = {.kind = RDC_FLOAT};
    RdcExpr e = {.kind = RDC_EXPR_ATOM, .range = {&token, &token}};
    token.as.floating = DBL_TRUE_MIN;
    assert(rdc_emit_boxed(&g, &e, &v) == RDC_EMIT_OK);
    check(&v, TEXT("rd_f64(5e-324)"));
    rdc_code_free(&v);
    token.as.floating = DBL_MAX;
    assert(rdc_emit_boxed(&g, &e, &v) == RDC_EMIT_OK);
    check(&v, TEXT("rd_f64(1.7976931348623157e308)"));
    rdc_code_free(&v);
    token.as.floating = INFINITY;
    assert(rdc_emit_boxed(&g, &e, &v) == RDC_EMIT_UNSUPPORTED);
    assert(!v.len && !g.statements.len && !g.tmp);
    token = (RdcToken){.kind = RDC_DURATION, .as.duration = {INT64_MAX, RDC_H}};
    assert(rdc_emit_boxed(&g, &e, &v) == RDC_EMIT_INVALID_ARGUMENT);
    token.as.duration.unit = RDC_MS;
    assert(rdc_emit_boxed(&g, &e, &v) == RDC_EMIT_OK);
    check(&v, TEXT("rd_dur(9223372036854775807)"));
    assert(rdc_emit_boxed(&g, &e, &g.statements) == RDC_EMIT_INVALID_ARGUMENT);
    rdc_code_free(&v);
    rdc_code_free(&g.statements);
}

static void failures(void) {
    /* Exercise growth of the pending stack, both outputs and nested guards. */
    static char chain[40002];
    for (size_t i = 0; i < sizeof chain - 1; ++i) chain[i] = i % 2 ? '+' : 'x';
    RdcEmitter g = {0};
    RdcCode v = {0};
    assert(emit(&g, TEXT(chain), &v) == RDC_EMIT_OK);
    assert(v.len == 20000 * (sizeof("rd_add(x, )") - 1) + 1);
    rdc_code_free(&v);
    RdcText expr = TEXT("flag && (other || s.replace(a, b).starts_with(str("
                        "x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+"
                        "x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x < y)))");
    for (size_t i = 1; ; ++i) {
        g.tmp = 7;
        assert(rdc_code_append(&g.statements, TEXT("before")) == RDC_EMIT_OK);
        assert(rdc_code_append(&v, TEXT("prefix")) == RDC_EMIT_OK);
        attempts = 0;
        fail_at = i;
        RdcEmitStatus status = emit(&g, expr, &v);
        fail_at = 0;
        if (status == RDC_EMIT_OK) {
            assert(attempts == i - 1 && g.tmp == 9);
            check(&v, TEXT("prefix_sc8"));
        } else {
            assert(status == RDC_EMIT_NO_MEMORY && attempts == i && g.tmp == 7);
            check(&g.statements, TEXT("before"));
            check(&v, TEXT("prefix"));
            assert(emit(&g, TEXT("true || false"), &v) == RDC_EMIT_OK);
            check(&v, TEXT("prefix_sc8"));
        }
        rdc_code_free(&g.statements);
        rdc_code_free(&v);
        if (status == RDC_EMIT_OK) break;
    }
}

int main(void) {
    buffers();
    expressions();
    calls();
    large_calls();
    limits();
    failures();
}
