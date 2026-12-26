#include "../optimizer_stream.h"
#include "../program.h"

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static RdcLexed lexed;
static RdcParsedProgram program;
static RdcStreamUses uses;
static const RdcStreamContext native = {.unbox = true};

static void clear(void) {
    rdc_stream_uses_free(&uses);
    assert(!uses.names && !uses.count);
    rdc_program_free(&program);
    rdc_lex_free(&lexed);
}

static const RdcBlock *parse(const char *src) {
    clear();
    assert(rdc_lex(src, strlen(src), &lexed) == RDC_LEX_OK && !lexed.error_count);
    assert(rdc_parse_program(&lexed, &program) == RDC_PARSE_OK && !program.errors);
    assert(program.items && program.items->kind == RDC_ITEM_FN);
    return program.items->as.function.body;
}

static const RdcStmt *analyze(const char *src) {
    const RdcBlock *body = parse(src);
    assert(rdc_stream_uses(body, &uses));
    return body->statements;
}

static RdcStreamUse usage(const char *name) {
    return rdc_stream_use(&uses, (RdcText){name, strlen(name)});
}

static void sources(void) {
    const RdcStmt *s = analyze(
        "fn f() -> void {\n"
        " for line: str in text.lines() {}\n"
        " for part: str in make().split(sep: sep()) {}\n"
        " text.split<T>(x)\n"
        " text.split()\n text.split(a,b)\n text.lines(x)\n split(x)\n"
        " (text.lines())\n text.Lines()\n text.splits(x)\n text.split(x)?\n text.split\n}");
    assert(!uses.count);
    const RdcExpr *iter = s->as.loop.iter;
    RdcStreamSrc src = rdc_stream_src(iter);
    assert(src.text == iter->as.sequence.base->as.inner && !src.sep);
    s = s->next;
    iter = s->as.loop.iter;
    src = rdc_stream_src(iter);
    assert(src.text == iter->as.sequence.base->as.inner && src.text->kind == RDC_EXPR_CALL);
    assert(src.sep == iter->as.sequence.args->value && src.sep->kind == RDC_EXPR_CALL);
    s = s->next;
    assert(rdc_stream_src(s->as.expr).sep);
    for (s = s->next; s; s = s->next) assert(!rdc_stream_src(s->as.expr).text);
    assert(!rdc_stream_src(NULL).text);
}

static void plans(void) {
    const RdcStmt *s = analyze(
        "fn main() -> !void {\n"
        " let words: [str] = \"a,b\".split(\",\")\n"
        " var fields: [str] = text.split(sep)\n"
        " let rows: [str] = text.lines()\n"
        " let unused: [str] = text.lines()\n"
        " for w: str in words where w != \"\" { continue }\n"
        " for f: str in fields { break }\n"
        " print(fields[1])\n print(rows[0])\n}");
    assert(uses.count == 4 && usage("missing") == RDC_STREAM_MATERIALIZE);
    assert(usage("words") == RDC_STREAM_ITERATE && usage("unused") == RDC_STREAM_ITERATE);
    assert(usage("fields") == RDC_STREAM_INDEXED && usage("rows") == RDC_STREAM_INDEXED);
    RdcStreamContext boxed = {0};
    RdcStreamContext retained = {.unbox = true, .disallow_stream = true};
    for (unsigned i = 0; i < 4; i++, s = s->next) {
        RdcStreamPlan p = rdc_stream_binding(&uses, s, native);
        RdcStreamUse expected[] = {RDC_STREAM_ITERATE, RDC_STREAM_INDEXED,
                                   RDC_STREAM_MATERIALIZE, RDC_STREAM_ITERATE};
        assert(p.use == expected[i]);
        assert((p.src.text != NULL) == (i != 2) && (p.src.sep != NULL) == (i < 2));
        p = rdc_stream_binding(&uses, s, boxed);
        assert(p.use == (i == 0 || i == 3 ? RDC_STREAM_ITERATE : RDC_STREAM_MATERIALIZE));
        p = rdc_stream_binding(&uses, s, retained);
        assert(p.use == RDC_STREAM_MATERIALIZE && !p.src.text && !p.src.sep);
    }
    assert(rdc_stream_binding(&uses, s, native).use == RDC_STREAM_MATERIALIZE);
    s = analyze("fn main() -> !void { let words: [str] = \"a,b\".split(\",\") }");
    assert(rdc_stream_binding(&uses, s, boxed).use == RDC_STREAM_ITERATE);
    boxed.disallow_stream = true;
    assert(rdc_stream_binding(&uses, s, boxed).use == RDC_STREAM_MATERIALIZE);
}

