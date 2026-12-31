/* From the repository root, with CFLAGS="-std=c11 -O2 -Wall -Wextra -Wpedantic -Werror":
 * src="compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c compiler/diagnostic.c"
 * src="$src compiler/types.c compiler/builtins.c compiler/scopes.c compiler/methods.c"
 * cc $CFLAGS $src compiler/check.c compiler/tests/check.c -o check-test
 * for f in lexer expr block check; do
 *   cc $CFLAGS -Dmalloc=test_malloc -Drealloc=test_realloc -c compiler/$f.c -o $f.o
 * done
 * src="compiler/program.c compiler/diagnostic.c compiler/types.c compiler/builtins.c compiler/scopes.c compiler/methods.c"
 * cc $CFLAGS -DRDC_TEST_ALLOC $src lexer.o expr.o block.o check.o compiler/tests/check.c -o check-fail-test
 * Oracle: crates/rodeo/src/check.rs at e7d86308cdbdfdaebd032302244830ae95ac5271.
 */
#include "../block.h"
#include "../check.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

#define TEXT(s) ((RdcText){s, sizeof(s) - 1})
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static const RdcTy integer = {.kind = RDC_TY_I64};
static const RdcTy string = {.kind = RDC_TY_STR};
static const RdcTy unknown = {.kind = RDC_TY_UNKNOWN};

static const RdcTy *check_with(RdcChecker *c, const char *source, const RdcTy *expected,
                               RdcCheckStatus status) {
    RdcLexed lex;
    RdcParsedExpr parsed;
    assert(rdc_lex(source, strlen(source), &lex) == RDC_LEX_OK && !lex.error_count);
    assert(rdc_parse_expression(&lex, &parsed) == RDC_PARSE_OK);
    assert(parsed.root && !parsed.error.code.data);
    const RdcTy *ty = &integer;
    RdcCheckStatus result = expected ? rdc_check_expr_expected(c, parsed.root, expected, &ty)
                                     : rdc_check_expr(c, parsed.root, &ty);
    assert(result == status);
    assert((ty != NULL) == (status == RDC_CHECK_OK));
    rdc_expr_free(&parsed);
    rdc_lex_free(&lex);
    return ty;
}

static const RdcTy *check(RdcChecker *c, const char *source, RdcCheckStatus status) {
    return check_with(c, source, NULL, status);
}

static void typed(RdcChecker *c, const char *source, const RdcTy *hint, const char *want) {
    const RdcTy *ty = check_with(c, source, hint, RDC_CHECK_OK);
    char buf[128];
    assert(rdc_ty_display(ty, buf, sizeof buf) == strlen(want));
    assert(!strcmp(buf, want));
}

static void field(RdcText text, const char *expected) {
    assert((text.data != NULL) == (expected != NULL));
    if (expected) {
        assert(text.len == strlen(expected));
        assert(!memcmp(text.data, expected, text.len));
    } else assert(text.len == 0);
}

static void position(RdcPosition a, RdcPosition b) {
    assert(a.offset == b.offset && a.line == b.line && a.column == b.column);
}

static RdcSpan line(size_t start, size_t end) {
    return (RdcSpan){{start, 1, start + 1}, {end, 1, end + 1}};
}

static void diagnostic(const RdcChecker *c, size_t i, RdcSpan span, const char *code,
                       const char *message, const char *fix, const char *expected,
                       const char *actual) {
    assert(i < c->diagnostics.count);
    const RdcDiagnostic *d = &c->diagnostics.items[i];
    field(d->file, "a.rd");
    position(d->span.start, span.start);
    position(d->span.end, span.end);
    field(d->code, code);
    field(d->message, message);
    field(d->fix, fix);
    field(d->expected, expected);
    field(d->actual, actual);
}

static void valid(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    const struct { const char *source; RdcTyKind kind; } cases[] = {
        {"0", RDC_TY_I64}, {"-((1.5))", RDC_TY_F64}, {"true", RDC_TY_BOOL},
        {"1h", RDC_TY_DURATION}, {"\"\\{x\\}\" + \"🐴\"", RDC_TY_STR},
        {"-(2 + 3) * 4 / 5 % 6 - 7", RDC_TY_I64}, {"3.0 / 1.0", RDC_TY_F64},
        {"!(false && true) || false", RDC_TY_BOOL}, {"1s <= 1ms", RDC_TY_BOOL},
        {"1 > 0", RDC_TY_BOOL}, {"\"a\" < \"b\"", RDC_TY_BOOL},
        {"3.0 >= 2.0", RDC_TY_BOOL}, {"true == false", RDC_TY_BOOL},
        {"1 != 3", RDC_TY_BOOL}, {"fs", RDC_TY_UNKNOWN}, {"-json", RDC_TY_UNKNOWN},
        {"task == 1", RDC_TY_BOOL}, {"!env", RDC_TY_BOOL}
    };
    for (size_t i = 0; i < COUNT(cases); ++i)
        assert(check(&c, cases[i].source, RDC_CHECK_OK)->kind == cases[i].kind);
    static char chain[40002];
    for (size_t i = 0; i < sizeof chain - 1; ++i) chain[i] = i % 2 ? '+' : '1';
    assert(check(&c, chain, RDC_CHECK_OK)->kind == RDC_TY_I64);
    assert(!c.diagnostics.count);
    rdc_checker_free(&c);
}

static void identifiers(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    const RdcTy fn = {RDC_TY_FN, .as.fn = {&integer, 1, &string}};
    const RdcTy convert = {RDC_TY_FN, .as.fn = {&unknown, 1, &string}};
    const RdcTy en = {RDC_TY_ENUM, .as.name = {"Color", 5}};
    assert(rdc_scopes_declare(&c.functions, TEXT("str"), &convert, false) == RDC_DECLARE_OK);
    assert(check(&c, "str", RDC_CHECK_OK) == &convert);
    assert(rdc_scopes_declare(&c.functions, TEXT("Red"), &fn, false) == RDC_DECLARE_OK);
    assert(rdc_scopes_declare(&c.functions, TEXT("render"), &fn, false) == RDC_DECLARE_OK);
    assert(check(&c, "render", RDC_CHECK_OK) == &fn);
    assert(rdc_scopes_declare(&c.variants, TEXT("Red"), &en, false) == RDC_DECLARE_OK);
    assert(check(&c, "Red", RDC_CHECK_OK) == &en);
    assert(rdc_scopes_declare(&c.scopes, TEXT("Red"), &integer, true) == RDC_DECLARE_OK);
    assert(rdc_scopes_push(&c.scopes));
    assert(rdc_scopes_declare(&c.scopes, TEXT("Red"), &string, false) == RDC_DECLARE_OK);
    assert(check(&c, "(Red)", RDC_CHECK_OK) == &string);
    assert(rdc_scopes_pop(&c.scopes));
    assert(check(&c, "Red", RDC_CHECK_OK) == &integer);
    assert(!c.diagnostics.count);
    assert(rdc_scopes_declare(&c.scopes, TEXT("reference"), &integer, false) == RDC_DECLARE_OK);
    const struct { const char *name, *fix; } cases[] = {
        {"rendr", "did you mean `render`?"},
        {"referecne", "did you mean `reference`?"},
        {"prnt", "did you mean `print`?"},
        {"jso", "did you mean `json`?"},
        {"unrelated", "declare it before use, or check the spelling"},
        {"bool", "bool is a type, not a value; write `true` or `false`"},
        {"i64", "i64 is a type, not a value; convert with `i64.parse(s)` or `i64.from_f64(x)`"},
        {"void", "void is a return type, not a value"}
    };
    for (size_t i = 0; i < COUNT(cases); ++i) {
        assert(check(&c, cases[i].name, RDC_CHECK_OK)->kind == RDC_TY_UNKNOWN);
        field(c.diagnostics.items[i].code, "E0221");
        field(c.diagnostics.items[i].fix, cases[i].fix);
    }
    assert(check(&c, "len", RDC_CHECK_OK)->kind == RDC_TY_UNKNOWN);
    assert(c.diagnostics.count == COUNT(cases) + 1);
    diagnostic(&c, COUNT(cases), line(0, 3), "E0224", "unknown name `len`",
               "use `xs.len()` as a method", NULL, NULL);
    assert(rdc_scopes_declare(&c.scopes, TEXT("len"), &integer, false) == RDC_DECLARE_OK);
    assert(check(&c, "len", RDC_CHECK_OK) == &integer);
    assert(c.diagnostics.count == COUNT(cases) + 1);
    rdc_checker_free(&c);
}

