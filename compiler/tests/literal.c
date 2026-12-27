#include "../literal.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEXT(s) ((RdcText){s, sizeof(s) - 1})
#define OK(v, t, s) check(&(v), &(t), RDC_LITERAL_OK, TEXT(s))
#define ERR(v, t, s) check(&(v), &(t), RDC_LITERAL_REJECTED, TEXT(s))

static RdcParsedProgram program;

#ifdef TEST_ALLOC
static size_t calls, fail_at, failures;

void *test_malloc(size_t n) {
    return ++calls == fail_at ? NULL : malloc(n);
}

void *test_realloc(void *p, size_t n) {
    return ++calls == fail_at ? NULL : realloc(p, n);
}
#endif

static void check(const RdcSnapVal *v, const RdcTy *ty, RdcLiteralStatus status, RdcText text) {
    RdcFormatted out;
#ifdef TEST_ALLOC
    calls = fail_at = 0;
#endif
    assert(rdc_literal_of(v, ty, program.items, &out) == status);
    if (text.data) {
        assert(out.data && out.len == text.len && !memcmp(out.data, text.data, out.len));
        assert(out.data[out.len] == 0);
    } else assert(!out.data && !out.len);
    rdc_formatted_free(&out);
#ifdef TEST_ALLOC
    size_t total = calls;
    for (fail_at = 1; fail_at <= total; fail_at++) {
        calls = 0;
        assert(rdc_literal_of(v, ty, program.items, &out) == RDC_LITERAL_NO_MEMORY);
        assert(!out.data && !out.len);
        failures++;
    }
    fail_at = 0;
#endif
}

static void scalars(void) {
    RdcTy num = {.kind = RDC_TY_I64}, flt = {.kind = RDC_TY_F64};
    RdcTy str = {.kind = RDC_TY_STR}, dur = {.kind = RDC_TY_DURATION};
    RdcSnapVal v = {.kind = RDC_SNAP_I64, .as.integer = INT64_MIN};
    OK(v, num, "(-9223372036854775807 - 1)");
    v.as.integer = INT64_MIN + 1;
    OK(v, num, "-9223372036854775807");
    v.as.integer = INT64_MAX;
    OK(v, num, "9223372036854775807");
    v.kind = RDC_SNAP_DUR;
    v.as.integer = -789;
    OK(v, dur, "-789ms");
    v.kind = RDC_SNAP_F64;
    v.as.floating = -0.0;
    OK(v, flt, "-0.0");
    v.as.floating = -1000000000000000.25;
    OK(v, flt, "-1000000000000000.3");
    v.kind = RDC_SNAP_STR;
    v.as.str = TEXT("\\\"\n\r\t{}🐴\0\1\2");
    OK(v, str, "\"\\\\\\\"\\n\\r\\t\\{\\}🐴\0\1\2\"");
    RdcTy handle = {.kind = RDC_TY_HANDLE, .as.inner = &num};
    ERR(v, handle, "task.Handle values do not persist across REPL inputs");
    RdcTy fn = {.kind = RDC_TY_FN, .as.fn = {&str, 1, &num}};
    ERR(v, fn, "cannot restore snapshot value as fn(str) -> i64");
    RdcTy unknown = {.kind = RDC_TY_UNKNOWN};
    ERR(v, unknown, "cannot restore snapshot value as unknown");
    RdcTy other = {.kind = RDC_TY_MAP, .as.map = {&str, &handle}};
    ERR(v, other, "cannot restore snapshot value as {str: task.Handle<i64>}");
    v.as.str = (RdcText){NULL, 1};
    check(&v, &str, RDC_LITERAL_INVALID, (RdcText){0});
}

