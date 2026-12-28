/* From the repository root, with CFLAGS="-std=c11 -O2 -Wall -Wextra -Wpedantic -Werror":
 * src="compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c"
 * src="$src compiler/diagnostic.c compiler/types.c compiler/builtins.c compiler/methods.c"
 * cc $CFLAGS $src compiler/scopes.c compiler/check.c compiler/tests/collect.c -o collect-test
 * for f in lexer expr block scopes check; do
 *   cc $CFLAGS -Dmalloc=test_malloc -Drealloc=test_realloc -Dfree=test_free -c compiler/$f.c -o $f.o
 * done
 * src="compiler/program.c compiler/diagnostic.c compiler/types.c compiler/builtins.c compiler/methods.c"
 * cc $CFLAGS -DRDC_TEST_ALLOC $src lexer.o expr.o block.o scopes.o check.o compiler/tests/collect.c -o collect-fail-test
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

typedef enum { COLLECT, CHECK, REPL } Mode;

/* The checker must outlive both the syntax tree and the source. */
static RdcCheckStatus run(RdcChecker *c, const char *source, Mode mode) {
    size_t len = strlen(source);
    char *copy = malloc(len + 1);
    assert(copy);
    memcpy(copy, source, len + 1);
    RdcLexed lex;
    RdcParsedProgram program;
    assert(rdc_lex(copy, len, &lex) == RDC_LEX_OK && !lex.error_count);
    assert(rdc_parse_program(&lex, &program) == RDC_PARSE_OK && !program.errors);
    RdcCheckStatus status = mode == COLLECT ? rdc_checker_collect(c, &program)
                                           : rdc_check_program(c, &program, mode == REPL);
    rdc_program_free(&program);
    rdc_lex_free(&lex);
    memset(copy, 'x', len);
    free(copy);
    return status;
}

static void collect(RdcChecker *c, const char *source) {
    assert(run(c, source, COLLECT) == RDC_CHECK_OK);
}

static void check(RdcChecker *c, const char *source, Mode mode) {
    assert(run(c, source, mode) == RDC_CHECK_OK);
    assert(!c->scopes.count && !c->scopes.depth && !c->current_ret);
    if (mode != REPL) assert(!c->last_expr_ty);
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
    assert(status == RDC_CHECK_OK);
    display(out, want);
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
    expr(&c, "task.spawn(print, \"x\")", "task.Handle<void>");
    expr(&c, "task.map([1], str)", "[str]");
    expr(&c, "task.join(task.spawn(Error, \"x\"))", "Error");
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
    static char decl[6 * count + 128] = "enum Wide { Large(";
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
    strcat(decl, "\nfn f(v: Wide) -> void { match v { Large => 1 } }\nfn main() -> void {}");
    check(&c, decl, CHECK);
    assert(c.diagnostics.count == 1);
    same(c.diagnostics.items[0].code, "E0214");
    fix = c.diagnostics.items[0].fix;
    assert(fix.len == sizeof prefix - 1 + 8 * count);
    assert(!memcmp(fix.data, prefix, sizeof prefix - 1));
    assert(!memcmp(fix.data + fix.len - 16, "x: i64, x: i64)`", 16));
    rdc_checker_free(&c);
}

static void bodies(void) {
    RdcChecker c = {.file = TEXT("test.rd")};
    check(&c, "struct Row { id: i64, names: [str] }\n"
              "enum Event { Ready, Data(row: Row) }\n"
              "fn read(row: Row) -> !Row { row.id = 1\nrow.names[0] = \"s\"\nreturn row }\n"
              "fn other(row: str) -> str { return row }\n"
              "fn implicit() -> !void { return print(\"ok\") }\n"
              "fn lists() -> ![str] { return Ok([]) }\n"
              "fn main() -> !void {\n"
              "let row: Row = read(Row { id: 0, names: [] })?\n"
              "let by_id: {i64: Row} = {}\nby_id[1] = row\n"
              "var event: Event = Ready\nevent = Data(row: by_id[1])\n"
              "let other: str = other(\"a\")\n"
              "var read: [str] = lists()?\nread = []\n"
              "var Ready: i64 = 1\nReady = Ready + 1\nreturn\n}\n"
              "fn after() -> Event { return Ready }", CHECK);
    assert(!c.diagnostics.count);
    display(signature(&c, "read"), "fn(Row) -> !Row");

    /* The body pass resolves the original annotations with all globals
     * visible. Earlier collected signatures keep their source-order types. */
    check(&c, "fn get(x: Later) -> Later { return x }\nstruct Later {}\n"
              "fn main() -> void { let x: Later = get(Later {}) }", CHECK);
    assert(c.diagnostics.count == 2);
    same(c.diagnostics.items[0].message, "unknown type `Later`");
    display(signature(&c, "get"), "fn(unknown) -> unknown");
    check(&c, "fn f() -> bool { return true }\nfn f() -> i64 { return 1 }\n"
              "fn main() -> void { let n: i64 = f() }", CHECK);
    assert(c.diagnostics.count == 1);
    same(c.diagnostics.items[0].code, "E0204");
    check(&c, "fn helper() -> i64 { return 1\nreturn true }", CHECK);
    assert(c.diagnostics.count == 2);
    same(c.diagnostics.items[0].code, "E0301");
    RdcDiagnostic d = c.diagnostics.items[1];
    same(d.code, "E0207");
    same(d.message, "missing `main`");
    same(d.fix, "add `fn main() -> !void { ... }`");
    assert(!d.span.start.offset && !d.span.end.offset);
    assert(d.span.start.line == 1 && d.span.start.column == 1);
    assert(d.span.end.line == 1 && d.span.end.column == 1);

    check(&c, "fn main() -> Missing {}", CHECK);
    const char *codes[] = {"E0259", "E0259", "E0206", "E0259", "E0208"};
    assert(c.diagnostics.count == COUNT(codes));
    for (size_t i = 0; i < COUNT(codes); ++i) same(c.diagnostics.items[i].code, codes[i]);
    check(&c, "fn main() -> void { let xs: [i64] = []\n"
              "xs.len = 1\nxs[false] = \"s\"\nxs = []\nfs.read = 1 }", CHECK);
    assert(c.diagnostics.count == 4);
    same(c.diagnostics.items[0].message, "`[i64]` has no field `len`");
    same(c.diagnostics.items[1].message, "expected i64, got bool");
    same(c.diagnostics.items[2].message, "expected i64, got str");
    same(c.diagnostics.items[3].code, "E0220");
    rdc_checker_free(&c);
}