static void operators(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    assert(check(&c, "(-true) + missing", RDC_CHECK_OK)->kind == RDC_TY_UNKNOWN);
    assert(c.diagnostics.count == 3);
    diagnostic(&c, 0, line(1, 6), "E0231", "cannot negate bool",
               "negate an i64 or f64", "i64 or f64", "bool");
    diagnostic(&c, 1, line(10, 17), "E0221", "unknown name `missing`",
               "declare it before use, or check the spelling", NULL, NULL);
    diagnostic(&c, 2, line(0, 17), "E0232", "cannot apply arithmetic to unknown and unknown",
               "use matching i64 or f64 operands", "unknown", "unknown");
    assert(check(&c, " \"🐴\" <\n 1", RDC_CHECK_OK)->kind == RDC_TY_BOOL);
    diagnostic(&c, 3, (RdcSpan){{1, 1, 2}, {9, 2, 3}}, "E0233", "cannot compare str and i64",
               "compare matching i64, f64, str, or Duration values", NULL, NULL);
    assert(check(&c, "1 && 2.0", RDC_CHECK_OK)->kind == RDC_TY_BOOL);
    diagnostic(&c, 4, line(0, 8), "E0301", "expected bool, got i64",
               "change the declared type to `i64`, or convert the logical operand to `bool`",
               "bool", "i64");
    diagnostic(&c, 5, line(0, 8), "E0301", "expected bool, got f64",
               "change the declared type to `f64`, or convert the logical operand to `bool`",
               "bool", "f64");
    assert(check(&c, "!(1s)", RDC_CHECK_OK)->kind == RDC_TY_BOOL);
    diagnostic(&c, 6, line(0, 5), "E0301", "expected bool, got Duration",
               "change the declared type to `Duration`, or convert the ! to `bool`",
               "bool", "Duration");
    assert(check(&c, "1 == false", RDC_CHECK_OK)->kind == RDC_TY_BOOL);
    diagnostic(&c, 7, line(0, 10), "E0301", "expected i64, got bool",
               "change the declared type to `bool`, or convert the comparison to `i64`",
               "i64", "bool");
    assert(check(&c, "2 - 1.0", RDC_CHECK_OK)->kind == RDC_TY_UNKNOWN);
    diagnostic(&c, 8, line(0, 7), "E0232", "cannot apply arithmetic to i64 and f64",
               "use matching i64 or f64 operands", "i64", "f64");
    assert(check(&c, "3.0 % 1.0", RDC_CHECK_OK)->kind == RDC_TY_UNKNOWN);
    diagnostic(&c, 9, line(0, 9), "E0232", "cannot apply `%` to f64 and f64",
               "use i64 operands", "f64", "f64");
    assert(check(&c, "fs >= fs", RDC_CHECK_OK)->kind == RDC_TY_BOOL);
    diagnostic(&c, 10, line(0, 8), "E0233", "cannot compare unknown and unknown",
               "compare matching i64, f64, str, or Duration values", NULL, NULL);
    assert(c.diagnostics.count == 11);
    rdc_checker_free(&c);
}

static void mismatches(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    RdcLexed lex;
    RdcParsedBlock parsed;
    const char source[] = "{ let x: i64 = \"a\" }";
    assert(rdc_lex(source, strlen(source), &lex) == RDC_LEX_OK && !lex.error_count);
    assert(rdc_parse_block(&lex, &parsed) == RDC_PARSE_OK && !parsed.errors);
    const RdcStmt *stmt = parsed.root->statements;
    const RdcTy *ty;
    assert(rdc_check_expr(&c, stmt->as.binding.value, &ty) == RDC_CHECK_OK);
    assert(ty->kind == RDC_TY_STR && !c.diagnostics.count);
    RdcSpan span = rdc_range_span(stmt->range);
    assert(rdc_expect_ty(&c, span, &integer, ty, TEXT("binding")) == RDC_CHECK_OK);
    rdc_block_free(&parsed);
    rdc_lex_free(&lex);
    diagnostic(&c, 0, line(2, 18), "E0301", "expected i64, got str",
               "convert the value with `i64.parse(...)`, or change the declared type to `str`",
               "i64", "str");
    const RdcTy generic = {RDC_TY_HANDLE, .as.inner = &unknown};
    const RdcTy handle = {RDC_TY_HANDLE, .as.inner = &integer};
    assert(rdc_expect_ty(&c, span, &generic, &handle, TEXT("binding")) == RDC_CHECK_OK);
    diagnostic(&c, 1, span, "E0301", "expected task.Handle, got task.Handle<i64>",
               "change the declared type to `task.Handle<i64>`", "task.Handle", "task.Handle<i64>");
    assert(rdc_expect_ty(&c, span, &string, &integer, TEXT("binding")) == RDC_CHECK_OK);
    diagnostic(&c, 2, span, "E0301", "expected str, got i64",
               "convert the value with `str(...)`, or change the declared type to `i64`", "str", "i64");
    assert(rdc_expect_ty(&c, span, &unknown, &integer, TEXT("binding")) == RDC_CHECK_OK);
    assert(rdc_expect_ty(&c, span, &string, &unknown, TEXT("binding")) == RDC_CHECK_OK);
    assert(rdc_expect_ty(&c, span, &handle, &handle, TEXT("binding")) == RDC_CHECK_OK);
    assert(c.diagnostics.count == 3);
    rdc_checker_free(&c);
}

static void collections(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    const RdcTy *nested = check(&c, "[{\"a\": [1, 2]}, {\"b\": []}, {}]", RDC_CHECK_OK);
    assert(rdc_scopes_declare(&c.scopes, TEXT("xs"), nested, false) == RDC_DECLARE_OK);
    typed(&c, "xs", NULL, "[{str: [i64]}]");
    typed(&c, "xs[0][\"a\"][5]", NULL, "i64");
    typed(&c, "([{}, {\"a\": []}])", nested, "[{str: [i64]}]");
    typed(&c, "xs == ([])", NULL, "bool");
    typed(&c, "{1: \"s\"} != {}", NULL, "bool");
    typed(&c, "[1, 2]", &string, "[i64]");
    const RdcTy incomplete = {RDC_TY_MAP, .as.map = {&string, &unknown}};
    typed(&c, "{}", &incomplete, "{str: unknown}");
    assert(!c.diagnostics.count);

    typed(&c, "[]", NULL, "[unknown]");
    diagnostic(&c, 0, line(0, 2), "E0225", "cannot infer the type of an empty list",
               "add a type, for example `let xs: [i64] = []`", NULL, NULL);
    const RdcTy no_key = {RDC_TY_MAP, .as.map = {&unknown, &integer}};
    typed(&c, "{}", &no_key, "{unknown: i64}");
    diagnostic(&c, 1, line(0, 2), "E0226", "cannot infer the type of an empty map",
               "add a type, for example `let m: {str: i64} = {}`", NULL, NULL);
    typed(&c, "[1, false]", NULL, "[i64]");
    diagnostic(&c, 2, line(4, 9), "E0301", "expected i64, got bool",
               "change the declared type to `bool`, or convert the list element to `i64`",
               "i64", "bool");
    /* Inference, key restriction, then the contextual pass over the same entry. */
    typed(&c, "{true: []}", NULL, "{bool: [unknown]}");
    for (size_t i = 3; i <= 5; i += 2)
        diagnostic(&c, i, line(7, 9), "E0225", "cannot infer the type of an empty list",
                   "add a type, for example `let xs: [i64] = []`", NULL, NULL);
    diagnostic(&c, 4, line(0, 10), "E0227", "map keys must be str or i64, got bool",
               "use `{str: V}` or `{i64: V}`", NULL, NULL);
    const RdcTy map = {RDC_TY_MAP, .as.map = {&integer, &integer}};
    typed(&c, "{false: !1}", &map, "{i64: i64}");
    diagnostic(&c, 6, line(8, 10), "E0301", "expected bool, got i64",
               "change the declared type to `i64`, or convert the ! to `bool`", "bool", "i64");
    diagnostic(&c, 7, line(1, 6), "E0301", "expected i64, got bool",
               "change the declared type to `bool`, or convert the map key to `i64`", "i64", "bool");
    diagnostic(&c, 8, line(8, 10), "E0301", "expected i64, got bool",
               "change the declared type to `bool`, or convert the map value to `i64`",
               "i64", "bool");
    typed(&c, "[missing]", NULL, "[unknown]");
    for (size_t i = 9; i <= 10; ++i)
        diagnostic(&c, i, line(1, 8), "E0221", "unknown name `missing`",
                   "declare it before use, or check the spelling", NULL, NULL);
    assert(c.diagnostics.count == 11);
    typed(&c, "xs", NULL, "[{str: [i64]}]");
    rdc_checker_free(&c);
}

