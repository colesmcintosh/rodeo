#include "../optimizer_interp.h"
#include "../program.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static RdcLexed lexed;
static RdcParsedProgram program;
static RdcInterpUses uses;

static void clear(void) {
    rdc_interp_uses_free(&uses);
    assert(!uses.table.names && !uses.table.count);
    rdc_program_free(&program);
    rdc_lex_free(&lexed);
}

static const RdcBlock *parse(const char *src) {
    assert(rdc_lex(src, strlen(src), &lexed) == RDC_LEX_OK && !lexed.error_count);
    assert(rdc_parse_program(&lexed, &program) == RDC_PARSE_OK && !program.errors);
    assert(program.items && program.items->kind == RDC_ITEM_FN);
    return program.items->as.function.body;
}

static bool only(const char *name) {
    return rdc_interp_only(&uses, (RdcText){name, strlen(name)});
}

static void check(const char *body, bool expected) {
    char src[512];
    int n = snprintf(src, sizeof src, "fn f() -> void {\nlet p: str = \"v{x}\"\n%s\n}", body);
    assert(n > 0 && (size_t)n < sizeof src);
    const RdcBlock *b = parse(src);
    assert(rdc_interp_uses(b, &uses));
    RdcText text = rdc_interp_binding(&uses, b->statements, false);
    if (only("p") != expected) fprintf(stderr, "wrong decision for %s\n", body);
    assert(only("p") == expected && (text.data != NULL) == expected);
    if (expected) assert(text.len == 4 && !memcmp(text.data, "v{x}", 4));
    assert(!rdc_interp_binding(&uses, b->statements, true).data);
    assert(!only("other"));
    clear();
}

static void decisions(void) {
    /* Some cases intentionally exercise syntax without semantic checking. */
    const char *defer[] = {
        "", "out = out + p", "out = ((out) + ((p) + p)) + (a + p)",
        "out = out + p + f(x)", "out = out + (p + x[0])", "p = p + suffix",
        "out = out + \"{p}\"", "print(\"prefix{p}\")", "print(\"{call(p)}\")",
        "if c { a = a + p } else if b { a = a + (p) }",
        "for x: str in xs { a = a + p }", "while c { a = a + p }",
        "match c { true => a = a + p, false => { a = a + p } }",
        "row.p", "Row { p: x }", "f(p: other)"
    };
    const char *keep[] = {
        "print(p)", "return p", "let q: str = p", "p = new", "p = p", "p = \"{x}\"",
        "p[0] = x", "a[p] = x", "a = x[p]", "p.m()", "p()", "p?", "[p]", "{p: x}",
        "Row { x: p }", "a = p + a", "a = a + f(p)", "a = a + p[0]",
        "a = a + (p * x)", "a = (a + p) - x", "a[0] = a[0] + p", "a = a + p\nf(p)",
        "if p {}", "if c {} else if p {}", "if c {} else { f(p) }", "while p {}",
        "for v: T in p {}", "for v: T in p..x {}", "for v: T in x..p {}",
        "for v: T in xs where p {}", "match p { _ => 1 }", "match x { _ => p }",
        "match x { _ => { return p } }", "match x { _ => a = p }",
        "if c { let p: str = \"shadow\"\nprint(p) }"
    };
    for (size_t i = 0; i < sizeof defer / sizeof *defer; i++) check(defer[i], true);
    for (size_t i = 0; i < sizeof keep / sizeof *keep; i++) check(keep[i], false);
}

static void names(void) {
    const RdcBlock *b = parse(
        "fn f() -> void {\n"
        " let a: str = \"\\{escaped\\}\"\n let b: str = (\"{x}\")\n"
        " var c: str = \"π{x}\"\n let d: str = \"plain\"\n"
        " if x { let d: str = \"{x}\" } else { let e: str = \"{x}\" }\n"
        " while x { let f: str = \"{x}\" }\n"
        " match x { _ => { let g: str = \"{x}\" } }\n"
        " let h: str = \"{x}\"\nprint(h)\n}"
        "fn second() -> void { let h: str = \"{x}\" }");
    assert(rdc_interp_uses(b, &uses));
    assert(!only("a") && !only("b") && only("c") && only("d"));
    assert(only("e") && only("f") && only("g") && !only("h"));
    const RdcStmt *c = b->statements->next->next;
    RdcText text = rdc_interp_binding(&uses, c, false);
    assert(text.len == 5 && !memcmp(text.data, "π{x}", text.len));
    assert(!rdc_interp_binding(&uses, c->next, false).data);
    assert(!rdc_interp_binding(&uses, c->next->next, false).data);
    rdc_interp_uses_free(&uses);
    assert(rdc_interp_uses(program.items->next->as.function.body, &uses) && only("h"));
    clear();
}