static const char invalid_bodies[] =
    "// 🐴\n"
    "fn main(arg: i64, arg: str) -> bool {\n"
    "    let arg: str = 1\n"
    "    arg = \"x\"\n"
    "    var name: bool = false\n"
    "    name = 0\n"
    "    missing = !1\n"
    "    (name) = true\n"
    "    fs.read(\"x\")\n"
    "}\n"
    "fn needs() -> [str] { return }\n"
    "fn fails() -> void { return false }\n";

typedef struct {
    size_t line, col, end_line, end_col;
    const char *code, *message, *fix, *expected, *actual;
} ExpectedDiagnostic;

static void check_diagnostics(const char *source, const ExpectedDiagnostic *want, size_t count) {
    RdcChecker c = {.file = TEXT("test.rd")};
    check(&c, source, CHECK);
    assert(c.diagnostics.count == count);
    for (size_t i = 0; i < count; ++i) {
        const RdcDiagnostic *d = &c.diagnostics.items[i];
        same(d->file, "test.rd");
        same(d->code, want[i].code);
        same(d->message, want[i].message);
        same(d->fix, want[i].fix);
        if (want[i].expected) {
            same(d->expected, want[i].expected);
            same(d->actual, want[i].actual);
        } else assert(!d->expected.data && !d->actual.data);
        assert(d->span.start.line == want[i].line && d->span.start.column == want[i].col);
        assert(d->span.end.line == want[i].end_line && d->span.end.column == want[i].end_col);
    }
    rdc_checker_free(&c);
}

static void body_diagnostics(void) {
    static const char duplicate[] = "use a different name, or assign with `=` if it is `var`";
    static const ExpectedDiagnostic want[] = {
        {2, 1, 10, 2, "E0205", "`main` takes no parameters",
         "use `env.args()` to read command-line arguments", NULL, NULL},
        {2, 1, 10, 2, "E0206", "`main` must return `void` or `!void`",
         "change the return type to `!void`", NULL, NULL},
        {2, 19, 2, 22, "E0260", "`arg` is already declared in this block", duplicate, NULL, NULL},
        {3, 5, 3, 21, "E0301", "expected str, got i64",
         "convert the value with `str(...)`, or change the declared type to `i64`", "str", "i64"},
        {3, 5, 3, 21, "E0260", "`arg` is already declared in this block", duplicate, NULL, NULL},
        {4, 5, 4, 8, "E0220", "cannot reassign `let` binding `arg`",
         "declare `arg` with `var` if it must be reassigned", NULL, NULL},
        {4, 5, 4, 14, "E0301", "expected i64, got str",
         "convert the value with `i64.parse(...)`, or change the declared type to `str`", "i64", "str"},
        {6, 5, 6, 13, "E0301", "expected bool, got i64",
         "change the declared type to `i64`, or convert the assignment to `bool`", "bool", "i64"},
        {7, 5, 7, 12, "E0221", "unknown name `missing`",
         "declare it with `let` or `var` before assigning", NULL, NULL},
        {7, 15, 7, 17, "E0301", "expected bool, got i64",
         "change the declared type to `i64`, or convert the ! to `bool`", "bool", "i64"},
        {8, 5, 8, 11, "E0223", "invalid assignment target",
         "assign to a name, field, or index", NULL, NULL},
        {9, 5, 9, 17, "E0213", "unused `!str` value",
         "consume it with `?`, `match`, or `return`", NULL, NULL},
        {2, 37, 10, 2, "E0208", "function `main` must return bool",
         "add `return ...` with a value of type bool", NULL, NULL},
        {11, 23, 11, 29, "E0209", "expected a return value of type [str]",
         "write `return ...` with a [str] value", NULL, NULL},
        {12, 22, 12, 34, "E0210", "void function cannot return bool",
         "remove the return value, or change the function return type", NULL, NULL}
    };
    check_diagnostics(invalid_bodies, want, COUNT(want));
}

static const char invalid_loops[] =
    "// 🐴\n"
    "fn main() -> !void {\n"
    "    break\n"
    "    if 1 { continue } else if \"x\" { break } else { !1 }\n"
    "    while 1 { break }\n"
    "    for i: str in false .. !1 where i {\n"
    "        i = \"x\"\n"
    "        let i: str = \"x\"\n"
    "        continue\n"
    "    }\n"
    "    for row: i64 in \"x\" { break }\n"
    "    let values: [str] = []\n"
    "    for x: bool in values where x { continue }\n"
    "    continue\n"
    "}\n";