static void nonfinite(void) {
    RdcTy flt = {.kind = RDC_TY_F64};
    RdcSnapVal v = {.kind = RDC_SNAP_F64, .as.floating = INFINITY};
    OK(v, flt, "f64.parse(\"inf\")?");
    v.as.floating = -INFINITY;
    OK(v, flt, "f64.parse(\"-inf\")?");
    v.as.floating = strtod("nan", NULL);
    OK(v, flt, "f64.parse(\"nan\")?");
    RdcTy result = {.kind = RDC_TY_RESULT, .as.inner = &flt};
    RdcSnapVal wrapped = {.kind = RDC_SNAP_OK, .as.inner = &v};
    OK(wrapped, result, "Ok(value: f64.parse(\"nan\")?)");

    RdcSnapVal values[] = {{.kind = RDC_SNAP_F64, .as.floating = INFINITY}, v};
    RdcSnapVal list = {.kind = RDC_SNAP_LIST, .as.list = {values, 2}};
    RdcTy array = {.kind = RDC_TY_LIST, .as.inner = &flt};
    OK(list, array, "[f64.parse(\"inf\")?, f64.parse(\"nan\")?]");

    uint64_t payload = UINT64_C(0x7ff8000000000042);
    memcpy(&values[1].as.floating, &payload, sizeof payload);
    double probe = strtod("nan(0x8000000000042)", NULL);
    if (!memcmp(&probe, &payload, sizeof probe)) {
        OK(list, array, "[f64.parse(\"inf\")?, f64.parse(\"nan(0x8000000000042)\")?]");
    } else {
        ERR(list, array, "cannot restore this nonfinite f64 exactly on this host");
    }
    /* Reject without returning a partial list or changing the wire bits. */
    uint64_t signaling = UINT64_C(0x7ff0000000000001);
    memcpy(&values[1].as.floating, &signaling, sizeof signaling);
    ERR(list, array, "cannot restore a signaling NaN from an f64 snapshot");
    assert(!memcmp(&values[1].as.floating, &signaling, sizeof signaling));
    values[1].as.floating = 42.0;
    OK(list, array, "[f64.parse(\"inf\")?, 42.0]");
}

static void records(void) {
    RdcTy ty = {.kind = RDC_TY_ENUM, .as.name = TEXT("Choice")};
    RdcSnapField fields[] = {
        {TEXT("b"), {.kind = RDC_SNAP_STR, .as.str = TEXT("hi")}},
        {TEXT("a"), {.kind = RDC_SNAP_I64, .as.integer = 42}}
    };
    RdcSnapVal v = {.kind = RDC_SNAP_ENUM, .as.record = {TEXT("Pair"), fields, 2}};
    OK(v, ty, "Pair(a: 42, b: \"hi\")");
    v.as.record.count = 1;
    ERR(v, ty, "missing enum field `a`");
    v.as.record.name = TEXT("Single");
    fields[0].name = TEXT("payload");
    OK(v, ty, "Single(msg: \"hi\")");
    v.as.record.name = TEXT("Undeclared");
    OK(v, ty, "Undeclared");
    v.as.record.name = TEXT("");
    OK(v, ty, "");
    fields[0].name = TEXT("b");
    v.kind = RDC_SNAP_STRUCT;
    v.as.record.count = 2;
    ty.kind = RDC_TY_STRUCT;
    ty.as.name = TEXT("Row");
    OK(v, ty, "Row { b: \"hi\", a: 42 }");
    v.as.record.count = 0;
    OK(v, ty, "Row {  }");

    RdcTy result = {.kind = RDC_TY_RESULT, .as.inner = &ty};
    RdcSnapVal wrapped = {.kind = RDC_SNAP_OK, .as.inner = &v};
    OK(wrapped, result, "Ok(value: Row {  })");
    fields[0].name = TEXT("msg");
    v.as.record.count = 1;
    wrapped.kind = RDC_SNAP_ERR;
    OK(v, result, "Err(error: Error { msg: \"hi\" })");
    OK(wrapped, result, "Err(error: Error { msg: \"hi\" })");
    ERR(v, ty, "cannot restore snapshot value as unknown");

    fields[0].name = TEXT("child");
    fields[0].value.kind = RDC_SNAP_OTHER;
    ERR(v, ty, "cannot restore snapshot value as [{str: !Choice}]");
    fields[0].name = TEXT("task");
    ERR(v, ty, "task.Handle values do not persist across REPL inputs");
    fields[0].name = TEXT("file");
    ERR(v, ty, "cannot restore snapshot value as fs.Entry");
}

