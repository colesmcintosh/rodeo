#include "../optimizer_sort.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static RdcLexed lexed;
static RdcParsedProgram program;

static void clear(void) {
    rdc_program_free(&program);
    rdc_lex_free(&lexed);
}

static RdcItem *parse(const char *src) {
    assert(rdc_lex(src, strlen(src), &lexed) == RDC_LEX_OK && !lexed.error_count);
    assert(rdc_parse_program(&lexed, &program) == RDC_PARSE_OK && !program.errors);
    return program.items;
}

static bool eligible(const RdcItem *fn) {
    RdcSortKey key;
    assert(rdc_sort_key(fn, &key));
    return key.cacheable;
}

static void check(const char *src, bool expected) {
    bool actual = eligible(parse(src));
    if (actual != expected) fprintf(stderr, "wrong key decision for %s\n", src);
    assert(actual == expected);
    clear();
}

static void shapes(void) {
    const char *rejected[] = {
        "", "struct Key {}", "enum Kind { A }",
        "fn k() -> i64 { return 1 }", "fn k(x: T, y: T) -> str { return x }",
        "fn k(x: T) -> str {}", "fn k(x: T) -> str { return }",
        "fn k(x: T) -> str { x }", "fn k(x: T) -> str { return x\nreturn x }",
        "fn k(x: T) -> str { print(x)\nreturn x }",
        "fn k(x: T) -> str { x[0] = 1\nreturn x }",
        "fn k(x: T) -> i64 { x.push(1)\nreturn x.len() }",
        "fn k(x: T) -> i64 { if true { return 1 } else { return 0 } }",
        "fn k(x: T) -> !i64 { return x }", "fn k(x: T) -> lib.i64 { return x }",
        "fn k(x: T) -> f64 { return x }", "fn k(x: T) -> [str] { return x }",
        "fn k(x: T) -> {str: str} { return x }", "fn k(x: T) -> duration { return x }"
    };
    for (size_t i = 0; i < sizeof rejected / sizeof *rejected; i++) check(rejected[i], false);
    check("fn k(x: T) -> Duration { return 1s }", true);
    check("fn k(x: T) -> bool { return x > 0.5 && !false }", true);
    check("fn k(x: T) -> i64 { return -(x.n + 1) * 2 }", true);
    check("fn k(x: T) -> str { return x.name }", true);
}

/* These exercise syntax alone, including combinations the checker rejects. */
static void expressions(void) {
    const char *accept[] = {
        "x", "(x)", "x.n.m", "-x.n", "x.n + x.m * 2", "false", "true", "1", "1.0", "1ms",
        "\"\"", "\"plain\"", "\"{x}\"", "\"{x.n}\"", "\"{(x)}\"", "\"{x.n + 1}|{x.n}\"",
        "\"prefix{x}suffix\"", "\"{1}{x}\"", "\"{!x}tail\"", "\"\\{call(x)\\}\"",
        "\"π{x.n} / {x.m}\"", "\"{10 - x.n}|group-priority\""
    };
    const char *reject[] = {
        "other", "x1", "other.n", "f(x)", "x.len()", "x[0]", "x?", "x.push(1)",
        "1 + trace(x)", "trace(x) + 1", "f(x).n", "[x]", "{x: x}", "T { v: x }",
        "(\"s\")", "\"s\" + x", "\"{x}tail\"", "\"{x.name}!\"", "\"{(x)}!\"",
        "\"{(x + 1)}!\"", "\"{x}{x}\"", "\"{x} \"", "\"prefix{trace(x)}\"",
        "\"k{x * 0}-{trace(x)}\"", "\"prefix{x[0]}\"", "\"{y}\"", "\"{}\"",
        "\"{x +}\"", "\"{x @}\"", "\"{x y}\"", "\"{{x}}\"", "\"{x?}\""
    };
    for (size_t group = 0; group < 2; group++) {
        size_t n = group ? sizeof reject / sizeof *reject : sizeof accept / sizeof *accept;
        for (size_t i = 0; i < n; i++) {
            char src[256];
            int len = snprintf(src, sizeof src, "fn key(x: T) -> str { return %s }",
                               group ? reject[i] : accept[i]);
            assert(len > 0 && (size_t)len < sizeof src);
            check(src, group == 0);
        }
    }
}

static void invalid(void) {
    RdcItem *fn = parse("fn key(x: T) -> str { return \"ok\" }");
    RdcStmt *ret = fn->as.function.body->statements;
    RdcExpr e = *ret->as.expr;
    ret->as.expr = &e;
    RdcToken t = *e.range.first;
    e.range.first = &t;
    t.as.text = (RdcText){"no end {x", 9};
    assert(!eligible(fn));
    t.as.text = (RdcText){"{\xff}", 3};
    assert(!eligible(fn));
    t.as.text = (RdcText){"\0{call(x)}", 10};
    assert(!eligible(fn));
    e.kind = RDC_EXPR_RECOVERED;
    assert(!eligible(fn));
    ret->as.expr = NULL;
    assert(!eligible(fn));
    clear();
}