static void loop_diagnostics(void) {
    static const char outside[] = "`break`/`continue` used outside a loop";
    static const char move[] = "move this inside `for` or `while`";
    static const char negate[] = "change the declared type to `i64`, or convert the ! to `bool`";
    static const ExpectedDiagnostic want[] = {
        {3, 5, 3, 10, "E0211", outside, move, NULL, NULL},
        {4, 5, 4, 56, "E0301", "expected bool, got i64",
         "change the declared type to `i64`, or convert the if condition to `bool`", "bool", "i64"},
        {4, 12, 4, 20, "E0211", outside, move, NULL, NULL},
        {4, 28, 4, 56, "E0301", "expected bool, got str",
         "change the declared type to `str`, or convert the if condition to `bool`", "bool", "str"},
        {4, 37, 4, 42, "E0211", outside, move, NULL, NULL},
        {4, 52, 4, 54, "E0301", "expected bool, got i64", negate, "bool", "i64"},
        {5, 5, 5, 22, "E0301", "expected bool, got i64",
         "change the declared type to `i64`, or convert the while condition to `bool`", "bool", "i64"},
        {6, 28, 6, 30, "E0301", "expected bool, got i64", negate, "bool", "i64"},
        {6, 25, 6, 30, "E0301", "expected i64, got bool",
         "change the declared type to `bool`, or convert the range start to `i64`", "i64", "bool"},
        {6, 25, 6, 30, "E0301", "expected i64, got bool",
         "change the declared type to `bool`, or convert the range end to `i64`", "i64", "bool"},
        {6, 5, 10, 6, "E0301", "expected i64, got str",
         "convert the value with `i64.parse(...)`, or change the declared type to `str`", "i64", "str"},
        {6, 5, 10, 6, "E0301", "expected bool, got str",
         "change the declared type to `str`, or convert the where clause to `bool`", "bool", "str"},
        {7, 9, 7, 10, "E0220", "cannot reassign `let` binding `i`",
         "declare `i` with `var` if it must be reassigned", NULL, NULL},
        {8, 9, 8, 25, "E0260", "`i` is already declared in this block",
         "use a different name, or assign with `=` if it is `var`", NULL, NULL},
        {11, 5, 11, 34, "E0212", "`for` needs a list, got str",
         "iterate a `[T]` value, or use `for i: i64 in a..b`", "[T]", "str"},
        {13, 5, 13, 47, "E0301", "expected bool, got str",
         "change the declared type to `str`, or convert the loop variable to `bool`", "bool", "str"},
        {14, 5, 14, 13, "E0211", outside, move, NULL, NULL}
    };
    check_diagnostics(invalid_loops, want, COUNT(want));
}

static const char valid_loops[] =
    "fn main() -> !void {\n"
    "var xs: [str] = []\n"
    "for xs: str in xs where xs != \"\" {\n"
    "    for xs: str in [xs] { if xs == \"skip\" { continue } }\n"
    "    while xs.len() > 0 { let xs: bool = true\nif xs { break } }\n"
    "    if true { let xs: i64 = 1 } else { let xs: bool = false }\n"
    "    print(xs)\ncontinue\n"
    "}\n"
    "xs = []\n"
    "for i: i64 in 0..xs.len() where i > 0 { if true { break } else { continue } }\n"
    "for entry: ![str] in [Ok([])] { xs = entry? }\n"
    "for m: {str: i64} in [{}] { m[\"ok\"] = 1 }\n"
    "}\n";

static void control_flow(void) {
    RdcChecker c = {.file = TEXT("test.rd")};
    check(&c, valid_loops, CHECK);
    assert(!c.diagnostics.count);
    check(&c, "fn main() -> void { if true { let x: bool = true } else { x = 1 }\n"
              "for i: i64 in 0..1 { break }\ni = 2\nwhile true { continue }\ncontinue }\n"
              "fn next() -> void { break }", CHECK);
    assert(c.diagnostics.count == 4);
    same(c.diagnostics.items[0].message, "unknown name `x`");
    same(c.diagnostics.items[1].message, "unknown name `i`");
    same(c.diagnostics.items[2].code, "E0211");
    same(c.diagnostics.items[3].code, "E0211");
    check(&c, "fn main() -> void {}\n"
              "fn a() -> i64 { if true { return 1 } else if false { return 2 } }\n"
              "fn b() -> i64 { while true { return 1 } }\n"
              "fn c() -> i64 { for n: i64 in [1] { return n } }\n"
              "fn d() -> i64 { if true {} else if false { return 2 } else { return 3 } }\n"
              "fn e(x: bool) -> i64 { if x { return 1 } else if !x { return 2 } "
              "else { if x { return 3 } else { return 4 } }\nbreak }\n"
              "fn f() -> i64 { if false {}\nreturn 1\nif true {} }", CHECK);
    assert(c.diagnostics.count == 5);
    same(c.diagnostics.items[0].message, "function `a` must return i64");
    same(c.diagnostics.items[1].message, "function `b` must return i64");
    same(c.diagnostics.items[2].message, "function `c` must return i64");
    same(c.diagnostics.items[3].message, "function `d` must return i64");
    same(c.diagnostics.items[4].code, "E0211");
    check(&c, "fn main() -> !void { [1].get(0)\nif true { Ok(1) }\n"
              "while false { Ok(1) }\nfor i: i64 in [] { Ok(i) } }", REPL);
    assert(c.diagnostics.count == 3);
    for (size_t i = 0; i < 3; ++i) same(c.diagnostics.items[i].code, "E0213");
    display(c.last_expr_ty, "!i64");
    rdc_checker_free(&c);
}

static void deep_control(void) {
    enum { chain = 10000, depth = 240 };
    static char source[32 * chain + 128] = "fn main() -> void {}\nfn f() -> i64 { ";
    RdcChecker c = {0};
    char *p = source + strlen(source);
    const char branch[] = "if true { return 1 } else ";
    for (size_t i = 0; i < chain; ++i) {
        memcpy(p, branch, sizeof branch - 1);
        p += sizeof branch - 1;
    }
    strcpy(p, "{ return 2 } }");
    check(&c, source, CHECK);
    assert(!c.diagnostics.count);
    strcpy(p, "{} }");
    check(&c, source, CHECK);
    assert(c.diagnostics.count == 1);
    same(c.diagnostics.items[0].code, "E0208");

    strcpy(source, "fn main() -> void { ");
    p = source + strlen(source);
    const char loop[] = "for x: i64 in [] where x > 0 { ";
    for (size_t i = 0; i < depth; ++i) {
        memcpy(p, loop, sizeof loop - 1);
        p += sizeof loop - 1;
    }
    strcpy(p, "continue");
    p += strlen(p);
    memset(p, '}', depth + 1);
    p[depth + 1] = 0;
    check(&c, source, CHECK);
    assert(!c.diagnostics.count);
    rdc_checker_free(&c);
}