static void containers(void) {
    RdcTy str = {.kind = RDC_TY_STR}, num = {.kind = RDC_TY_I64};
    RdcTy map = {.kind = RDC_TY_MAP, .as.map = {&str, &num}};
    RdcSnapEntry entries[] = {
        {{.is_str = true, .as.str = TEXT("{k}")}, {.kind = RDC_SNAP_I64, .as.integer = -3}},
        {{.is_str = true, .as.str = TEXT("")}, {.kind = RDC_SNAP_I64, .as.integer = 9}}
    };
    RdcSnapVal v = {.kind = RDC_SNAP_MAP, .as.map = {entries, 2}};
    OK(v, map, "{\"\\{k\\}\": -3, \"\": 9}");
    entries[1].key.is_str = false;
    entries[1].key.as.integer = 5;
    ERR(v, map, "map key type mismatch in snapshot");
    entries[0].key = entries[1].key;
    map.as.map.key = &num;
    OK(v, map, "{5: -3, 5: 9}");
    entries[0].key.as.integer = INT64_MIN;
    entries[1].value.as.integer = INT64_MIN;
    OK(v, map, "{(-9223372036854775807 - 1): -3, 5: (-9223372036854775807 - 1)}");
    v.as.map.count = 0;
    OK(v, map, "{}");
    RdcTy list = {.kind = RDC_TY_LIST, .as.inner = &map};
    RdcSnapVal outer = {.kind = RDC_SNAP_LIST, .as.list = {&v, 1}};
    OK(outer, list, "[{}]");
    outer.as.list.items = NULL;
    check(&outer, &list, RDC_LITERAL_INVALID, (RdcText){0});

    RdcTy nested[RDC_SNAP_MAX_DEPTH + 1] = {{.kind = RDC_TY_I64}};
    RdcSnapVal vals[RDC_SNAP_MAX_DEPTH + 1] = {{.kind = RDC_SNAP_I64}};
    char expected[2 * RDC_SNAP_MAX_DEPTH];
    for (size_t i = 1; i <= RDC_SNAP_MAX_DEPTH; i++) {
        nested[i] = (RdcTy){.kind = RDC_TY_LIST, .as.inner = &nested[i - 1]};
        vals[i] = (RdcSnapVal){.kind = RDC_SNAP_LIST, .as.list = {&vals[i - 1], 1}};
    }
    size_t end = RDC_SNAP_MAX_DEPTH - 1;
    memset(expected, '[', end);
    expected[end] = '0';
    memset(expected + end + 1, ']', end);
    check(&vals[end], &nested[end], RDC_LITERAL_OK, (RdcText){expected, end * 2 + 1});
    check(&vals[end + 1], &nested[end + 1], RDC_LITERAL_DEPTH, (RdcText){0});
}

static void recursive_fields(void) {
    RdcTy ty = {.kind = RDC_TY_STRUCT, .as.name = TEXT("Node")};
    RdcSnapField fields[RDC_SNAP_MAX_DEPTH + 1] = {0};
    for (size_t i = 0; i <= RDC_SNAP_MAX_DEPTH; i++) {
        fields[i].name = TEXT("next");
        fields[i].value.kind = RDC_SNAP_STRUCT;
        if (i) {
            fields[i].value.as.record.fields = &fields[i - 1];
            fields[i].value.as.record.count = 1;
        }
    }
    RdcFormatted out;
    assert(rdc_literal_of(&fields[RDC_SNAP_MAX_DEPTH - 1].value, &ty, program.items, &out)
           == RDC_LITERAL_OK);
    rdc_formatted_free(&out);
    check(&fields[RDC_SNAP_MAX_DEPTH].value, &ty, RDC_LITERAL_DEPTH, (RdcText){0});
}