static void indexing(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    typed(&c, "[1][false]", NULL, "i64");
    diagnostic(&c, 0, line(4, 9), "E0301", "expected i64, got bool",
               "change the declared type to `bool`, or convert the index to `i64`", "i64", "bool");
    typed(&c, "{1:true}[false]", NULL, "bool");
    diagnostic(&c, 1, line(9, 14), "E0301", "expected i64, got bool",
               "change the declared type to `bool`, or convert the map key to `i64`", "i64", "bool");
    typed(&c, "fs[[]]", NULL, "unknown");
    diagnostic(&c, 2, line(3, 5), "E0225", "cannot infer the type of an empty list",
               "add a type, for example `let xs: [i64] = []`", NULL, NULL);
    diagnostic(&c, 3, line(0, 6), "E0222", "cannot index unknown", "index a list or map",
               NULL, NULL);
    typed(&c, "\"🐴\"[1]", NULL, "unknown");
    diagnostic(&c, 4, line(0, 6), "E0222", "cannot index str", "index a list or map", NULL, NULL);
    assert(c.diagnostics.count == 5);
    rdc_checker_free(&c);
}

static void propagation(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    const RdcTy list = {RDC_TY_LIST, .as.inner = &string};
    const RdcTy result = {RDC_TY_RESULT, .as.inner = &list};
    const RdcTy twice = {RDC_TY_RESULT, .as.inner = &result};
    assert(rdc_scopes_declare(&c.scopes, TEXT("r"), &twice, false) == RDC_DECLARE_OK);
    typed(&c, "1?", NULL, "unknown");
    diagnostic(&c, 0, line(0, 2), "E0234", "`?` requires the enclosing function to return `!T`",
               "change the return type to `!void` or another `!T`", NULL, NULL);
    diagnostic(&c, 1, line(0, 2), "E0235", "`?` needs a `!T` value, got i64",
               "use `?` only on a call or value whose type is `!T`", "!T", "i64");
    c.current_ret = &integer;
    typed(&c, "r?", NULL, "![str]");
    diagnostic(&c, 2, line(0, 2), "E0234", "`?` requires the enclosing function to return `!T`",
               "change the return type to `!void` or another `!T`", NULL, NULL);
    const RdcTy ret = {RDC_TY_RESULT, .as.inner = &integer};
    c.current_ret = &ret;
    typed(&c, "r??[0]", NULL, "str");
    typed(&c, "[r][0]??", NULL, "[str]");
    typed(&c, "[]?", &list, "unknown");
    diagnostic(&c, 3, line(0, 2), "E0225", "cannot infer the type of an empty list",
               "add a type, for example `let xs: [i64] = []`", NULL, NULL);
    diagnostic(&c, 4, line(0, 3), "E0235", "`?` needs a `!T` value, got [unknown]",
               "use `?` only on a call or value whose type is `!T`", "!T", "[unknown]");
    assert(c.diagnostics.count == 5);
    rdc_checker_free(&c);
}

static void long_chains(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    enum { count = 10000, depth = 100 };
    static RdcTy nodes[2 * count];
    static char chain[4 * count + 2] = "r";
    const RdcTy *ty = &integer;
    for (size_t i = 0; i < count; ++i) {
        nodes[2 * i] = (RdcTy){RDC_TY_LIST, .as.inner = ty};
        nodes[2 * i + 1] = (RdcTy){RDC_TY_RESULT, .as.inner = &nodes[2 * i]};
        ty = &nodes[2 * i + 1];
        memcpy(chain + 1 + 4 * i, "?[0]", 4);
    }
    assert(rdc_scopes_declare(&c.scopes, TEXT("r"), ty, false) == RDC_DECLARE_OK);
    c.current_ret = ty;
    typed(&c, chain, NULL, "i64");
    char nested[5 * depth + 2] = {0};
    memset(nested, '[', depth);
    nested[depth] = '1';
    for (size_t i = 0; i < depth; ++i) memcpy(nested + depth + 1 + 4 * i, "][0]", 4);
    typed(&c, nested, NULL, "i64");
    assert(!c.diagnostics.count);
    rdc_checker_free(&c);
}

static void functions(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    const RdcTy params[] = {integer, string};
    const RdcTy fn = {RDC_TY_FN, .as.fn = {params, 2, &string}};
    const RdcTy factory = {RDC_TY_FN, .as.fn = {NULL, 0, &fn}};
    const RdcTy list = {RDC_TY_LIST, .as.inner = &integer};
    const RdcTy take = {RDC_TY_FN, .as.fn = {&list, 1, &integer}};
    assert(rdc_scopes_declare(&c.functions, TEXT("f"), &fn, false) == RDC_DECLARE_OK);
    assert(rdc_scopes_declare(&c.functions, TEXT("make"), &factory, false) == RDC_DECLARE_OK);
    assert(rdc_scopes_declare(&c.functions, TEXT("take"), &take, false) == RDC_DECLARE_OK);
    assert(rdc_scopes_declare(&c.functions, TEXT("fs.read"), &fn, false) == RDC_DECLARE_OK);
    assert(rdc_scopes_declare(&c.scopes, TEXT("fs"), &integer, false) == RDC_DECLARE_OK);
    typed(&c, "fs.read(1, \"a\")", NULL, "str");
    typed(&c, "f(second: 1, first: \"a\")", NULL, "str");
    typed(&c, "make()(1, \"a\").len()", NULL, "i64");
    typed(&c, "[f][0](1, \"a\")", NULL, "str");
    typed(&c, "(f)(1, \"a\")", NULL, "str");
    typed(&c, "take<Unused>(items: [])", NULL, "i64");
    assert(c.diagnostics.count == 0);

    typed(&c, "f(b: false, 2, [])", NULL, "str");
    diagnostic(&c, 0, line(0, 18), "E0252", "expected 2 argument(s), got 3",
               "pass 2 argument(s)", NULL, NULL);
    diagnostic(&c, 1, line(2, 10), "E0301", "expected i64, got bool",
               "change the declared type to `bool`, or convert the argument to `i64`",
               "i64", "bool");
    diagnostic(&c, 2, line(12, 13), "E0301", "expected str, got i64",
               "convert the value with `str(...)`, or change the declared type to `i64`",
               "str", "i64");
    diagnostic(&c, 3, line(15, 17), "E0225", "cannot infer the type of an empty list",
               "add a type, for example `let xs: [i64] = []`", NULL, NULL);
    typed(&c, "f()", NULL, "str");
    diagnostic(&c, 4, line(0, 3), "E0252", "expected 2 argument(s), got 0",
               "pass 2 argument(s)", NULL, NULL);
    assert(rdc_scopes_declare(&c.scopes, TEXT("f"), &integer, false) == RDC_DECLARE_OK);
    typed(&c, "f(missing)", NULL, "unknown"); /* noncallable skips its arguments */
    diagnostic(&c, 5, line(0, 10), "E0246", "cannot call i64",
               "call a function or method", NULL, NULL);
    assert(c.diagnostics.count == 6);
    rdc_checker_free(&c);
}