/* Some combinations deliberately test syntax alone, before type checking. */
static void check(const char *body, RdcStreamUse expected) {
    char src[512];
    int len = snprintf(src, sizeof src,
                       "fn f() -> void {\n let xs: [str] = text.split(sep)\n%s\n}", body);
    assert(len > 0 && (size_t)len < sizeof src);
    const RdcStmt *s = analyze(src);
    if (usage("xs") != expected) fprintf(stderr, "unexpected stream use for %s\n", body);
    assert(usage("xs") == expected && rdc_stream_binding(&uses, s, native).use == expected);
    clear();
}

static void all_uses(void) {
    const char *ordinary[] = {
        "return xs", "xs = value", "a = xs", "xs[0] = a", "a[xs] = b",
        "xs.push(1)", "let alias: T = xs", "take(x: xs)", "xs(value)", "xs?",
        "[1, xs]", "{xs: 1}", "{1: xs}", "Row { key: xs }", "xs + 1", "1 + xs",
        "!xs", "(xs)[0]", "a[xs]", "xs[0]\nconsume(xs)", "if xs {}",
        "if c { xs }", "if c {} else if xs {}", "if c {} else if b { xs }",
        "if c {} else { xs }", "while xs {}", "while c { xs }",
        "for x: T in (xs) {}", "for x: T in xs..a {}", "for x: T in a..xs {}",
        "for x: T in xs where xs {}", "for x: T in xs { xs }",
        "match xs { _ => 1 }", "match v { _ => xs }", "match v { _ => { xs } }",
        "match v { _ => return xs }", "match v { _ => xs[0] = 1 }",
        "xs[0]\n\"{extend(xs)}\"", "xs[0]\n\"before {a} between {αxs.thing} after\"",
        "xs[0]\n\"{{b} followed by {xs}}\""
    };
    const char *indexed[] = {
        "xs[0]", "xs[i][j]", "xs[0].trim()", "a[xs[0]] = xs[1]",
        "for x: T in xs { xs[0] }", "match v { _ => return xs[0] }",
        "for x: T in xs[0].split(sep) {}", "foo(xs[0], y: !xs[1])",
        "xs[0]\n\"xs outside {xs_} {xs2} {_xs} {2xs} \\{xs\\}\"",
        "xs[0]\n\"{{a} xs}\""
    };
    const char *iterate[] = {
        "", "return", "for v: T in xs { break }", "for v: T in xs { continue }",
        "print(\"{hidden(xs)}\")", "xs { xs: 1 }", "f(xs: true)", "object.xs",
        "let v: xs = 1s\n[1, 1.0, true, false]", "match s { xs(xs: T) => 1 }"
    };
    for (size_t i = 0; i < sizeof ordinary / sizeof *ordinary; i++)
        check(ordinary[i], RDC_STREAM_MATERIALIZE);
    for (size_t i = 0; i < sizeof indexed / sizeof *indexed; i++)
        check(indexed[i], RDC_STREAM_INDEXED);
    for (size_t i = 0; i < sizeof iterate / sizeof *iterate; i++)
        check(iterate[i], RDC_STREAM_ITERATE);
}

