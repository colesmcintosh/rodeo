/* From the repository root, with CFLAGS="-std=c11 -O2 -Wall -Wextra -Wpedantic -Werror":
 * src="compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c"
 * src="$src compiler/diagnostic.c compiler/types.c compiler/builtins.c compiler/methods.c"
 * cc $CFLAGS $src compiler/scopes.c compiler/check.c compiler/tests/collect.c -o collect-test
 * for f in scopes check; do
 *   cc $CFLAGS -Dmalloc=test_malloc -Drealloc=test_realloc -c compiler/$f.c -o $f.o
 * done
 * cc $CFLAGS -DRDC_TEST_ALLOC $src scopes.o check.o compiler/tests/collect.c -o collect-fail-test
 * Oracle: crates/rodeo/src/check.rs at e7d86308cdbdfdaebd032302244830ae95ac5271.
 */
#include "../check.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEXT(s) ((RdcText){s, sizeof(s) - 1})
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static void same(RdcText text, const char *s) {
    assert(text.len == strlen(s) && !memcmp(text.data, s, text.len));
}

static void display(const RdcTy *ty, const char *expected) {
    char buf[512];
    assert(rdc_ty_display(ty, buf, sizeof buf) == strlen(expected));
    assert(!strcmp(buf, expected));
}

static const RdcTy *signature(const RdcChecker *c, const char *name) {
    const RdcBinding *b = rdc_scopes_lookup(&c->functions, (RdcText){name, strlen(name)});
    assert(b && !b->mutable && !b->depth && b->ty->kind == RDC_TY_FN);
    return b->ty;
}

/* The checker must outlive both the syntax tree and the source. */
static void collect(RdcChecker *c, const char *source) {
    size_t len = strlen(source);
    char *copy = malloc(len + 1);
    assert(copy);
    memcpy(copy, source, len + 1);
    RdcLexed lex;
    RdcParsedProgram program;
    assert(rdc_lex(copy, len, &lex) == RDC_LEX_OK && !lex.error_count);
    assert(rdc_parse_program(&lex, &program) == RDC_PARSE_OK && !program.errors);
    assert(rdc_checker_collect(c, &program) == RDC_CHECK_OK);
    rdc_program_free(&program);
    rdc_lex_free(&lex);
    memset(copy, 'x', len);
    free(copy);
}

static void expr(RdcChecker *c, const char *source, const char *want) {
    RdcLexed lex;
    RdcParsedExpr parsed;
    assert(rdc_lex(source, strlen(source), &lex) == RDC_LEX_OK && !lex.error_count);
    assert(rdc_parse_expression(&lex, &parsed) == RDC_PARSE_OK && !parsed.error.code.data);
    const RdcTy *out;
    RdcCheckStatus status = rdc_check_expr(c, parsed.root, &out);
    rdc_expr_free(&parsed);
    rdc_lex_free(&lex);
    if (want) {
        assert(status == RDC_CHECK_OK);
        display(out, want);
    } else assert(status == RDC_CHECK_UNIMPLEMENTED && !out);
}

static void builtins(void) {
    RdcChecker c = {0};
    collect(&c, "");
    assert(!c.diagnostics.count && !c.enum_count && c.struct_count == rdc_builtin_struct_count);
    for (size_t i = 0; i < c.struct_count; ++i) {
        const RdcBuiltinStruct *s = &rdc_builtin_structs[i];
        assert(c.structs[i].ty.kind == RDC_TY_STRUCT && c.structs[i].fields == s->fields);
        assert(c.structs[i].field_count == s->field_count);
        assert(rdc_ty_equal(&c.structs[i].ty, &(RdcTy){RDC_TY_STRUCT, .as.name = s->name}));
    }
    assert(c.functions.count == rdc_builtin_function_count + 7);
    for (size_t i = 0; i < rdc_builtin_function_count; ++i) {
        const RdcBuiltinFn *fn = &rdc_builtin_functions[i];
        assert(rdc_scopes_lookup(&c.functions, fn->name)->ty == &fn->signature);
    }
    display(signature(&c, "json.parse"), "fn(str) -> !unknown");
    display(signature(&c, "json.stringify"), "fn(unknown) -> str");
    display(signature(&c, "task.spawn"), "fn(unknown, unknown) -> task.Handle");
    display(signature(&c, "task.join"), "fn(unknown) -> unknown");
    display(signature(&c, "task.map"), "fn(unknown, unknown) -> unknown");
    display(signature(&c, "Ok"), "fn(unknown) -> !unknown");
    display(signature(&c, "Err"), "fn(Error) -> !unknown");
    expr(&c, "fs.walk(\".\")", "![fs.Entry]");
    expr(&c, "task.spawn(f, 1)", NULL);
    expr(&c, "task.map(f, [])", NULL);
    expr(&c, "task.join(x)", NULL);
    expr(&c, "[1].sort_by(f)", NULL);
    assert(!c.diagnostics.count);

    collect(&c, "struct Error { replacement: bool } fn Error() -> !Error {} "
                "fn Ok() -> void {} fn Err() -> void {} fn print() -> void {} fn str() -> void {}");
    assert(c.diagnostics.count == 6 && c.struct_count == rdc_builtin_struct_count);
    same(c.diagnostics.items[0].code, "E0201");
    for (size_t i = 1; i < c.diagnostics.count; ++i) same(c.diagnostics.items[i].code, "E0204");
    assert(c.structs[0].field_count == 1);
    same(c.structs[0].fields[0].name, "replacement");
    assert(signature(&c, "Error")->as.fn.ret->as.inner->kind == RDC_TY_ERROR);
    display(signature(&c, "print"), "fn() -> void");
    rdc_checker_free(&c);
}

