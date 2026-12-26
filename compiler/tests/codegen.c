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
    RdcText expr = TEXT("flag && (other || !("
                        "x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+"
                        "x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x+x < y))");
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
    limits();
    failures();
}