static const char invalid_match[] =
    "// 🐴\n"
    "enum Choice { Empty, Pair(x: i64, y: [!str]), Other, Last }\n"
    "fn f(v: Choice, r: ![i64]) -> i64 {\n"
    "    match v {\n"
    "        Pair(z: bool) => { z = true }\n"
    "        Pair => 1\n"
    "        Empty(arg: Missing) => { arg = 1 }\n"
    "        Bad => 1\n"
    "        Pair(x: i64, x: [!str]) => x\n"
    "    }\n"
    "    match r {\n"
    "        Ok => 1\n"
    "        Err(e: i64) => { let e: i64 = 1 }\n"
    "        Nope => 1\n"
    "    }\n"
    "    match 1 { true => 1, Pair => 2 }\n"
    "    match r { Err => fs.read(\"f\") }\n"
    "}\n"
    "fn main() -> void {}\n";

static void match_diagnostics(void) {
    static const char typed[] = "write `Pair(x: i64, y: [!str])`";
    static const char duplicate[] = "use a different name, or assign with `=` if it is `var`";
    static const ExpectedDiagnostic want[] = {
        {5, 9, 5, 22, "E0214", "variant `Pair` has 2 payload fields",
         typed, NULL, NULL},
        {5, 9, 5, 22, "E0214", "payload field `x` expected, got `z`",
         "bind `x`", NULL, NULL},
        {5, 9, 5, 22, "E0301", "expected i64, got bool",
         "change the declared type to `bool`, or convert the match payload to `i64`", "i64", "bool"},
        {5, 28, 5, 29, "E0220", "cannot reassign `let` binding `z`",
         "declare `z` with `var` if it must be reassigned", NULL, NULL},
        {6, 9, 6, 13, "E0214", "variant `Pair` needs a typed payload",
         typed, NULL, NULL},
        {7, 9, 7, 28, "E0216", "variant `Empty` has no payload",
         "write `Empty`", NULL, NULL},
        {7, 34, 7, 37, "E0221", "unknown name `arg`",
         "declare it with `let` or `var` before assigning", NULL, NULL},
        {8, 9, 8, 12, "E0217", "enum `Choice` has no variant `Bad`",
         "use one of the declared variants", NULL, NULL},
        {9, 9, 9, 32, "E0214", "payload field `y` expected, got `x`",
         "bind `y`", NULL, NULL},
        {9, 9, 9, 32, "E0260", "`x` is already declared in this block",
         duplicate, NULL, NULL},
        {4, 5, 10, 6, "E0219", "non-exhaustive match; missing Other, Last",
         "add arms for Other, Last", NULL, NULL},
        {12, 9, 12, 11, "E0214", "Ok payload must be typed",
         "write `Ok(value: [i64])`", NULL, NULL},
        {13, 9, 13, 20, "E0301", "expected Error, got i64",
         "change the declared type to `i64`, or convert the Err payload to `Error`", "Error", "i64"},
        {13, 26, 13, 40, "E0260", "`e` is already declared in this block",
         duplicate, NULL, NULL},
        {14, 9, 14, 13, "E0215", "`!T` is matched with `Ok` and `Err`, not `Nope`",
         "use `Ok(value: T)` and `Err(error: Error)`", NULL, NULL},
        {16, 15, 16, 19, "E0301", "expected bool, got i64",
         "change the declared type to `i64`, or convert the match to `bool`", "bool", "i64"},
        {16, 26, 16, 30, "E0218", "cannot match on i64",
         "match an enum, `bool`, or `!T` value", NULL, NULL},
        {17, 15, 17, 18, "E0214", "Err payload must be typed",
         "write `Err(error: Error)`", NULL, NULL},
        {17, 22, 17, 34, "E0213", "unused `!str` value",
         "consume it with `?`, `match`, or `return`", NULL, NULL},
        {17, 5, 17, 36, "E0219", "non-exhaustive match; missing Ok",
         "add arms for Ok", NULL, NULL},
        {3, 35, 18, 2, "E0208", "function `f` must return i64",
         "add `return ...` with a value of type i64", NULL, NULL}
    };
    check_diagnostics(invalid_match, want, COUNT(want));
}

static const char valid_match[] =
    "enum Value { Some(x: [!i64]), None }\n"
    "fn read(v: !Value) -> i64 {\n"
    "    match v {\n"
    "        Ok(v: Value, ignored: Missing) => {\n"
    "            match v {\n"
    "                Some(x: [!i64]) => {\n"
    "                    match x[0] {\n"
    "                        Ok(x: i64) => return x\n"
    "                        Err(x: Error) => return 1\n"
    "                    }\n"
    "                }\n"
    "                None => { if true { return 2 } else { return 3 } }\n"
    "            }\n"
    "        }\n"
    "        Err(v: Error) => return 4\n"
    "    }\n"
    "}\n"
    "fn run(v: !void) -> void {\n"
    "    var x: bool = true\n"
    "    while x {\n"
    "        match v { Ok => { continue }, Err(x: Error) => { break } }\n"
    "        x = false\n"
    "    }\n"
    "}\n"
    "fn main() -> void {}";

static void matches(void) {
    RdcChecker c = {0};
    check(&c, valid_match, CHECK);
    assert(!c.diagnostics.count);
    /* An empty match and an incomplete match with all returning arms both
     * satisfy the return analysis. A wildcard does not skip later arms. */
    check(&c, "fn f() -> i64 { match true {} }\n"
              "fn g() -> i64 { match true { true => return 1, true => return 2 } }\n"
              "fn h() -> i64 { match false { _ => return 1, _ => { break } } }\n"
              "fn main() -> void {}", CHECK);
    assert(c.diagnostics.count == 4);
    same(c.diagnostics.items[0].message, "non-exhaustive match; missing true, false");
    same(c.diagnostics.items[1].message, "non-exhaustive match; missing false");
    same(c.diagnostics.items[2].code, "E0211");
    same(c.diagnostics.items[3].message, "function `h` must return i64");
    check(&c, "enum E { Zero, One, Zero }\n"
              "fn f(v: E) -> void { match v { One => 1 } }\n"
              "fn main() -> void {}", CHECK);
    assert(c.diagnostics.count == 1);
    same(c.diagnostics.items[0].message, "non-exhaustive match; missing Zero, Zero");
    check(&c, "fn main() -> void { 1\nmatch true { _ => fs.read(\"a\") } }", REPL);
    assert(c.diagnostics.count == 1);
    same(c.diagnostics.items[0].code, "E0213");
    display(c.last_expr_ty, "i64");
    rdc_checker_free(&c);
}