static void declarations(void) {
    RdcChecker c = {0};
    collect(&c, "enum Shared { First, Both(x: str), Both, Pair(a: i64,b: Error) }\n"
                "fn before(x: Shared) -> Shared { return x }\n"
                "struct Shared { original: Shared, output: proc.Output }\n"
                "enum Next { Pack(id: Shared, id: ![Shared]), Empty() }\n"
                "fn after(x: Shared, x: task.Handle<Next, Bad>) -> ![{str: Shared}] {}\n"
                "fn use(x: i64<Bad>, y: Next<Missing>, z: Shared<Bad>) -> void { missing() }\n"
                "fn echo(x: Next) -> Next { return x }");
    assert(!c.diagnostics.count && c.enum_count == 2);
    const RdcCheckedStruct *s = &c.structs[rdc_builtin_struct_count];
    assert(s->field_count == 2 && s->fields[0].ty->kind == RDC_TY_ENUM);
    same(s->fields[0].name, "original");
    display(s->fields[1].ty, "proc.Output");
    assert(signature(&c, "before")->as.fn.ret->kind == RDC_TY_ENUM);
    assert(signature(&c, "after")->as.fn.params[0].kind == RDC_TY_STRUCT);
    display(signature(&c, "after"), "fn(Shared, task.Handle<Next>) -> ![{str: Shared}]");
    display(signature(&c, "use"), "fn(i64, Next, Shared) -> void");
    const RdcCheckedVariant *v = c.enums[1].variants;
    assert(c.enums[1].variant_count == 2 && v->payload_count == 2 && !v[1].payload_count);
    same(v->name, "Pack");
    same(v->payload[0].name, "id");
    same(v->payload[1].name, "id");
    assert(v->payload[0].ty->kind == RDC_TY_STRUCT);
    display(v->payload[1].ty, "![Shared]");
    expr(&c, "echo(Empty)", "Next");
    expr(&c, "before(First)", "Shared");
    expr(&c, "Both", "Shared");
    expr(&c, "Both(x: \"a\")", "Shared");
    c.current_ret = signature(&c, "after")->as.fn.ret;
    expr(&c, "Pack(id: json.parse<Shared>(\"s\")?, id: Ok([]))", "Next");
    expr(&c, "json.parse<[Shared]>(\"[]\")", "![Shared]");
    expr(&c, "Shared { original: First, output: proc.run([])? }.original", "Shared");
    assert(!c.diagnostics.count);
    collect(&c, "enum Alpha { Shared } enum Beta { Shared }");
    expr(&c, "Shared", "Alpha");
    assert(!c.diagnostics.count);
    rdc_checker_free(&c);
}

static const char invalid[] =
    "// 🐴\n"
    "struct S { first: S, x: Later, x: task.Handle }\n"
    "enum E { Ok(x: E), Err(y: {Z: ns.Q}), Other }\n"
    "fn test(a: Missing, b: task.Handle) -> void {}\n"
    "struct S { x: S, x: S, x: S }\n"
    "enum E { New(x: E, x: S), New }\n"
    "fn test() -> void {}\n"
    "struct Later {}\n"
    "fn main() -> void {}\n";