static void shadowing(void) {
    RdcItem *fn = parse("fn key(x: i64) -> i64 { return x }\n"
                        "fn caller(ok: T, rd_list_sort_by_cached: T) -> void {\n"
                        "key\nother\n(key)\nvar rd_list_sort_by_cached_x: T = x\n"
                        "for rd_list_sort_by_cached: T in xs {}\n"
                        "match v { Some(a: T, rd_list_sort_by_cached: T) => 0 }\n}");
    RdcSortKey key;
    assert(rdc_sort_key(fn, &key) && key.cacheable);
    RdcStmt *s = fn->next->as.function.body->statements;
    const RdcExpr *cb = s->as.expr;
    RdcSortContext ctx = rdc_sort_begin(fn->next);
    assert(!rdc_sort_use_cached(&ctx, cb, &key));
    ctx = rdc_sort_begin(fn);
    assert(rdc_sort_use_cached(&ctx, cb, &key));
    assert(!rdc_sort_use_cached(NULL, cb, &key));
    assert(!rdc_sort_use_cached(&ctx, NULL, &key));
    assert(!rdc_sort_use_cached(&ctx, cb, NULL));
    RdcSortContext invalid_context = rdc_sort_begin(NULL);
    assert(!rdc_sort_use_cached(&invalid_context, cb, &key));
    assert(!rdc_sort_use_cached(&ctx, s->next->as.expr, &key));
    assert(!rdc_sort_use_cached(&ctx, s->next->next->as.expr, &key));
    s = s->next->next->next;
    rdc_sort_bind(&ctx, s->as.binding.name);
    assert(rdc_sort_use_cached(&ctx, cb, &key));
    rdc_sort_bind(&ctx, s->next->as.loop.name);
    rdc_sort_bind(&ctx, s->as.binding.name);
    assert(!rdc_sort_use_cached(&ctx, cb, &key));
    ctx = rdc_sort_begin(fn);
    rdc_sort_bind_payloads(&ctx, s->next->next->as.match.arms->bindings);
    assert(!rdc_sort_use_cached(&ctx, cb, &key));
    clear();
}

static void stress(void) {
    enum { N = 50000 };
    static char src[6 * N + 256];
    const char *head = "fn key(x: i64) -> i64 { return x";
    strcpy(src, head);
    char *p = src + strlen(head);
    for (int i = 0; i < N; i++, p += 2) memcpy(p, ".n", 2);
    for (int i = 0; i < N; i++, p += 2) memcpy(p, "+1", 2);
    strcpy(p, " }");
    check(src, true);
    strcpy(p, "+call(x) }");
    check(src, false);
    head = "fn key(x: i64) -> str { return \"prefix";
    strcpy(src, head);
    p = src + strlen(head);
    for (int i = 0; i < N; i++, p += 3) memcpy(p, "{x}", 3);
    strcpy(p, "\" }");
    check(src, true);
    strcpy(p, "{x.y()}\" }");
    check(src, false);
    p = src + strlen(head);
    *p++ = '{';
    memset(p, '!', 256);
    strcpy(p + 256, "x}\" }");
    check(src, false);
}

#ifdef RDC_SORT_ALLOC_TEST
static size_t fail_at, calls;

void *sort_test_malloc(size_t n) {
    return ++calls == fail_at ? NULL : malloc(n);
}

void *sort_test_realloc(void *p, size_t n) {
    return ++calls == fail_at ? NULL : realloc(p, n);
}

static void failures(const char *src, bool expected) {
    RdcItem *fn = parse(src);
    for (fail_at = 1;; fail_at++) {
        calls = 0;
        RdcSortKey key;
        if (rdc_sort_key(fn, &key)) {
            assert(calls && calls + 1 == fail_at && key.cacheable == expected);
            printf("%zu injected allocation failures checked\n", calls);
            break;
        }
        assert(!key.name.data && !key.cacheable && calls == fail_at);
    }
    fail_at = 0;
    clear();
}
#endif

int main(void) {
    shapes();
    expressions();
    invalid();
    shadowing();
    stress();
#ifdef RDC_SORT_ALLOC_TEST
    failures("fn k(x: i64) -> str { return \"a{x}b{x * 2 + 99}c{x}\" }", true);
    failures("fn k(x: i64) -> str { return \"{x+1+2+3+4+5+6+7+8+9+10+11+12+13+14+15"
             "+16+17+18+19+20+21+22+23+24+25+26+27+28+29+30+31+32+33}\" }", true);
    failures("fn k(x: i64) -> str { return \"a{x}b{x @}\" }", false);
#endif
    return 0;
}