static void methods(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    const RdcTy result = {RDC_TY_RESULT, .as.inner = &integer};
    c.current_ret = &result;
    typed(&c, "\"x\".split(\",\").get(0)?.trim().to_i64()?", NULL, "i64");
    typed(&c, "[1].slice(0, 1).contains(1)", NULL, "bool");
    typed(&c, "[[1]].push([])", NULL, "void");
    typed(&c, "{\"a\":[1]}.set(\"b\", [])", NULL, "void");
    typed(&c, "{\"a\":[1]}.get_or(\"b\", [])", NULL, "[i64]");
    typed(&c, "{1:true}.keys().get(0)", NULL, "!i64");
    typed(&c, "(1.5).fmt(2)", NULL, "str");
    const RdcTy *saved = check(&c, "[{\"x\":[1]}].get(0)", RDC_CHECK_OK);
    assert(rdc_scopes_declare(&c.scopes, TEXT("item"), saved, false) == RDC_DECLARE_OK);
    typed(&c, "item?.keys().join(\",\")", NULL, "str");
    typed(&c, "item?.get_or(\"x\", []).get(0)?", NULL, "i64");
    assert(!c.diagnostics.count);

    typed(&c, "[1].push(value: false)", NULL, "void");
    diagnostic(&c, 0, line(9, 21), "E0301", "expected i64, got bool",
               "change the declared type to `bool`, or convert the argument to `i64`",
               "i64", "bool");
    typed(&c, "[1].get()", NULL, "!i64");
    diagnostic(&c, 1, line(0, 9), "E0252", "expected 1 argument(s), got 0",
               "pass 1 argument(s)", NULL, NULL);
    typed(&c, "[1].len(!1)", NULL, "i64");
    diagnostic(&c, 2, line(0, 11), "E0252", "expected 0 argument(s), got 1",
               "pass 0 argument(s)", NULL, NULL);
    diagnostic(&c, 3, line(8, 10), "E0301", "expected bool, got i64",
               "change the declared type to `i64`, or convert the ! to `bool`", "bool", "i64");
    typed(&c, "[true].join(\"\")", NULL, "unknown");
    diagnostic(&c, 4, line(0, 15), "E0258", "`[bool]` has no method `join`",
               "use a method that exists on this type, such as `len()` or `push()`", NULL, NULL);
    typed(&c, "item", NULL, "!{str: [i64]}");
    assert(c.diagnostics.count == 5);
    rdc_checker_free(&c);
}

static void call_fallbacks(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    const RdcTy fn = {RDC_TY_FN, .as.fn = {&string, 1, &string}};
    assert(rdc_scopes_declare(&c.functions, TEXT("fs.read"), &fn, false) == RDC_DECLARE_OK);
    typed(&c, "missing(!1)", NULL, "unknown");
    typed(&c, "missing.bad(!1)", NULL, "unknown");
    typed(&c, "true.bad(!1)", NULL, "unknown");
    typed(&c, "fs.reed(!1)", NULL, "unknown");
    assert(c.diagnostics.count == 9);
    for (size_t i = 0; i < 4; ++i)
        if (i != 1) diagnostic(&c, i, line(0, 7), "E0221", "unknown name `missing`",
                               "declare it before use, or check the spelling", NULL, NULL);
    diagnostic(&c, 5, line(0, 12), "E0258", "`bool` has no method `bad`",
               "use a method that exists on this type, such as `len()` or `push()`", NULL, NULL);
    diagnostic(&c, 7, line(0, 7), "E0224", "unknown stdlib member `fs.reed`",
               "did you mean `fs.read`?", NULL, NULL);
    const size_t positions[] = {1, 4, 6, 8}, starts[] = {8, 12, 9, 8};
    for (size_t i = 0; i < COUNT(positions); ++i)
        diagnostic(&c, positions[i], line(starts[i], starts[i] + 2),
                   "E0301", "expected bool, got i64",
                   "change the declared type to `i64`, or convert the ! to `bool`", "bool", "i64");
    rdc_checker_free(&c);
}

static void special_calls(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    const RdcTy en = {RDC_TY_ENUM, .as.name = {"Color", 5}};
    assert(rdc_scopes_declare(&c.variants, TEXT("Red"), &en, false) == RDC_DECLARE_OK);
    assert(rdc_scopes_declare(&c.scopes, TEXT("Red"), &integer, false) == RDC_DECLARE_OK);
    typed(&c, "Red(missing)", NULL, "Color");
    diagnostic(&c, 0, line(0, 12), "E0245", "variant `Red` has no payload",
               "write `Red` without parentheses", NULL, NULL);
    typed(&c, "str(1s)", NULL, "str");
    typed(&c, "json.stringify([1])", NULL, "str");
    typed(&c, "json.stringify()", NULL, "str");
    diagnostic(&c, 1, line(0, 16), "E0237", "`json.stringify` takes one argument",
               "write `json.stringify(value)`", NULL, NULL);
    typed(&c, "str()", NULL, "str");
    diagnostic(&c, 2, line(0, 5), "E0238", "`str` takes one argument", "write `str(value)`",
               NULL, NULL);
    typed(&c, "str([1])", NULL, "str");
    diagnostic(&c, 3, line(0, 8), "E0239", "cannot convert [i64] with `str(...)`",
               "convert i64, f64, bool, str, or Duration", NULL, NULL);
    assert(c.diagnostics.count == 4);
    rdc_checker_free(&c);
}

static void result_constructors(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    const RdcTy error = {.kind = RDC_TY_ERROR};
    const RdcTy make_error = {RDC_TY_FN, .as.fn = {&string, 1, &error}};
    const RdcTy result = {RDC_TY_RESULT, .as.inner = &integer};
    const RdcTy nested = {RDC_TY_RESULT, .as.inner = &result};
    const RdcTy list = {RDC_TY_LIST, .as.inner = &integer};
    const RdcTy lists = {RDC_TY_RESULT, .as.inner = &list};
    const RdcTy take = {RDC_TY_FN, .as.fn = {&lists, 1, &integer}};
    assert(rdc_scopes_declare(&c.functions, TEXT("Error"), &make_error, false) == RDC_DECLARE_OK);
    assert(rdc_scopes_declare(&c.functions, TEXT("take"), &take, false) == RDC_DECLARE_OK);
    typed(&c, "Ok(1)", NULL, "!unknown");
    typed(&c, "Ok<i64>(1)", &string, "!unknown");
    typed(&c, "Err(Error(\"bad\"))", NULL, "!unknown");
    typed(&c, "Err<Missing>(problem: Error(\"bad\"))", &result, "!i64");
    typed(&c, "Ok(Ok(1))", &nested, "!!i64");
    typed(&c, "(Ok(value: []))", &lists, "![i64]");
    typed(&c, "take(Ok([]))", NULL, "i64");
    typed(&c, "[Ok(1), Err(Error(\"x\"))]", NULL, "[!unknown]");
    assert(!c.diagnostics.count);

    typed(&c, "Ok(missing, !1)", &result, "!i64");
    diagnostic(&c, 0, line(0, 15), "E0240", "`Ok` takes one value", "write `Ok(value)`",
               NULL, NULL);
    typed(&c, "Err()", NULL, "!unknown");
    diagnostic(&c, 1, line(0, 5), "E0241", "`Err` takes one Error",
               "write `Err(Error(\"msg\"))`", NULL, NULL);
    typed(&c, "Ok(value: void)", &result, "!i64");
    diagnostic(&c, 2, line(3, 14), "E0246", "`void` is not a value, so `Ok(value: void)` is invalid",
               "a `!void` function succeeds with `return` or by reaching the end of the body",
               NULL, NULL);
    typed(&c, "Ok((void))", NULL, "!unknown");
    diagnostic(&c, 3, line(4, 8), "E0221", "unknown name `void`",
               "void is a return type, not a value", NULL, NULL);
    typed(&c, "Ok<Bad>(value: true)", &result, "!i64");
    diagnostic(&c, 4, line(8, 19), "E0301", "expected i64, got bool",
               "change the declared type to `bool`, or convert the Ok to `i64`", "i64", "bool");
    typed(&c, "Err(x: 1)", &result, "!i64");
    diagnostic(&c, 5, line(4, 8), "E0301", "expected Error, got i64",
               "change the declared type to `i64`, or convert the Err to `Error`", "Error", "i64");
    assert(c.diagnostics.count == 6);
    rdc_checker_free(&c);
}