static void names(void) {
    const RdcStmt *s = analyze(
        "fn first() -> void {\n"
        " if c { use(xs) } else if flag { let xs: T = t.split(s) } else { let a: T = t.lines() }\n"
        " match c { true => { let xs: T = t.lines() }, _ => { var b: T = t.split(s) } }\n"
        " while c { let c1: T = t.split(s) }\n"
        " for v: T in a { let v1: T = t.split(s) }\n"
        " let other: T = []\n if c { let other: T = t.lines() }\n"
        " b[0]\n}\n"
        "fn second() -> void { let xs: T = t.lines() }");
    assert(uses.count == 6 && usage("xs") == RDC_STREAM_MATERIALIZE);
    assert(usage("a") == RDC_STREAM_ITERATE && usage("b") == RDC_STREAM_INDEXED);
    assert(usage("c1") == RDC_STREAM_ITERATE && usage("v1") == RDC_STREAM_ITERATE);
    assert(usage("other") == RDC_STREAM_ITERATE);
    while (s->kind != RDC_STMT_LET) s = s->next;
    assert(rdc_stream_binding(&uses, s, native).use == RDC_STREAM_MATERIALIZE);
    rdc_stream_uses_free(&uses);
    assert(rdc_stream_uses(program.items->next->as.function.body, &uses));
    assert(uses.count == 1 && usage("xs") == RDC_STREAM_ITERATE);
}

#ifdef RDC_STREAM_ALLOC_TEST
/* Rename realloc only when compiling optimizer_stream.c for this test. */
static size_t fail_at, calls;
void *rdc_test_realloc(void *ptr, size_t size) {
    if (++calls == fail_at) return NULL;
    return realloc(ptr, size);
}
#endif

static char *append(char *p, const char *end, const char *fmt, ...) {
    size_t remaining = (size_t)(end - p);
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(p, remaining, fmt, args);
    va_end(args);
    assert(n >= 0 && (size_t)n < remaining);
    return p + n;
}

static void large_function(void) {
    enum { NAMES = 2048, CHAIN = 20000, BRANCHES = 4096, DEPTH = 240 };
    static char src[1024 * 1024];
    char *p = src, *end = src + sizeof src;
    p = append(p, end, "fn f() -> void {\n");
    for (int i = 0; i < NAMES; i++) p = append(p, end, "let a%d: T = t.split(s)\n", i);
    for (int i = 0; i < DEPTH; i++) p = append(p, end, "if c { ");
    for (int i = 0; i < BRANCHES; i++) p = append(p, end, "if c {} else ");
    p = append(p, end, "{ a1[0]");
    for (int i = 0; i < CHAIN; i++) p = append(p, end, ".x()[0]?");
    for (int i = 0; i < CHAIN; i++) p = append(p, end, " + 0");
    p = append(p, end, " + a2047 }");
    for (int i = 0; i <= DEPTH; i++) p = append(p, end, "}");
    const RdcBlock *body = parse(src);
#ifdef RDC_STREAM_ALLOC_TEST
    for (fail_at = 1;; fail_at++) {
        calls = 0;
        if (rdc_stream_uses(body, &uses)) break;
        assert(!uses.names && !uses.count && calls == fail_at);
        rdc_stream_uses_free(&uses);
    }
    assert(calls > 1 && fail_at == calls + 1);
    printf("%zu injected allocation failures checked\n", calls);
#else
    assert(rdc_stream_uses(body, &uses));
#endif
    assert(uses.count == NAMES && usage("a1") == RDC_STREAM_INDEXED);
    assert(usage("a2047") == RDC_STREAM_MATERIALIZE && usage("a0") == RDC_STREAM_ITERATE);
}

/* stream_parity.py supplies one checked program. Each fixture starts with
 * exactly one source, either a direct loop or a named binding. */
static void probe(const char *src) {
    const RdcStmt *s = analyze(src);
    RdcStreamSrc source;
    RdcStreamUse use;
    if (s->kind == RDC_STMT_FOR) {
        source = rdc_stream_src(s->as.loop.iter);
        use = RDC_STREAM_ITERATE;
    } else {
        assert(s->kind == RDC_STMT_LET || s->kind == RDC_STMT_VAR);
        source = rdc_stream_src(s->as.binding.value);
        use = rdc_stream_binding(&uses, s, native).use;
    }
    assert(source.text);
    printf("%s %s\n", source.sep ? "split" : "lines",
           use == RDC_STREAM_ITERATE ? "iterate" :
           use == RDC_STREAM_INDEXED ? "indexed" : "materialize");
    clear();
}

int main(int argc, char **argv) {
    if (argc == 2) {
        probe(argv[1]);
        return 0;
    }
    assert(argc == 1);
    sources();
    plans();
    all_uses();
    names();
    large_function();
    clear();
    return 0;
}