static void diagnostics(void) {
    static const char hint[] = "use a primitive, `[T]`, `{K: V}`, `!T`, or a declared struct/enum";
    static const char handle[] = "task.Handle needs its result type, e.g. task.Handle<i64>";
    static const char rename[] = "rename this variant; match `!T` with `Ok` and `Err`";
    static const struct {
        size_t line, start, end;
        const char *code, *message, *fix;
    } want[] = {
        {2, 19, 20, "E0259", "unknown type `S`", hint},
        {2, 25, 30, "E0259", "unknown type `Later`", hint},
        {2, 32, 33, "E0202", "duplicate field `x`", "remove the duplicate field"},
        {2, 35, 46, "E0260", "task.Handle needs its result type", handle},
        {3, 10, 12, "E0203", "`Ok` is reserved for `!T` matching", rename},
        {3, 16, 17, "E0259", "unknown type `E`", hint},
        {3, 20, 23, "E0203", "`Err` is reserved for `!T` matching", rename},
        {3, 28, 29, "E0259", "unknown type `Z`", hint},
        {3, 31, 35, "E0259", "unknown type `ns.Q`", hint},
        {4, 12, 19, "E0259", "unknown type `Missing`", hint},
        {4, 24, 35, "E0260", "task.Handle needs its result type", handle},
        {5, 1, 30, "E0201", "duplicate type `S`", "rename this struct"},
        {5, 18, 19, "E0202", "duplicate field `x`", "remove the duplicate field"},
        {5, 24, 25, "E0202", "duplicate field `x`", "remove the duplicate field"},
        {6, 1, 32, "E0201", "duplicate type `E`", "rename this enum"},
        {7, 1, 21, "E0204", "duplicate function `test`", "rename this function"}
    };
    RdcChecker c = {.file = TEXT("test.rd")};
    collect(&c, invalid);
    assert(c.diagnostics.count == COUNT(want));
    for (size_t i = 0; i < COUNT(want); ++i) {
        RdcDiagnostic d = c.diagnostics.items[i];
        same(d.file, "test.rd");
        same(d.code, want[i].code);
        same(d.message, want[i].message);
        same(d.fix, want[i].fix);
        assert(!d.expected.data && !d.actual.data);
        assert(d.span.start.line == want[i].line && d.span.end.line == want[i].line);
        assert(d.span.start.column == want[i].start && d.span.end.column == want[i].end);
    }
    assert(c.diagnostics.items[0].span.start.offset == 23);
    assert(c.diagnostics.items[0].span.end.offset == 24);
    assert(c.structs[rdc_builtin_struct_count].field_count == 3);
    assert(c.enums[0].variant_count == 2 && c.enums[0].variants[0].payload_count == 2);
    assert(c.enums[0].variants[0].payload[0].ty->kind == RDC_TY_ENUM);
    expr(&c, "New", "E");
    assert(rdc_scopes_declare(&c.scopes, TEXT("s"), &c.structs[rdc_builtin_struct_count].ty,
                              false) == RDC_DECLARE_OK);
    expr(&c, "New(x: New, x: S { x: s })", "E");
    expr(&c, "test()", "void");
    assert(c.diagnostics.count == COUNT(want));
    expr(&c, "Other", "unknown");
    same(c.diagnostics.items[COUNT(want)].code, "E0221");
    rdc_checker_free(&c);
}

static void reuse(void) {
    RdcChecker c = {.file = TEXT("reuse.rd")};
    for (size_t i = 0; i < 100; ++i) {
        collect(&c, invalid);
        assert(c.diagnostics.count == 16);
        same(c.diagnostics.items[0].file, "reuse.rd");
        c.current_ret = signature(&c, "main")->as.fn.ret;
        assert(rdc_scopes_declare(&c.scopes, TEXT("last"), c.current_ret, false) == RDC_DECLARE_OK);
        collect(&c, "fn f(x: Later) -> task.Handle { } struct Later {}");
        assert(c.diagnostics.count == 2 && !c.current_ret && !c.scopes.count);
        assert(!c.enum_count && c.struct_count == rdc_builtin_struct_count + 1);
        assert(!rdc_scopes_lookup(&c.functions, TEXT("test")));
        const RdcTy *sig = signature(&c, "f");
        assert(sig->as.fn.params[0].kind == RDC_TY_UNKNOWN);
        assert(sig->as.fn.ret->as.inner->kind == RDC_TY_UNKNOWN);
        RdcBlockError error = {0};
        RdcParsedProgram recovered = {.errors = &error};
        assert(rdc_checker_collect(&c, &recovered) == RDC_CHECK_UNIMPLEMENTED);
        assert(c.diagnostics.count == 2 && signature(&c, "f") == sig);
    }
    rdc_checker_free(&c);
    rdc_checker_free(&c);
    assert(!c.structs && !c.enums && !c.functions.count && !c.diagnostics.count);
}