static void json_annotations(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    const RdcTy entry = {RDC_TY_STRUCT, .as.name = {"fs.Entry", 8}};
    const RdcTy color = {RDC_TY_ENUM, .as.name = {"Color", 5}};
    const RdcTy result = {RDC_TY_RESULT, .as.inner = &integer};
    c.current_ret = &result;
    assert(rdc_scopes_declare(&c.named_types, TEXT("fs.Entry"), &entry, false) == RDC_DECLARE_OK);
    assert(rdc_scopes_declare(&c.named_types, TEXT("Color"), &color, false) == RDC_DECLARE_OK);
    char src[] = "json.parse<[{str: !fs.Entry}]>(s: \"x\")";
    const RdcTy *saved = check(&c, src, RDC_CHECK_OK);
    memset(src, 'x', sizeof src);
    assert(rdc_scopes_declare(&c.scopes, TEXT("saved"), saved, false) == RDC_DECLARE_OK);
    typed(&c, "json.parse<i64<Bad>>(\"x\")", NULL, "!i64");
    typed(&c, "json.parse<task.Handle<Color, Bad>>(\"x\")", NULL, "!task.Handle<Color>");
    typed(&c, "json.parse<{bool: void}>(\"x\")", NULL, "!{bool: void}");
    typed(&c, "json.parse<!Error>(\"x\")", NULL, "!!Error");
    typed(&c, "json.parse<Duration,>(\"x\")", &result, "!Duration");
    typed(&c, "json.parse<[f64]>(\"x\")?[0]", NULL, "f64");
    typed(&c, "json.parse<[i64]>(\"x\") == Ok([])", NULL, "bool");
    typed(&c, "saved?[0][\"key\"]?", NULL, "fs.Entry");
    assert(!c.diagnostics.count);

    const char *invalid[] = {"json.parse(missing)", "json.parse<>(!1)", "json.parse<A,B>(!1)"};
    for (size_t i = 0; i < COUNT(invalid); ++i) {
        typed(&c, invalid[i], &result, "unknown");
        diagnostic(&c, i, line(0, strlen(invalid[i])), "E0236", "`json.parse` needs one type argument",
                   "write `json.parse<T>(s)`", NULL, NULL);
    }
    typed(&c, "json.parse<My.Missing<i64>>(\"1\")", NULL, "!unknown");
    diagnostic(&c, 3, line(11, 26), "E0259", "unknown type `My.Missing`",
               "use a primitive, `[T]`, `{K: V}`, `!T`, or a declared struct/enum", NULL, NULL);
    typed(&c, "json.parse<{Gone:task.Handle}>(x:1, !1)", NULL, "!{unknown: task.Handle}");
    diagnostic(&c, 4, line(12, 16), "E0259", "unknown type `Gone`",
               "use a primitive, `[T]`, `{K: V}`, `!T`, or a declared struct/enum", NULL, NULL);
    diagnostic(&c, 5, line(17, 28), "E0260", "task.Handle needs its result type",
               "task.Handle needs its result type, e.g. task.Handle<i64>", NULL, NULL);
    diagnostic(&c, 6, line(0, 39), "E0252", "expected 1 argument(s), got 2",
               "pass 1 argument(s)", NULL, NULL);
    diagnostic(&c, 7, line(31, 34), "E0301", "expected str, got i64",
               "convert the value with `str(...)`, or change the declared type to `i64`",
               "str", "i64");
    diagnostic(&c, 8, line(36, 38), "E0301", "expected bool, got i64",
               "change the declared type to `i64`, or convert the ! to `bool`", "bool", "i64");
    assert(c.diagnostics.count == 9);
    typed(&c, "saved", NULL, "![{str: !fs.Entry}]");
    rdc_checker_free(&c);
}

static void deep_results(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    enum { depth = 100, count = 10000 };
    char src[4 * depth + 2];
    RdcTy types[depth];
    const RdcTy *hint = &integer;
    for (size_t i = 0; i < depth; ++i) {
        types[i] = (RdcTy){RDC_TY_RESULT, .as.inner = hint};
        hint = &types[i];
        memcpy(src + i * 3, "Ok(", 3);
    }
    src[depth * 3] = '1';
    memset(src + depth * 3 + 1, ')', depth);
    src[depth * 4 + 1] = 0;
    assert(rdc_ty_equal(check_with(&c, src, hint, RDC_CHECK_OK), hint));

    static char json[4 * count + 32] = "json.parse<";
    char *start = json + strlen(json);
    memset(start, '[', 2 * depth);
    memcpy(start + 2 * depth, "i64", 3);
    memset(start + 2 * depth + 3, ']', 2 * depth);
    strcpy(start + 4 * depth + 3, ">(\"x\")");
    const RdcTy *ty = rdc_ty_result_inner(check(&c, json, RDC_CHECK_OK));
    for (size_t i = 0; i < 2 * depth; ++i) {
        assert(ty && ty->kind == RDC_TY_LIST);
        ty = ty->as.inner;
    }
    assert(ty && ty->kind == RDC_TY_I64 && !c.diagnostics.count);
    for (size_t i = 0; i < count; ++i) memcpy(start + 4 * i, "Bad,", 4);
    strcpy(start + 4 * count, ">(missing)");
    typed(&c, json, NULL, "unknown");
    assert(c.diagnostics.count == 1);
    field(c.diagnostics.items[0].code, "E0236");
    rdc_checker_free(&c);
}

static void long_calls(void) {
    enum { count = 10000 };
    RdcChecker c = {.file = TEXT("a.rd")};
    static char chain[7 * count + 4] = "\"x\"";
    for (size_t i = 0; i < count; ++i) memcpy(chain + 3 + i * 7, ".trim()", 7);
    typed(&c, chain, NULL, "str");
    memcpy(chain, "xyz", 3);
    check(&c, chain, RDC_CHECK_NO_MEMORY);
    assert(!c.diagnostics.count && !c.storage);
    static RdcTy nodes[count];
    const RdcTy *ty = &integer;
    for (size_t i = 0; i < count; ++i) {
        nodes[i] = (RdcTy){RDC_TY_FN, .as.fn = {NULL, 0, ty}};
        ty = &nodes[i];
        memcpy(chain + 1 + 2 * i, "()", 2);
    }
    chain[0] = 'f';
    chain[1 + 2 * count] = 0;
    assert(rdc_scopes_declare(&c.functions, TEXT("f"), ty, false) == RDC_DECLARE_OK);
    typed(&c, chain, NULL, "i64");
    assert(!c.diagnostics.count);
    for (size_t i = 0; i < count; ++i) memcpy(chain + 2 + 2 * i, "1,", 2);
    chain[1 + 2 * count] = ')';
    chain[2 + 2 * count] = 0;
    assert(check(&c, chain, RDC_CHECK_OK) == ty->as.fn.ret);
    assert(c.diagnostics.count == 1);
    diagnostic(&c, 0, line(0, 2 + 2 * count), "E0252", "expected 0 argument(s), got 10000",
               "pass 0 argument(s)", NULL, NULL);
    rdc_checker_free(&c);
}

static void globals(RdcChecker *c) {
    char source[] =
        "struct S { id: i64, xs: [str] } "
        "enum E { Empty, Put(item: S), Pair(n: i64, xs: [str]), "
        "         Batch(values: ![S], data: {str: [S]}) } "
        "struct Holder { event: E, payload: ![S] } "
        "fn make() -> S {} fn main() -> !void {}";
    RdcLexed lex;
    RdcParsedProgram program;
    assert(rdc_lex(source, sizeof source - 1, &lex) == RDC_LEX_OK && !lex.error_count);
    assert(rdc_parse_program(&lex, &program) == RDC_PARSE_OK && !program.errors);
    assert(rdc_checker_collect(c, &program) == RDC_CHECK_OK && !c->diagnostics.count);
    rdc_program_free(&program);
    rdc_lex_free(&lex);
    memset(source, 'x', sizeof source);
    c->current_ret = rdc_scopes_lookup(&c->functions, TEXT("main"))->ty->as.fn.ret;
}

