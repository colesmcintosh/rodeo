/* From the repository root, with CFLAGS="-std=c11 -O2 -Wall -Wextra -Wpedantic -Werror":
 * src="compiler/lexer.c compiler/expr.c compiler/block.c compiler/diagnostic.c compiler/types.c compiler/scopes.c"
 * cc $CFLAGS $src compiler/check.c compiler/tests/check.c -o check-test
 * cc $CFLAGS -Dmalloc=test_malloc -Drealloc=test_realloc -c compiler/check.c -o check.o
 * cc $CFLAGS -DRDC_TEST_ALLOC $src check.o compiler/tests/check.c -o check-fail-test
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
        {"-(2 + 3) * 4 / 5 % 6 - 7", RDC_TY_I64}, {"3.0 % 1.0", RDC_TY_F64},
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
    assert(check(&c, "fs >= fs", RDC_CHECK_OK)->kind == RDC_TY_BOOL);
    diagnostic(&c, 9, line(0, 8), "E0233", "cannot compare unknown and unknown",
               "compare matching i64, f64, str, or Duration values", NULL, NULL);
    assert(c.diagnostics.count == 10);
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

static void unsupported(void) {
    RdcChecker c = {.file = TEXT("a.rd")};
    check(&c, "1 || 1", RDC_CHECK_OK);
    assert(c.diagnostics.count == 2);
    const char *cases[] = {"x.y", "x[f()]", "x.y?", "x()", "[[1], [f()]]", "{\"x\": f()}",
                           "Point {x: 1}", "\"{x}\"", "(-false) + foo()"};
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

static void collection_failures(void) {
    const char *source = "[{true: []}, {1: 2}][false]?";
    RdcLexed lex;
    RdcParsedExpr parsed;
    assert(rdc_lex(source, strlen(source), &lex) == RDC_LEX_OK && !lex.error_count);
    assert(rdc_parse_expression(&lex, &parsed) == RDC_PARSE_OK && !parsed.error.code.data);
    for (size_t i = 0;; ++i) {
        RdcChecker c = {.file = TEXT("a.rd")};
        const RdcTy *saved = check(&c, "[[1], false]", RDC_CHECK_OK);
        assert(c.diagnostics.count == 1);
        struct RdcCheckText *text = c.storage;
        struct RdcCheckType *types = c.types;
        const RdcTy *ty = &integer;
        calls = 0;
        fail_at = i;
        RdcCheckStatus status = rdc_check_expr(&c, parsed.root, &ty);
        fail_at = SIZE_MAX;
        if (status == RDC_CHECK_OK) {
            assert(calls == i && ty->kind == RDC_TY_UNKNOWN && c.diagnostics.count == 12);
            rdc_checker_free(&c);
            break;
        }
        assert(status == RDC_CHECK_NO_MEMORY && !ty && c.diagnostics.count == 1);
        assert(c.types == types && c.storage == text);
        field(c.diagnostics.items[0].message, "expected [i64], got bool");
        typed(&c, "[[]]", saved, "[[i64]]");
        assert(rdc_check_expr(&c, parsed.root, &ty) == RDC_CHECK_OK);
        assert(c.diagnostics.count == 12);
        rdc_checker_free(&c);
    }
    rdc_expr_free(&parsed);
    rdc_lex_free(&lex);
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
    unsupported();
#ifdef RDC_TEST_ALLOC
    failures();
    collection_failures();
#endif
    return 0;
}