static void stress(void) {
    enum { N = 2000, DEPTH = 200 };
    static char source[N * 100 + 1024];
    size_t pos = 0;
    for (size_t i = 0; i < N; ++i) {
        int n = snprintf(source + pos, sizeof source - pos,
                         "struct S%zu { id: i64 } enum E%zu { V%zu(x: S%zu) } "
                         "fn f%zu(e: E%zu) -> ![S%zu] {}\n", i, i, i, i, i, i, i);
        assert(n > 0 && (size_t)n < sizeof source - pos);
        pos += (size_t)n;
    }
    char type[DEPTH * 2 + 8];
    memset(type, '[', DEPTH);
    memcpy(type + DEPTH, "E0", 2);
    memset(type + DEPTH + 2, ']', DEPTH);
    type[DEPTH * 2 + 2] = 0;
    int n = snprintf(source + pos, sizeof source - pos, "fn deep() -> %s {}", type);
    assert(n > 0 && (size_t)n < sizeof source - pos);
    RdcChecker c = {0};
    collect(&c, source);
    assert(!c.diagnostics.count && c.enum_count == N && c.struct_count == rdc_builtin_struct_count + N);
    display(signature(&c, "deep")->as.fn.ret, type);
    display(signature(&c, "f1999"), "fn(E1999) -> ![S1999]");
    display(c.enums[N - 1].variants[0].payload[0].ty, "S1999");
    rdc_checker_free(&c);
}

static void wide_payload(void) {
    enum { count = 10000 };
    static char decl[6 * count + 32] = "enum Wide { Large(";
    static char call[4 * count + 16] = "Large(";
    char *field = decl + strlen(decl), *arg = call + strlen(call);
    /* Payload names may repeat. The fix still lists every position. */
    for (size_t i = 0; i < count; ++i) {
        memcpy(field + 6 * i, "x:i64,", 6);
        memcpy(arg + 4 * i, "x:1,", 4);
    }
    strcpy(field + 6 * count, ") }");
    strcpy(arg + 4 * count, ")");
    RdcChecker c = {0};
    collect(&c, decl);
    expr(&c, call, "Wide");
    assert(!c.diagnostics.count);
    expr(&c, "Large()", "Wide");
    assert(c.diagnostics.count == 1);
    same(c.diagnostics.items[0].message, "variant `Large` takes 10000 payload fields");
    RdcText fix = c.diagnostics.items[0].fix;
    const char prefix[] = "write `Large(";
    assert(fix.len == sizeof prefix - 1 + 10 * count);
    assert(!memcmp(fix.data, prefix, sizeof prefix - 1));
    assert(!memcmp(fix.data + fix.len - 20, "x: value, x: value)`", 20));
    rdc_checker_free(&c);
}

#ifdef RDC_TEST_ALLOC
static size_t calls, fail_at = SIZE_MAX;

void *test_malloc(size_t size) {
    return calls++ == fail_at ? NULL : malloc(size);
}

void *test_realloc(void *ptr, size_t size) {
    return calls++ == fail_at ? NULL : realloc(ptr, size);
}

static void failures(void) {
    RdcLexed lex;
    RdcParsedProgram program;
    assert(rdc_lex(invalid, sizeof invalid - 1, &lex) == RDC_LEX_OK && !lex.error_count);
    assert(rdc_parse_program(&lex, &program) == RDC_PARSE_OK && !program.errors);
    RdcChecker c = {.file = TEXT("test.rd")};
    collect(&c, "enum Old { Tag } struct Held { x: Missing } fn keep() -> ![Old] {}");
    const RdcTy *keep = signature(&c, "keep");
    c.current_ret = keep->as.fn.ret;
    assert(rdc_scopes_declare(&c.scopes, TEXT("local"), c.current_ret, false) == RDC_DECLARE_OK);
    for (size_t i = 0;; ++i) {
        calls = 0;
        fail_at = i;
        RdcCheckStatus status = rdc_checker_collect(&c, &program);
        fail_at = SIZE_MAX;
        if (status == RDC_CHECK_OK) {
            assert(calls == i && c.diagnostics.count == 16 && !c.current_ret && !c.scopes.count);
            assert(!rdc_scopes_lookup(&c.functions, TEXT("keep")));
            expr(&c, "test()", "void");
            break;
        }
        assert(status == RDC_CHECK_NO_MEMORY && c.diagnostics.count == 1);
        assert(signature(&c, "keep") == keep && c.current_ret == keep->as.fn.ret);
        same(c.diagnostics.items[0].message, "unknown type `Missing`");
        expr(&c, "Tag", "Old");
        expr(&c, "local", "![Old]");
        expr(&c, "keep()", "![Old]");
    }
    rdc_program_free(&program);
    rdc_lex_free(&lex);
    rdc_checker_free(&c);
}
#endif

int main(void) {
    builtins();
    declarations();
    diagnostics();
    reuse();
    stress();
    wide_payload();
#ifdef RDC_TEST_ALLOC
    failures();
#endif
    return 0;
}