static void members(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    globals(&c);
    typed(&c, "S { xs: [], id: 1, id: 2 }.xs", NULL, "[str]");
    typed(&c, "Error { msg: \"x\", code: \"\" }", NULL, "Error");
    typed(&c, "Error(\"oops\").msg", NULL, "str");
    typed(&c, "proc.Output { stdout:\"\", stderr:\"\", status:0 }.status", NULL, "i64");
    typed(&c, "fs.walk(\".\")?[0].path", NULL, "str");
    typed(&c, "make().xs.join", NULL, "fn(str) -> str");
    typed(&c, "([make()].get)(0)?.xs", NULL, "[str]");
    typed(&c, "({\"k\": [make()]}.get_or)(\"k\", [])[0].id", NULL, "i64");
    typed(&c, "[(make().xs.push)][0](\"ok\")", NULL, "void");
    typed(&c, "i64.parse", NULL, "fn(str) -> !i64");
    assert(rdc_scopes_declare(&c.scopes, TEXT("fs"), &integer, false) == RDC_DECLARE_OK);
    typed(&c, "fs.read", NULL, "fn(str) -> !str");
    typed(&c, "task.spawn", NULL, "fn(unknown, unknown) -> task.Handle");
    typed(&c, "Batch(values: Ok([]), data: {})", NULL, "E");
    typed(&c, "Put<Bad>(item: S { id: 1, xs: [] })", NULL, "E");
    typed(&c, "Pair(n: 1, xs: [])", NULL, "E");
    assert(!c.diagnostics.count);

    char source[] = "{\"k\": [make()]}.get_or";
    const RdcTy *method = check(&c, source, RDC_CHECK_OK);
    memset(source, 0, sizeof source);
    assert(rdc_scopes_declare(&c.variants, TEXT("Some"), &unknown, false) == RDC_DECLARE_OK);
    check(&c, "S { bad: !1, xs: Some(1) }", RDC_CHECK_UNIMPLEMENTED);
    check(&c, "Pair(other: 1, xs: Some(1))", RDC_CHECK_UNIMPLEMENTED);
    assert(!c.diagnostics.count);
    assert(method->kind == RDC_TY_FN && method->as.fn.count == 2);
    assert(method->as.fn.params[0].kind == RDC_TY_STR);
    assert(rdc_ty_equal(&method->as.fn.params[1], method->as.fn.ret));
    field(method->as.fn.ret->as.inner->as.name, "S");

    typed(&c, "Error(\"e\").bad", NULL, "unknown");
    diagnostic(&c, 0, line(0, 14), "E0257", "`Error` has no field `bad`",
               "use `error.msg` or `error.code`", NULL, NULL);
    typed(&c, "make().missing.more", NULL, "unknown");
    diagnostic(&c, 1, line(0, 14), "E0257", "`S` has no field `missing`",
               "use a declared field name", NULL, NULL);
    typed(&c, "[1].bad", NULL, "unknown");
    diagnostic(&c, 2, line(0, 7), "E0258", "`[i64]` has no field `bad`",
               "use a method call like `value.len()` or a struct field", NULL, NULL);
    typed(&c, "fs.reed", NULL, "unknown");
    diagnostic(&c, 3, line(0, 7), "E0224", "unknown stdlib member `fs.reed`",
               "did you mean `fs.read`?", NULL, NULL);
    assert(c.diagnostics.count == 4);
    rdc_checker_free(&c);
}

static void constructors(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    globals(&c);
    typed(&c, "No.Type { bad: !1 }", NULL, "unknown");
    diagnostic(&c, 0, line(0, 19), "E0228", "unknown struct `No.Type`",
               "declare the struct or fix the type name", NULL, NULL);
    typed(&c, "S { bad: !1, id: false, id: true }", NULL, "S");
    diagnostic(&c, 1, line(9, 11), "E0229", "struct `S` has no field `bad`",
               "remove this field or use a declared field name", NULL, NULL);
    diagnostic(&c, 2, line(9, 11), "E0301", "expected bool, got i64",
               "change the declared type to `i64`, or convert the ! to `bool`", "bool", "i64");
    const char *fix = "change the declared type to `bool`, or convert the struct field to `i64`";
    diagnostic(&c, 3, line(17, 22), "E0301", "expected i64, got bool", fix, "i64", "bool");
    diagnostic(&c, 4, line(28, 32), "E0301", "expected i64, got bool", fix, "i64", "bool");
    diagnostic(&c, 5, line(0, 34), "E0230", "missing field `xs` in `S` literal",
               "add `xs: ...`", NULL, NULL);
    typed(&c, "S {}", NULL, "S");
    diagnostic(&c, 6, line(0, 4), "E0230", "missing field `id` in `S` literal",
               "add `id: ...`", NULL, NULL);
    diagnostic(&c, 7, line(0, 4), "E0230", "missing field `xs` in `S` literal",
               "add `xs: ...`", NULL, NULL);
    typed(&c, "Pair(x: false, 1)", NULL, "E");
    diagnostic(&c, 8, line(5, 13), "E0244", "variant `Pair` expects field `n`",
               "write `n: ...`", NULL, NULL);
    diagnostic(&c, 9, line(5, 13), "E0301", "expected i64, got bool",
               "change the declared type to `bool`, or convert the variant payload to `i64`",
               "i64", "bool");
    diagnostic(&c, 10, line(15, 16), "E0244", "variant `Pair` expects field `xs`",
               "write `xs: ...`", NULL, NULL);
    diagnostic(&c, 11, line(15, 16), "E0301", "expected [str], got i64",
               "change the declared type to `i64`, or convert the variant payload to `[str]`",
               "[str]", "i64");
    typed(&c, "Pair(n: !1)", NULL, "E");
    diagnostic(&c, 12, line(0, 11), "E0244", "variant `Pair` takes 2 payload fields",
               "write `Pair(n: value, xs: value)`", NULL, NULL);
    typed(&c, "Put()", NULL, "E");
    diagnostic(&c, 13, line(0, 5), "E0244", "variant `Put` takes 1 payload field",
               "write `Put(item: value)`", NULL, NULL);
    typed(&c, "Empty(!1)", NULL, "E");
    diagnostic(&c, 14, line(0, 9), "E0245", "variant `Empty` has no payload",
               "write `Empty` without parentheses", NULL, NULL);
    assert(c.diagnostics.count == 15);
    rdc_checker_free(&c);
}

static void nested_fields(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    globals(&c);
    enum { count = 10000, depth = 50 };
    static char buf[9 * count + 32];
    char *p = buf;
    const char before[] = "Holder { event: Put(item: ";
    const char after[] = "), payload: Ok([]) }.payload?[0]";
    for (size_t i = 0; i < depth; ++i) {
        memcpy(p, before, sizeof before - 1);
        p += sizeof before - 1;
    }
    memcpy(p, "make()", 6);
    p += 6;
    for (size_t i = 0; i < depth; ++i) {
        memcpy(p, after, sizeof after - 1);
        p += sizeof after - 1;
    }
    *p = 0;
    typed(&c, buf, NULL, "S");
    assert(!c.diagnostics.count);
    memcpy(buf, "make()", 6);
    for (size_t i = 0; i < count; ++i) memcpy(buf + 6 + 2 * i, ".x", 2);
    buf[6 + 2 * count] = 0;
    typed(&c, buf, NULL, "unknown");
    assert(c.diagnostics.count == 1);
    for (size_t i = 0; i < count; ++i) memcpy(buf + 6 + 8 * i, ".x.bad()", 8);
    buf[6 + 8 * count] = 0;
    check(&c, buf, RDC_CHECK_NO_MEMORY);
    assert(c.diagnostics.count == 1);
    rdc_checker_free(&c);
}

static void interpolation(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    assert(rdc_scopes_declare(&c.scopes, TEXT("x"), &integer, false) == RDC_DECLARE_OK);
    typed(&c, "\"{x + 1} {true} {1.25} {5s} {fs} \\{ignored\\} }\"", NULL, "str");
    typed(&c, "\"{[x, 1][0]} {\"abc\".trim()} {true\\nfalse}\"", NULL, "str");
    assert(!c.diagnostics.count);

    /* A source string with an unmatched opener is normally rejected by
     * the outer lexer. Exercise the checker on an already decoded token. */
    RdcToken token = {.kind = RDC_STR, .span = line(5, 21), .as.text = TEXT("a\0{}{}{missing")};
    RdcExpr expr = {.kind = RDC_EXPR_ATOM, .range = {&token, &token}};
    const RdcTy *ty;
    assert(rdc_check_expr(&c, &expr, &ty) == RDC_CHECK_OK && ty->kind == RDC_TY_STR);
    assert(c.diagnostics.count == 3);
    for (size_t i = 0; i < 2; ++i)
        diagnostic(&c, i, token.span, "E0254", "empty interpolation `{}`",
                   "put a name or field inside `{}`, or write `\\{\\}`", NULL, NULL);
    diagnostic(&c, 2, token.span, "E0253", "unterminated interpolation in string",
               "close `{` with `}` or write `\\{` for a literal brace", NULL, NULL);
    rdc_checker_free(&c);
}