static void minimum_roundtrip(void) {
    /* RDSN binding x = Ok([i64::MIN]). The sign bit is in the last byte. */
    const unsigned char data[] = "RDSN\1\0\0\0\1\0\0\0x\012\6\1\0\0\0"
                                 "\1\0\0\0\0\0\0\0\200";
    RdcSnapshot snap;
    assert(!rdc_read_snapshot(data, sizeof data - 1, &snap));
    RdcTy num = {.kind = RDC_TY_I64};
    RdcTy list = {.kind = RDC_TY_LIST, .as.inner = &num};
    RdcTy result = {.kind = RDC_TY_RESULT, .as.inner = &list};
    OK(snap.bindings[0].value, result, "Ok(value: [(-9223372036854775807 - 1)])");
    RdcFormatted text;
    assert(rdc_literal_of(&snap.bindings[0].value, &result, NULL, &text) == RDC_LITERAL_OK);
    rdc_snapshot_free(&snap);
    RdcLexed input;
    RdcParsedExpr expr;
    assert(rdc_lex(text.data, text.len, &input) == RDC_LEX_OK && !input.error_count);
    assert(rdc_parse_expression(&input, &expr) == RDC_PARSE_OK && !expr.error.code.data);
    assert(expr.root && expr.root->kind == RDC_EXPR_CALL);
    const RdcExpr *items = expr.root->as.sequence.args->value;
    assert(items->kind == RDC_EXPR_LIST);
    const RdcExpr *group = items->as.sequence.args->value;
    assert(group->kind == RDC_EXPR_GROUP);
    const RdcExpr *sub = group->as.inner;
    assert(sub->kind == RDC_EXPR_BINARY && sub->as.pair.op->kind == RDC_MINUS);
    const RdcExpr *neg = sub->as.pair.left;
    assert(neg->kind == RDC_EXPR_UNARY && neg->range.first->kind == RDC_MINUS);
    assert(neg->as.inner->range.first->as.integer == INT64_MAX);
    assert(sub->as.pair.right->range.first->as.integer == 1);
    rdc_expr_free(&expr);
    rdc_lex_free(&input);
    rdc_formatted_free(&text);
}

static void roundtrip(void) {
    /* Exact RDSN layout for a list of two i64s from the specialized writer. */
    const unsigned char data[] = "RDSN\1\0\0\0\2\0\0\0xs\6\2\0\0\0"
                                 "\1\1\0\0\0\0\0\0\0" "\1\2\0\0\0\0\0\0\0";
    RdcSnapshot snap;
    assert(!rdc_read_snapshot(data, sizeof data - 1, &snap));
    RdcTy num = {.kind = RDC_TY_I64};
    RdcTy list = {.kind = RDC_TY_LIST, .as.inner = &num};
    RdcFormatted text;
    assert(rdc_literal_of(&snap.bindings[0].value, &list, NULL, &text) == RDC_LITERAL_OK);
    rdc_snapshot_free(&snap);
    assert(text.len == 6 && !memcmp(text.data, "[1, 2]", 6));
    RdcLexed input;
    RdcParsedExpr expr;
    assert(rdc_lex(text.data, text.len, &input) == RDC_LEX_OK && !input.error_count);
    assert(rdc_parse_expression(&input, &expr) == RDC_PARSE_OK && !expr.error.code.data);
    assert(expr.root && expr.root->kind == RDC_EXPR_LIST);
    const RdcArg *a = expr.root->as.sequence.args;
    assert(a && a->next && !a->next->next);
    assert(a->value->range.first->as.integer == 1);
    assert(a->next->value->range.first->as.integer == 2);
    rdc_expr_free(&expr);
    rdc_lex_free(&input);
    rdc_formatted_free(&text);
    assert(rdc_read_snapshot(data, sizeof data - 2, &snap));
    assert(!snap.storage && !snap.count);
}

int main(void) {
    const char source[] =
        "struct Node { next: Node }\n"
        "enum Choice { Pair(a: i64, b: str), Single(msg: str) }\n"
        "struct Row { a: i64 b: str child: [{str: !Choice}] task: task.Handle<i64> file: fs.Entry }";
    RdcLexed lexed;
    assert(rdc_lex(source, sizeof source - 1, &lexed) == RDC_LEX_OK && !lexed.error_count);
    assert(rdc_parse_program(&lexed, &program) == RDC_PARSE_OK && !program.errors);
    scalars();
    nonfinite();
    records();
    containers();
    recursive_fields();
    minimum_roundtrip();
    roundtrip();
    rdc_program_free(&program);
    rdc_lex_free(&lexed);
#ifdef TEST_ALLOC
    printf("%zu failures checked\n", failures);
#endif
}