static void deep_match(void) {
    enum { depth = 220, width = 10000 };
    static char source[12 * width + 128] = "fn main() -> void { match true { ";
    char *p = source + strlen(source);
    for (size_t i = 0; i < width; ++i) {
        memcpy(p, "true => 1, ", 11);
        p += 11;
    }
    strcpy(p, "false => 0 } }");
    RdcChecker c = {0};
    check(&c, source, CHECK);
    assert(!c.diagnostics.count);
    strcpy(source, "fn main() -> void {}\nfn f(v: !i64) -> i64 { ");
    p = source + strlen(source);
    const char prefix[] = "match v { Ok(x: i64) => { ";
    const char suffix[] = " } Err(e: Error) => return 0 }";
    for (size_t i = 0; i < depth; ++i) {
        memcpy(p, prefix, sizeof prefix - 1);
        p += sizeof prefix - 1;
    }
    strcpy(p, "return x");
    p += strlen(p);
    for (size_t i = 0; i < depth; ++i) {
        memcpy(p, suffix, sizeof suffix - 1);
        p += sizeof suffix - 1;
    }
    strcpy(p, " }");
    check(&c, source, CHECK);
    assert(!c.diagnostics.count);
    rdc_checker_free(&c);
}

static const char valid_interp[] =
    "struct Row { name: str, xs: [i64] }\n"
    "fn twice(x: i64) -> i64 { return x + x }\n"
    "fn format(r: Row, result: !str) -> !str {\n"
    "    let x: [i64] = r.xs\n"
    "    if true {\n"
    "        let x: str = r.name\n"
    "        print(\"🐴 {x.trim()} {r.xs.len()} \\{not_a_name\\}\")\n"
    "    }\n"
    "    for x: i64 in x where \"{x}\" != \"\" { print(\"{twice(x)}\") }\n"
    "    match result {\n"
    "        Ok(x: str) => print(\"{x.trim()}\")\n"
    "        Err(x: Error) => print(\"{x.msg}\")\n"
    "    }\n"
    "    return \"{x[0]} {1.5} {true} {1ms} {result?} {\"test\".len()} {fs}\"\n"
    "}\n"
    "fn main() -> void {}\n";

static const char invalid_interp[] =
    "// 🐴\n"
    "fn main() -> void {\n"
    "    let ids: [i64] = [1]\n"
    "    print(\"🐴 {} {ids} {@} {ids[false]} {missing_long} {i:02} { }\")\n"
    "    let wrong: i64 = \"{[1]}:{ids.get(0)}:{ids.len}\"\n"
    "    print(\"{{x}} {1 +} {match true { Ok(value) => 1 }}\")\n"
    "    print(\"{fs.read(\"file\")?} {true\\nfalse}\")\n"
    "}\n";

static void interpolation(void) {
    static const char types[] =
        "interpolate i64, f64, bool, str, Duration, or a field of those types";
    static const ExpectedDiagnostic want[] = {
        {4, 11, 4, 66, "E0254", "empty interpolation `{}`",
         "put a name or field inside `{}`, or write `\\{\\}`", NULL, NULL},
        {4, 11, 4, 66, "E0256", "cannot interpolate [i64]",
         types, NULL, NULL},
        {4, 11, 4, 66, "E0255", "invalid interpolation `{@}`",
         "use `{name}`, `{name.field}`, `{xs[0]}`, `{s.trim()}`, or `{f(x)}`", NULL, NULL},
        {1, 5, 1, 10, "E0301", "expected i64, got bool",
         "change the declared type to `bool`, or convert the index to `i64`", "i64", "bool"},
        {1, 1, 1, 13, "E0221", "unknown name `missing_long`",
         "declare it before use, or check the spelling", NULL, NULL},
        {1, 2, 1, 3, "E0163", "expected the end of the interpolation expression",
         "use a single expression inside `{...}`", NULL, NULL},
        {1, 2, 1, 2, "E0163", "expected an expression",
         "write a literal, name, call, list, map, or struct literal", NULL, NULL},
        {5, 22, 5, 52, "E0256", "cannot interpolate [i64]",
         types, NULL, NULL},
        {5, 22, 5, 52, "E0256", "cannot interpolate !i64",
         types, NULL, NULL},
        {5, 22, 5, 52, "E0256", "cannot interpolate fn() -> i64",
         types, NULL, NULL},
        {5, 5, 5, 52, "E0301", "expected i64, got str",
         "convert the value with `i64.parse(...)`, or change the declared type to `str`", "i64", "str"},
        {1, 3, 1, 3, "E0161", "expected `:` in map literal",
         "insert `:`", NULL, NULL},
        {1, 4, 1, 4, "E0163", "expected an expression",
         "write a literal, name, call, list, map, or struct literal", NULL, NULL},
        {1, 1, 1, 6, "E0163", "`match` is a statement, not an expression",
         "declare a typed mutable binding (e.g. `var n: i64 = 0`) before a standalone "
         "match, then assign to it in each arm", NULL, NULL},
        {1, 22, 1, 23, "E0147", "missing type on match payload `value`",
         "write `Ok(value: Type)`", NULL, NULL},
        {1, 1, 1, 17, "E0234", "`?` requires the enclosing function to return `!T`",
         "change the return type to `!void` or another `!T`", NULL, NULL}
    };
    RdcChecker c = {.file = TEXT("test.rd")};
    check(&c, valid_interp, CHECK);
    assert(!c.diagnostics.count);
    check(&c, "fn main() -> !void { \"{fs.read(\"x\")?}\" }", REPL);
    assert(!c.diagnostics.count);
    display(c.last_expr_ty, "str");
    check(&c, "fn main() -> !void { \"{fs.read(\"x\")}\" }", REPL);
    assert(c.diagnostics.count == 1);
    same(c.diagnostics.items[0].message, "cannot interpolate !str");
    display(c.last_expr_ty, "str");
    rdc_checker_free(&c);
    check_diagnostics(invalid_interp, want, COUNT(want));
}