static void long_interpolation(void) {
    enum { count = 10000 };
    static char source[3 * count + 8];
    RdcChecker c = {0};
    source[0] = '"';
    for (size_t i = 0; i < count; ++i) memcpy(source + 1 + 3 * i, "{1}", 3);
    strcpy(source + 1 + 3 * count, "\"");
    typed(&c, source, NULL, "str");
    assert(!c.diagnostics.count);
    source[1] = '{';
    memset(source + 2, '(', count);
    source[2 + count] = '1';
    memset(source + 3 + count, ')', count);
    strcpy(source + 3 + 2 * count, "}{}\"");
    typed(&c, source, NULL, "str");
    assert(c.diagnostics.count == 2);
    field(c.diagnostics.items[0].code, "E0166");
    field(c.diagnostics.items[1].code, "E0254");
    rdc_checker_free(&c);
}

static void tasks(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    globals(&c);
    const RdcTy list = {RDC_TY_LIST, .as.inner = &integer};
    const RdcTy result = {RDC_TY_RESULT, .as.inner = &list};
    const RdcTy fn = {RDC_TY_FN, .as.fn = {&list, 1, &result}};
    assert(rdc_scopes_declare(&c.functions, TEXT("worker"), &fn, false) == RDC_DECLARE_OK);
    assert(rdc_scopes_declare(&c.scopes, TEXT("worker"), &integer, false) == RDC_DECLARE_OK);
    assert(rdc_scopes_declare(&c.scopes, TEXT("local"), &fn, false) == RDC_DECLARE_OK);
    typed(&c, "task.spawn(worker, [])", NULL, "task.Handle<![i64]>");
    typed(&c, "task.join(task.spawn(worker, []))?", NULL, "[i64]");
    typed(&c, "task.map([[1], []], worker)", NULL, "[![i64]]");
    typed(&c, "task.map<Missing>(xs: [[1]], f: worker, n: 1)[0]?[0]", NULL, "i64");
    typed(&c, "task.spawn(Ok, 1)", NULL, "task.Handle<!unknown>");
    typed(&c, "task.join(task.spawn(print, \"a\"))", NULL, "void");
    assert(!c.diagnostics.count);
    /* The result type survives a known callback's arity error. A bad
     * callback prevents checking the spawn input or checking list shape. */
    typed(&c, "task.spawn(make, !1)", NULL, "task.Handle<S>");
    typed(&c, "task.map([1], make)", NULL, "[S]");
    typed(&c, "task.spawn(local, !1)", NULL, "task.Handle");
    typed(&c, "task.map(1, local)", NULL, "unknown");
    typed(&c, "task.join(task.spawn((worker), !1))", NULL, "unknown");
    typed(&c, "task.join(!1, !1)", NULL, "unknown");
    typed(&c, "task.map(!1)", NULL, "unknown");
    typed(&c, "task.spawn()", NULL, "task.Handle");
    const char *codes[] = {"E0249", "E0249", "E0221", "E0221", "E0248", "E0242", "E0250", "E0247"};
    assert(c.diagnostics.count == COUNT(codes));
    for (size_t i = 0; i < COUNT(codes); ++i) field(c.diagnostics.items[i].code, codes[i]);
    rdc_checker_free(&c);
}

static void large_tasks(void) {
    enum { count = 10000, depth = 60 };
    static char source[2 * count + 64] = "task.map([";
    RdcChecker c = {0};
    const RdcTy fn = {RDC_TY_FN, .as.fn = {&integer, 1, &integer}};
    assert(rdc_scopes_declare(&c.functions, TEXT("worker"), &fn, false) == RDC_DECLARE_OK);
    char *p = source + strlen(source);
    for (size_t i = 0; i < count; ++i) memcpy(p + i * 2, "1,", 2);
    strcpy(p + 2 * count, "], worker, 8)");
    typed(&c, source, NULL, "[i64]");
    const char nest[] = "task.join(task.spawn(worker, ";
    p = source;
    for (size_t i = 0; i < depth; ++i) {
        memcpy(p, nest, sizeof nest - 1);
        p += sizeof nest - 1;
    }
    *p++ = '1';
    memset(p, ')', 2 * depth);
    p[2 * depth] = 0;
    typed(&c, source, NULL, "i64");
    assert(!c.diagnostics.count);
    rdc_checker_free(&c);
}

static void sorting(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    const RdcTy key = {RDC_TY_FN, .as.fn = {&integer, 1, &unknown}};
    const RdcTy ordinary = {RDC_TY_FN, .as.fn = {&integer, 1, &string}};
    const RdcTy list = {RDC_TY_LIST, .as.inner = &integer};
    const RdcTy nested = {RDC_TY_FN, .as.fn = {&list, 1, &integer}};
    assert(rdc_scopes_declare(&c.functions, TEXT("key"), &key, false) == RDC_DECLARE_OK);
    assert(rdc_scopes_declare(&c.functions, TEXT("nested"), &nested, false) == RDC_DECLARE_OK);
    assert(rdc_scopes_declare(&c.functions, TEXT("pkg.sort_by"), &ordinary, false) == RDC_DECLARE_OK);
    assert(rdc_scopes_declare(&c.scopes, TEXT("key"), &string, false) == RDC_DECLARE_OK);
    assert(rdc_scopes_declare(&c.scopes, TEXT("local"), &ordinary, false) == RDC_DECLARE_OK);
    /* Unknown return types are comparable, but the parameter must be exact.
     * An ordinary qualified function still precedes method dispatch. */
    typed(&c, "[1].sort_by(key)", &integer, "void");
    typed(&c, "[[1]].sort_by<Missing>(label: nested)", NULL, "void");
    typed(&c, "pkg.sort_by(1)", NULL, "str");
    assert(!c.diagnostics.count);
    typed(&c, "[1].sort_by(local)", NULL, "void");
    typed(&c, "[1].sort_by(!1)", NULL, "void");
    typed(&c, "[1].sort_by(!1, !1)", NULL, "void");
    typed(&c, "true.sort_by(!1)", NULL, "unknown");
    typed(&c, "fs.sort_by(!1)", NULL, "unknown");
    typed(&c, "never_defined.sort_by()", NULL, "unknown");
    typed(&c, "[1].sort_by", NULL, "unknown");
    const char *codes[] = {"E0221", "E0248", "E0244", "E0258", "E0258", "E0221", "E0258", "E0258"};
    assert(c.diagnostics.count == COUNT(codes));
    for (size_t i = 0; i < COUNT(codes); ++i) field(c.diagnostics.items[i].code, codes[i]);
    field(c.diagnostics.items[7].message, "`[i64]` has no field `sort_by`");
    rdc_checker_free(&c);
}

static void large_sort(void) {
    enum { count = 10000 };
    const char suffix[] = ".sort_by(key)";
    static char source[32 + count * (sizeof suffix - 1)] = "[";
    RdcChecker c = {0};
    const RdcTy key = {RDC_TY_FN, .as.fn = {&integer, 1, &integer}};
    assert(rdc_scopes_declare(&c.functions, TEXT("key"), &key, false) == RDC_DECLARE_OK);
    for (size_t i = 0; i < count; ++i) memcpy(source + 1 + 2 * i, "1,", 2);
    strcpy(source + 1 + 2 * count, "].sort_by(key)");
    typed(&c, source, NULL, "void");
    assert(!c.diagnostics.count);
    /* sort_by consumes its receiver once, including when the receiver is
     * unknown. A long chain must not trigger exponential diagnostic replay. */
    strcpy(source, "missing_receiver.bad()");
    char *p = source + strlen(source);
    for (size_t i = 0; i < count; ++i) {
        memcpy(p, suffix, sizeof suffix - 1);
        p += sizeof suffix - 1;
    }
    *p = 0;
    typed(&c, source, NULL, "unknown");
    assert(c.diagnostics.count == count + 2);
    field(c.diagnostics.items[0].code, "E0221");
    field(c.diagnostics.items[1].code, "E0221");
    for (size_t i = 2; i < c.diagnostics.count; ++i)
        field(c.diagnostics.items[i].message, "`unknown` has no method `sort_by`");
    rdc_checker_free(&c);
}