static void flatten(void) {
    const RdcStmt *s = parse(
        "fn f() -> void {\n"
        " a = ((a) + (b + (c + d))) + ((e * f) + g(h)) + \"x{z}\" + \"\\{z\\}\"\n"
        " a = a\n a = (b + a)\n a[0] = a + b\n a = a - b\n (a) = a + b\n return\n}"
    )->statements;
    RdcAppend parts;
    assert(rdc_self_append(s, &parts) && parts.count == 7);
    for (size_t i = 0; i < 3; i++) {
        const RdcExpr *e = parts.parts[i];
        assert(e->kind == RDC_EXPR_ATOM && e->range.first->as.text.data[0] == "bcd"[i]);
    }
    assert(parts.parts[3]->kind == RDC_EXPR_BINARY && parts.parts[4]->kind == RDC_EXPR_CALL);
    assert(rdc_interp_text(parts.parts[5]).len == 4 && !rdc_interp_text(parts.parts[6]).data);
    rdc_append_free(&parts);
    assert(!parts.count && !parts.parts);
    for (s = s->next; s; s = s->next)
        assert(rdc_self_append(s, &parts) && !parts.count && !parts.parts);
    clear();
}

#ifdef RDC_INTERP_ALLOC_TEST
static size_t calls, fail_at;
void *test_malloc(size_t n) {
    return ++calls == fail_at ? NULL : malloc(n);
}
void *test_realloc(void *ptr, size_t n) {
    return ++calls == fail_at ? NULL : realloc(ptr, n);
}
#endif

static void stress(void) {
    enum { N = 50000, DEPTH = 112 };
    static char src[8 * N + 2048];
    const char *head = "fn f() -> void {\nlet p: str = \"x{y}\"\nout = out";
    strcpy(src, head);
    char *end = src + strlen(head);
    for (int i = 0; i < N; i++, end += 2) memcpy(end, "+p", 2);
    for (int i = 0; i < DEPTH; i++, end += 3) memcpy(end, "+(p", 3);
    memset(end, ')', DEPTH);
    end += DEPTH;
    strcpy(end, "\nout = out + p\n}");
    const RdcBlock *b = parse(src);
    const RdcStmt *s = b->statements->next;
    RdcAppend parts;
    assert(rdc_self_append(s, &parts) && parts.count == N + DEPTH);
    assert(parts.parts[0]->range.first < parts.parts[parts.count - 1]->range.first);
    rdc_append_free(&parts);
#ifdef RDC_INTERP_ALLOC_TEST
    fail_at = 1;
    calls = 0;
    assert(!rdc_self_append(s, &parts) && !parts.count && !parts.parts);
    for (fail_at = 1;; fail_at++) {
        calls = 0;
        if (rdc_interp_uses(b, &uses)) break;
        assert(calls == fail_at && !uses.table.names && !uses.table.count);
        rdc_interp_uses_free(&uses);
    }
    assert(calls == 3 && fail_at == calls + 1);
    printf("%zu injected allocation failures checked\n", calls + 1);
    fail_at = 0;
#else
    assert(rdc_interp_uses(b, &uses));
#endif
    assert(only("p"));
    clear();
    strcpy(end, "+f(p)\n}");
    b = parse(src);
    assert(rdc_interp_uses(b, &uses) && !only("p"));
    clear();
}

/* The comparison fixtures start with one binding named piece. Their
 * top-level appends each use a single ASCII prefix per template. */
static void probe(const char *src) {
    const RdcBlock *b = parse(src);
    assert(rdc_interp_uses(b, &uses));
    const RdcStmt *s = b->statements;
    RdcText deferred = rdc_interp_binding(&uses, s, false);
    putchar(deferred.data ? 'D' : 'K');
    for (s = s->next; s; s = s->next) {
        RdcAppend a;
        assert(rdc_self_append(s, &a));
        for (size_t i = 0; i < a.count; i++) {
            const RdcExpr *part = a.parts[i];
            const RdcToken *t = part->range.first;
            RdcText text = rdc_interp_text(part);
            if (part->kind == RDC_EXPR_ATOM && t->kind == RDC_IDENT &&
                t->as.text.len == 5 && !memcmp(t->as.text.data, "piece", 5)) text = deferred;
            if (text.len) putchar(text.data[0]);
        }
        rdc_append_free(&a);
    }
    clear();
}

int main(int argc, char **argv) {
    if (argc == 2) {
        probe(argv[1]);
        return 0;
    }
    assert(argc == 1);
    decisions();
    names();
    flatten();
    stress();
    return 0;
}