static const char valid_tasks[] =
    "struct Row { name: str }\n"
    "fn fetch(x: i64) -> !Row { return Row { name: str(x) } }\n"
    "fn run(n: i64) -> task.Handle<!Row> { return task.spawn(fetch, n) }\n"
    "fn groups(x: [Row]) -> ![Row] { return Ok(x) }\n"
    "fn main() -> !void {\n"
    "    let task: i64 = 1\n"
    "    let fetch: bool = false\n"
    "    let handle: task.Handle<!Row> = task.spawn<Unused>(work: fetch, arg: task)\n"
    "    let row: Row = task.join(h: handle)?\n"
    "    let rows: [!Row] = task.map(input: [1], work: fetch, workers: 0)\n"
    "    let handles: [task.Handle<!Row>] = task.map([1,2], run, -1)\n"
    "    let result: ![Row] = task.join(task.spawn(groups, []))\n"
    "    let nested: task.Handle<task.Handle<!Row>> = task.spawn(run, 1)\n"
    "    print(\"{task.join(task.join(nested))?.name}\")\n"
    "    for h: task.Handle<!Row> in handles { print(task.join(h)?.name) }\n"
    "    match task.join(handle) { Ok(x: Row) => print(x.name), Err(e: Error) => print(e.msg) }\n"
    "}\n";

static const char invalid_tasks[] =
    "// 🐴\n"
    "fn work(n: i64) -> !i64 { return n }\n"
    "fn pair(a: i64, b: bool) -> str { return \"a\" }\n"
    "fn main() -> void {\n"
    "    task.spawn(bad: !1)\n"
    "    task.spawn(work: (work), arg: !1)\n"
    "    task.spawn(work: missing_callback, arg: !1)\n"
    "    let h: task.Handle<str> = task.spawn(pair, !1)\n"
    "    let a: task.Handle<i64> = task.spawn(work, arg: false)\n"
    "    task.join(never_called, !1)\n"
    "    task.join(x: false)\n"
    "    task.join(task.spawn(work, 1))\n"
    "    task.map(!1)\n"
    "    task.map(xs: [!1], work: pair, workers: false)\n"
    "    task.map(xs: 1, work: pair)\n"
    "    task.map(xs: false, work: missing_callback, workers: \"two\")\n"
    "    task.map(xs: [1], work: fs.read)\n"
    "    task.map(xs: [false], work: work, workers: 1)\n"
    "    task.join(no_handle_name)\n"
    "}\n";

static void tasks(void) {
    static const ExpectedDiagnostic want[] = {
        {5, 5, 5, 24, "E0247", "`task.spawn` takes a function and one argument",
         "write `task.spawn(work, arg)` with a named function", NULL, NULL},
        {6, 16, 6, 28, "E0248", "`task.spawn` needs a named function",
         "pass a function name, not a closure", NULL, NULL},
        {7, 16, 7, 38, "E0221", "unknown name `missing_callback`",
         "declare the function before spawning it", NULL, NULL},
        {8, 42, 8, 46, "E0249", "`pair` must take exactly one argument to be spawned",
         "give the function a single parameter", NULL, NULL},
        {9, 48, 9, 58, "E0301", "expected i64, got bool",
         "change the declared type to `bool`, or convert the task argument to `i64`", "i64", "bool"},
        {9, 5, 9, 59, "E0301", "expected task.Handle<i64>, got task.Handle<!i64>",
         "change the declared type to `task.Handle<!i64>`, or convert the binding to `task.Handle<i64>`",
         "task.Handle<i64>", "task.Handle<!i64>"},
        {10, 5, 10, 32, "E0242", "`task.join` takes one handle",
         "write `task.join(h)`", NULL, NULL},
        {11, 5, 11, 24, "E0243", "`task.join` needs a handle, got bool",
         "pass the value returned by `task.spawn`", "task.Handle<T>", "bool"},
        {12, 5, 12, 35, "E0213", "unused `!i64` value",
         "consume it with `?`, `match`, or `return`", NULL, NULL},
        {13, 5, 13, 17, "E0250", "`task.map` takes a list, a function, and an optional worker count",
         "write `task.map(xs, work)` or `task.map(xs, work, workers)`", NULL, NULL},
        {14, 36, 14, 50, "E0301", "expected i64, got bool",
         "change the declared type to `bool`, or convert the task.map workers to `i64`",
         "i64", "bool"},
        /* The unhinted list checks its first element twice before CLI deduplication. */
        {14, 19, 14, 21, "E0301", "expected bool, got i64",
         "change the declared type to `i64`, or convert the ! to `bool`", "bool", "i64"},
        {14, 19, 14, 21, "E0301", "expected bool, got i64",
         "change the declared type to `i64`, or convert the ! to `bool`", "bool", "i64"},
        {14, 24, 14, 34, "E0249", "`pair` must take exactly one argument",
         "give the function a single parameter", NULL, NULL},
        {15, 14, 15, 19, "E0251", "`task.map` needs a list, got i64",
         "pass a `[T]` as the first argument", "[T]", "i64"},
        {16, 49, 16, 63, "E0301", "expected i64, got str",
         "convert the value with `i64.parse(...)`, or change the declared type to `str`",
         "i64", "str"},
        {16, 25, 16, 47, "E0221", "unknown name `missing_callback`",
         "declare the function before mapping it", NULL, NULL},
        {17, 23, 17, 36, "E0248", "`task.map` needs a named function",
         "pass a function name, not a closure", NULL, NULL},
        {18, 14, 18, 25, "E0301", "expected i64, got bool",
         "change the declared type to `bool`, or convert the task.map element to `i64`",
         "i64", "bool"},
        {19, 15, 19, 29, "E0221", "unknown name `no_handle_name`",
         "declare it before use, or check the spelling", NULL, NULL},
        {19, 5, 19, 30, "E0243", "`task.join` needs a handle, got unknown",
         "pass the value returned by `task.spawn`", "task.Handle<T>", "unknown"}
    };
    RdcChecker c = {.file = TEXT("test.rd")};
    check(&c, valid_tasks, CHECK);
    assert(!c.diagnostics.count);
    expr(&c, "task.map([1], run)", "[task.Handle<!Row>]");
    expr(&c, "task.join(task.spawn(groups, []))", "![Row]");
    /* Return type graphs outlive the syntax tree and argument expressions. */
    check(&c, "struct Data { n: i64 }\n"
              "fn work(n: i64) -> ![{str: [!Data]}] { return Ok([]) }\n"
              "fn main() -> !void { task.spawn(work, 1) }", REPL);
    assert(!c.diagnostics.count);
    display(c.last_expr_ty, "task.Handle<![{str: [!Data]}]>");
    expr(&c, "task.join(task.spawn(work, 1))", "![{str: [!Data]}]");
    expr(&c, "task.map([1], work, 3)", "[![{str: [!Data]}]]");
    assert(!c.diagnostics.count);
    display(c.last_expr_ty, "task.Handle<![{str: [!Data]}]>");
    rdc_checker_free(&c);
    check_diagnostics(invalid_tasks, want, COUNT(want));
}