static void unsupported(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    check(&c, "1 || 1", RDC_CHECK_OK);
    assert(c.diagnostics.count == 2);
    assert(rdc_scopes_declare(&c.variants, TEXT("Some"), &unknown, false) == RDC_DECLARE_OK);
    const char *cases[] = {"Some(1).y", "x[Some(1).a]", "Some(1).y?",
                           "x(Ok(Some(1).b))", "[[1], [Some(1).a]]",
                           "{\"x\": Some(1).a}", "\"{}{[1]}{task.join(Some(1))}\"",
                           "\"{Some(1)}\"", "(-false) + Some(1).a",
                           "Some(x: 1)", "Ok(Some(x: 1))", "Err(Some(1).b)",
                           "task.map(Some(1), f, !1)", "task.join(Some(1))",
                           "json.parse<[!Bad]>(Some(1).x)", "Some(1).sort_by(f)", "(Some(1).y)()",
                           "[1].push(a: !1, b: Some(1))"};
    for (size_t i = 0; i < COUNT(cases); ++i) {
        check(&c, cases[i], RDC_CHECK_UNIMPLEMENTED);
        assert(c.diagnostics.count == 2 && !c.types);
    }
    const RdcExpr recovered = {.kind = RDC_EXPR_RECOVERED};
    const RdcTy *ty;
    assert(rdc_check_expr(&c, &recovered, &ty) == RDC_CHECK_UNIMPLEMENTED && !ty);
    RdcDiagnostics unique;
    assert(rdc_dedupe(c.diagnostics.items, c.diagnostics.count, &unique) == RDC_DIAG_OK);
    assert(unique.count == 1);
    free(unique.items);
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
    const char *source = "(-true + prnt + 1 + 2 + 3 + 4 + 5 + 6 + 7 + 8) || 1";
    RdcLexed lex;
    RdcParsedExpr parsed;
    assert(rdc_lex(source, strlen(source), &lex) == RDC_LEX_OK && !lex.error_count);
    assert(rdc_parse_expression(&lex, &parsed) == RDC_PARSE_OK && !parsed.error.code.data);
    for (size_t i = 0;; ++i) {
        RdcChecker c = {.file = TEXT("a.rd")};
        const RdcTy *ty = &integer;
        calls = 0;
        fail_at = i;
        RdcCheckStatus status = rdc_check_expr(&c, parsed.root, &ty);
        fail_at = SIZE_MAX;
        if (status == RDC_CHECK_OK) {
            assert(calls == i && ty->kind == RDC_TY_BOOL && c.diagnostics.count == 12);
            rdc_checker_free(&c);
            break;
        }
        assert(status == RDC_CHECK_NO_MEMORY && !ty && !c.diagnostics.count && !c.storage);
        assert(rdc_check_expr(&c, parsed.root, &ty) == RDC_CHECK_OK);
        assert(c.diagnostics.count == 12);
        rdc_checker_free(&c);
    }
    rdc_expr_free(&parsed);
    rdc_lex_free(&lex);
}

static void rollback_with(const char *source, size_t diagnostics, RdcTyKind result, bool program) {
    RdcLexed lex;
    RdcParsedExpr parsed;
    assert(rdc_lex(source, strlen(source), &lex) == RDC_LEX_OK && !lex.error_count);
    assert(rdc_parse_expression(&lex, &parsed) == RDC_PARSE_OK && !parsed.error.code.data);
    for (size_t i = 0;; ++i) {
        RdcChecker c = {.file = TEXT("a.rd")};
        if (program) globals(&c);
        const RdcTy *saved = check(&c, "[[1], false]", RDC_CHECK_OK);
        assert(c.diagnostics.count == 1);
        struct RdcCheckStorage *text = c.storage;
        struct RdcCheckType *types = c.types;
        const RdcTy *ty = &integer;
        calls = 0;
        fail_at = i;
        RdcCheckStatus status = rdc_check_expr(&c, parsed.root, &ty);
        fail_at = SIZE_MAX;
        if (status == RDC_CHECK_OK) {
            assert(calls == i && ty->kind == result && c.diagnostics.count == diagnostics);
            rdc_checker_free(&c);
            break;
        }
        assert(status == RDC_CHECK_NO_MEMORY && !ty && c.diagnostics.count == 1);
        assert(c.types == types && c.storage == text);
        field(c.diagnostics.items[0].message, "expected [i64], got bool");
        typed(&c, "[[]]", saved, "[[i64]]");
        assert(rdc_check_expr(&c, parsed.root, &ty) == RDC_CHECK_OK);
        assert(ty->kind == result && c.diagnostics.count == diagnostics);
        rdc_checker_free(&c);
    }
    rdc_expr_free(&parsed);
    rdc_lex_free(&lex);
}

static void rollback(const char *source, size_t diagnostics, RdcTyKind result) {
    rollback_with(source, diagnostics, result, false);
}
#endif

int main(void) {
    valid();
    identifiers();
    operators();
    mismatches();
    collections();
    indexing();
    propagation();
    long_chains();
    functions();
    methods();
    call_fallbacks();
    special_calls();
    result_constructors();
    json_annotations();
    deep_results();
    long_calls();
    members();
    constructors();
    nested_fields();
    interpolation();
    long_interpolation();
    tasks();
    large_tasks();
    sorting();
    large_sort();
    unsupported();
#ifdef RDC_TEST_ALLOC
    failures();
    rollback("\"{[1]}{}{@}{1+}{match i}{\"abc\".len()}\"", 7, RDC_TY_STR);
    rollback("\"{[1, 2, 3][0]} {1.2 + 3.4}\"", 1, RDC_TY_STR);
    rollback("[{true: []}, {1: 2}][false]?", 12, RDC_TY_UNKNOWN);
    rollback("[[1]].get(missing: false, !1, fs.read_text(1))", 5, RDC_TY_RESULT);
    rollback("missing.bad(!1)", 4, RDC_TY_UNKNOWN);
    rollback("json.parse<{Gone:task.Handle}>(x:1, !1)", 6, RDC_TY_RESULT);
    rollback("json.parse<[!{i64: task.Handle<[Error]>}]>(\"1\")", 1, RDC_TY_RESULT);
    rollback("Ok(json.parse<task.Handle<foo.Bad>>(1))", 3, RDC_TY_RESULT);
    rollback("Err(json.parse<i64>(1))", 3, RDC_TY_RESULT);
    rollback_with("S { bad: Pair(foo: true, 1), id: \"abc\" }.missing", 9, RDC_TY_UNKNOWN, true);
    rollback_with("Pair(1)", 2, RDC_TY_ENUM, true);
    rollback_with("Batch(values: Ok([]), data: {})", 1, RDC_TY_ENUM, true);
    rollback_with("fs.reed", 2, RDC_TY_UNKNOWN, true);
    rollback_with("fs.Entry { path:\"\", is_file:true, is_dir:false, size:1 }.path.split",
                  1, RDC_TY_FN, true);
    rollback_with("({\"k\": [make()]}.get_or)(\"k\", [])[0].xs.push", 1, RDC_TY_FN, true);
    rollback_with("Error(\"x\").bad", 2, RDC_TY_UNKNOWN, true);
    rollback_with("No.Type { x: [] }", 2, RDC_TY_UNKNOWN, true);
    rollback_with("task.join(task.spawn(str, [1]))", 1, RDC_TY_STR, true);
    rollback_with("task.map([1], print, false)", 3, RDC_TY_LIST, true);
    rollback_with("task.spawn(make, !1)", 2, RDC_TY_HANDLE, true);
    rollback_with("task.map([], missing, !1)", 5, RDC_TY_UNKNOWN, true);
    rollback_with("task.join(task.map([1], str))", 2, RDC_TY_UNKNOWN, true);
    rollback_with("[1].sort_by(make)", 3, RDC_TY_VOID, true);
    rollback_with("[make()].sort_by(key: missing)", 2, RDC_TY_VOID, true);
    rollback_with("never_defined.sort_by(!1)", 3, RDC_TY_UNKNOWN, true);
    rollback_with("task.map([1], str).sort_by(print)", 2, RDC_TY_VOID, true);
#endif
    return 0;
}