static const char valid_sort[] =
    "struct Row { name: str, id: i64 }\n"
    "fn by_name(x: Row) -> str { return x.name }\n"
    "fn by_id(x: Row) -> i64 { return x.id }\n"
    "fn by_size(x: [Row]) -> i64 { return x.len() }\n"
    "fn by_time(x: Row) -> Duration { return 5ms }\n"
    "fn by_ratio(x: Row) -> f64 { return 0.5 }\n"
    "fn by_flag(x: Row) -> bool { return x.id > 0 }\n"
    "fn main() -> void {\n"
    "    let rows: [Row] = [Row { name: \"a\", id: 1 }]\n"
    "    rows.sort_by(by_name)\n"
    "    rows.sort_by(key: by_id)\n"
    "    rows.sort_by<Missing>(by_time)\n"
    "    [rows].sort_by(by_size)\n"
    "    if true {\n"
    "        let by_flag: str = \"\"\n"
    "        rows.sort_by(by_flag)\n"
    "    }\n"
    "    rows.sort_by(by_ratio)\n"
    "}\n";

static const char invalid_sort[] =
    "// 🐴\n"
    "fn wrong(x: str) -> [str] { return [x] }\n"
    "fn zero() -> i64 { return 0 }\n"
    "fn key(n: i64) -> bool { return n > 0 }\n"
    "fn main() -> void {\n"
    "    let xs: [i64] = [1]\n"
    "    false.sort_by(!1, !2)\n"
    "    never_receiver.sort_by(missing_key)\n"
    "    xs.sort_by()\n"
    "    xs.sort_by(missing_key, !1)\n"
    "    xs.sort_by(by: (key))\n"
    "    xs.sort_by(never_defined)\n"
    "    xs.sort_by(by: wrong)\n"
    "    xs.sort_by(zero)\n"
    "    [].sort_by(key)\n"
    "    let bad: bool = xs.sort_by(str)\n"
    "    [\"x\"].sort_by(print)\n"
    "}\n";

static void sorting(void) {
    static const ExpectedDiagnostic want[] = {
        {7, 5, 7, 26, "E0258", "`bool` has no method `sort_by`",
         "use `sort_by` on a list", NULL, NULL},
        {8, 5, 8, 19, "E0221", "unknown name `never_receiver`",
         "declare it before use, or check the spelling", NULL, NULL},
        {8, 5, 8, 40, "E0258", "`unknown` has no method `sort_by`",
         "use `sort_by` on a list", NULL, NULL},
        {9, 5, 9, 17, "E0244", "`sort_by` takes one named function",
         "write `xs.sort_by(key)`", NULL, NULL},
        {10, 5, 10, 32, "E0244", "`sort_by` takes one named function",
         "write `xs.sort_by(key)`", NULL, NULL},
        {11, 16, 11, 25, "E0248", "`sort_by` needs a named function",
         "pass a function name, not a closure", NULL, NULL},
        {12, 16, 12, 29, "E0221", "unknown name `never_defined`",
         "declare the key function before sorting", NULL, NULL},
        {13, 16, 13, 25, "E0301", "`wrong` must take one i64",
         "write `fn wrong(x: i64) -> ...`", NULL, NULL},
        {13, 16, 13, 25, "E0301", "sort key `wrong` must return an orderable type",
         "return i64, f64, bool, str, or Duration", NULL, NULL},
        {14, 16, 14, 20, "E0301", "`zero` must take one i64",
         "write `fn zero(x: i64) -> ...`", NULL, NULL},
        {15, 5, 15, 7, "E0225", "cannot infer the type of an empty list",
         "add a type, for example `let xs: [i64] = []`", NULL, NULL},
        {15, 16, 15, 19, "E0301", "`key` must take one unknown",
         "write `fn key(x: unknown) -> ...`", NULL, NULL},
        {16, 32, 16, 35, "E0301", "`str` must take one i64",
         "write `fn str(x: i64) -> ...`", NULL, NULL},
        {16, 5, 16, 36, "E0301", "expected bool, got void",
         "change the declared type to `void`, or convert the binding to `bool`", "bool", "void"},
        {17, 19, 17, 24, "E0301", "sort key `print` must return an orderable type",
         "return i64, f64, bool, str, or Duration", NULL, NULL}
    };
    RdcChecker c = {.file = TEXT("test.rd")};
    check(&c, valid_sort, CHECK);
    assert(!c.diagnostics.count);
    expr(&c, "[Row { name: \"x\", id: 1 }].sort_by(by_name)", "void");
    assert(!c.diagnostics.count);
    check(&c, "fn key(i: i64) -> str { return str(i) }\n"
              "fn main() -> void { [1].sort_by(key) }", REPL);
    assert(!c.diagnostics.count);
    display(c.last_expr_ty, "void");
    rdc_checker_free(&c);
    check_diagnostics(invalid_sort, want, COUNT(want));
}

static void repl_and_recovery(void) {
    const char source[] =
        "struct Row { id: i64 }\nfn main() -> !void {\n"
        "fs.read(\"a\")\nlet rows: [Row] = []\nrows.get(0)\nvar later: i64 = 2\n}\n"
        "fn helper() -> void { fs.read(\"b\") }";
    RdcChecker c = {.file = TEXT("test.rd")};
    check(&c, source, CHECK);
    assert(c.diagnostics.count == 3);
    check(&c, source, REPL);
    assert(c.diagnostics.count == 1 && c.diagnostics.items[0].span.start.line == 8);
    same(c.diagnostics.items[0].code, "E0213");
    display(c.last_expr_ty, "!Row");
    const RdcTy *saved = c.last_expr_ty;
    RdcBlockError error = {0};
    RdcParsedProgram recovered = {.errors = &error};
    assert(rdc_check_program(&c, &recovered, false) == RDC_CHECK_UNIMPLEMENTED);
    assert(c.last_expr_ty == saved && c.diagnostics.count == 1);
    same(c.diagnostics.items[0].message, "unused `!str` value");
    display(saved, "!Row");
    check(&c, "fn main() -> !void { let xs: [[i64]] = []\nxs.get }", REPL);
    display(c.last_expr_ty, "fn(i64) -> ![i64]");
    check(&c, "fn main() -> !void { let xs: [i64] = [] }", REPL);
    assert(!c.last_expr_ty && !c.diagnostics.count);
    rdc_checker_free(&c);
}

static void large_body(void) {
    enum { count = 5000 };
    static char source[64 * count + 32] = "fn main() -> void {\n";
    size_t pos = strlen(source);
    for (size_t i = 0; i < count; ++i) {
        int n = snprintf(source + pos, sizeof source - pos,
                         "var n%zu: [i64] = []\nn%zu = [%zu]\n", i, i, i);
        assert(n > 0 && (size_t)n < sizeof source - pos);
        pos += (size_t)n;
    }
    strcpy(source + pos, "}");
    RdcChecker c = {0};
    check(&c, source, CHECK);
    assert(!c.diagnostics.count);
    rdc_checker_free(&c);
}

#ifdef RDC_TEST_ALLOC
static size_t calls, live, fail_at = SIZE_MAX;

void *test_malloc(size_t size) {
    if (calls++ == fail_at) return NULL;
    void *p = malloc(size);
    if (p) live++;
    return p;
}

void *test_realloc(void *ptr, size_t size) {
    if (calls++ == fail_at) return NULL;
    bool fresh = !ptr;
    void *p = realloc(ptr, size);
    if (fresh && p) live++;
    return p;
}

void test_free(void *ptr) {
    if (ptr) {
        assert(live);
        live--;
    }
    free(ptr);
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

static void body_failures(const char *source, bool repl, size_t diagnostics) {
    RdcLexed lex;
    RdcParsedProgram p;
    /* Guard against silently dropping either frontend from fault injection. */
    assert(!live);
    assert(rdc_lex(source, strlen(source), &lex) == RDC_LEX_OK && !lex.error_count);
    size_t tokens = live;
    assert(tokens);
    assert(rdc_parse_program(&lex, &p) == RDC_PARSE_OK && !p.errors);
    assert(live > tokens);
    RdcChecker c = {.file = TEXT("test.rd")};
    check(&c, "struct Old {} fn keep() -> ![Old] { return Ok([]) }\n"
              "fn main() -> void { let y: bool = 1\nkeep() }", REPL);
    const RdcTy *saved = c.last_expr_ty;
    const RdcTy *fn = signature(&c, "keep");
    size_t held = live;
    for (size_t i = 0;; ++i) {
        calls = 0;
        fail_at = i;
        RdcCheckStatus status = rdc_check_program(&c, &p, repl);
        fail_at = SIZE_MAX;
        if (status == RDC_CHECK_OK) {
            assert(calls == i && c.diagnostics.count == diagnostics);
            assert(!c.scopes.count && !c.current_ret && !rdc_scopes_lookup(&c.functions, TEXT("keep")));
            break;
        }
        assert(status == RDC_CHECK_NO_MEMORY && c.last_expr_ty == saved);
        assert(live == held);
        assert(c.diagnostics.count == 1 && signature(&c, "keep") == fn);
        same(c.diagnostics.items[0].message, "expected bool, got i64");
        display(saved, "![Old]");
    }
    rdc_program_free(&p);
    rdc_lex_free(&lex);
    if (repl) display(c.last_expr_ty, "fn(i64) -> ![str]");
    else assert(!c.last_expr_ty);
    rdc_checker_free(&c);
    assert(!live);
}
#endif

int main(void) {
    builtins();
    declarations();
    diagnostics();
    reuse();
    stress();
    wide_payload();
    bodies();
    body_diagnostics();
    loop_diagnostics();
    control_flow();
    deep_control();
    match_diagnostics();
    matches();
    deep_match();
    interpolation();
    tasks();
    sorting();
    repl_and_recovery();
    large_body();
#ifdef RDC_TEST_ALLOC
    failures();
    body_failures(invalid_bodies, false, 15);
    body_failures(invalid_loops, false, 17);
    body_failures(valid_loops, false, 0);
    body_failures(invalid_match, false, 21);
    body_failures(valid_match, false, 0);
    body_failures(invalid_interp, false, 16);
    body_failures(valid_interp, false, 0);
    body_failures(invalid_tasks, false, 21);
    body_failures(valid_tasks, false, 0);
    body_failures(invalid_sort, false, 15);
    body_failures(valid_sort, false, 0);
    body_failures("fn only(a: i64) -> ![str] { a = false }", false, 4);
    body_failures("fn main() -> !void {\n"
                  "let xs: [[str]] = []\nvar m: {str: [str]} = {}\n"
                  "m[\"k\"] = xs[0]\nlet a: i64 = 1\nlet b: i64 = a\n"
                  "let c: i64 = b\nlet d: i64 = c\nlet e: i64 = d\n"
                  "let f: i64 = e\nlet g: i64 = f\nxs.get\n}", true, 0);
#endif
    return 0;
}
