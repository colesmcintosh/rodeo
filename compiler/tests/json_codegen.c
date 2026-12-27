#include "../json_codegen.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static RdcLexed lexed;
static RdcParsedProgram program;
static RdcJsonCodegen *g;

static const RdcField *start(const char *src) {
    assert(rdc_lex(src, strlen(src), &lexed) == RDC_LEX_OK && !lexed.error_count);
    assert(rdc_parse_program(&lexed, &program) == RDC_PARSE_OK && !program.errors);
    const RdcItem *fn = program.items;
    assert(fn);
    while (fn->next) fn = fn->next;
    assert(fn->kind == RDC_ITEM_FN);
    g = rdc_json_codegen_new(program.items);
    assert(g && !rdc_json_prototypes(g).len && !rdc_json_definitions(g).len);
    return fn->as.function.params;
}

static void finish(void) {
    rdc_json_codegen_free(g);
    rdc_program_free(&program);
    rdc_lex_free(&lexed);
}

static RdcJsonParser request(const RdcType *type, const char *name) {
    RdcJsonParser p;
    assert(rdc_json_codegen_request(g, type, &p) == RDC_JSON_OK);
    assert(!strcmp(p.name, name) && p.descriptor);
    return p;
}

static void reject(const RdcType *type, RdcJsonStatus status) {
    RdcJsonParser p = {"previous", "previous"};
    size_t n = rdc_json_prototypes(g).len, m = rdc_json_definitions(g).len;
    assert(rdc_json_codegen_request(g, type, &p) == status);
    assert(!p.name && !p.descriptor);
    assert(n == rdc_json_prototypes(g).len && m == rdc_json_definitions(g).len);
}

static void same(RdcText a, RdcText b) {
    assert(a.len == b.len && (!a.len || !memcmp(a.data, b.data, a.len)));
}

static const char nested[] =
    "struct Leaf { n: i64 }\n"
    "struct Pair { left: Leaf, right: !Leaf, rows: [Leaf], buckets: {i64: [Leaf]} }\n"
    "fn f(a: Pair, b: !Pair, c: Leaf, d: [!Leaf], e: {str: [!Leaf]}, x: i64, y: !i64) -> void {}";

static void ordering(void) {
    const RdcField *p = start(nested);
    RdcJsonParser pair = request(p->type, "rd_jp_0");
    assert(!strcmp(pair.descriptor,
        "struct:Pair:(left=struct:Leaf:(n=i64);right=struct:Leaf:(n=i64);"
        "rows=[struct:Leaf:(n=i64)];buckets={str:[struct:Leaf:(n=i64)]})"));
    const char protos[] =
        "static RdVal rd_jp_0(RdVal s);\nstatic RdVal rd_jpi_0(RdJson *j);\n"
        "static RdVal rd_jp_1(RdVal s);\nstatic RdVal rd_jpi_1(RdJson *j);\n"
        "static RdVal rd_jp_2(RdVal s);\nstatic RdVal rd_jpi_2(RdJson *j);\n"
        "static RdVal rd_jp_3(RdVal s);\nstatic RdVal rd_jpi_3(RdJson *j);\n";
    same(rdc_json_prototypes(g), (RdcText){protos, sizeof protos - 1});
    RdcText defs = rdc_json_definitions(g);
    const char *cursor = defs.data;
    const char *order[] = {"rd_jpi_1(RdJson", "rd_jpi_2(RdJson", "rd_jpi_3(RdJson", "rd_jpi_0(RdJson"};
    for (size_t i = 0; i < sizeof order / sizeof *order; i++) {
        cursor = strstr(cursor, order[i]);
        assert(cursor);
    }
    assert(strstr(defs.data, "RdVal item = rd_jpi_1(j);"));
    assert(strstr(defs.data, "RdVal val = rd_jpi_2(j);"));
    p = p->next;
    RdcJsonParser duplicate = request(p->type, "rd_jp_0");
    assert(duplicate.name == pair.name && duplicate.descriptor == pair.descriptor);
    p = p->next;
    request(p->type, "rd_jp_1");
    p = p->next;
    request(p->type, "rd_jp_2");
    p = p->next;
    assert(!strcmp(request(p->type, "rd_jp_3").descriptor, "{str:[struct:Leaf:(n=i64)]}"));
    same(rdc_json_prototypes(g), (RdcText){protos, sizeof protos - 1});
    assert(defs.len == rdc_json_definitions(g).len);
    p = p->next;
    request(p->type, "rd_jp_4");
    assert(!strcmp(request(p->next->type, "rd_jp_4").descriptor, "i64"));
    assert(!strcmp(pair.name, "rd_jp_0"));
    finish();
}

static void named_types(void) {
    const RdcField *p = start("enum Kind { One } struct Empty {} "
        "fn f(a: Error, b: fs.Entry, c: proc.Output, d: http.Response, e: Empty, "
        "f: Kind, g: task.Handle<i64>, h: task.Handle<str>, i: Duration) -> void {}");
    const char *keys[] = {
        "struct:Error:(msg=str;code=str)",
        "struct:fs.Entry:(path=str;is_file=bool;is_dir=bool;size=i64)",
        "struct:proc.Output:(stdout=str;stderr=str;status=i64)",
        "struct:http.Response:(status=i64;body=str;ok=bool)",
        "struct:Empty:()", "Kind", "task.Handle", "task.Handle", "Duration"
    };
    const char *names[] = {"rd_jp_0", "rd_jp_1", "rd_jp_2", "rd_jp_3", "rd_jp_4",
                           "rd_jp_5", "rd_jp_6", "rd_jp_6", "rd_jp_7"};
    for (size_t i = 0; i < sizeof keys / sizeof *keys; i++, p = p->next)
        assert(!strcmp(request(p->type, names[i]).descriptor, keys[i]));
    assert(!p);
    assert(strstr(rdc_json_definitions(g).data, "rd_json_read_desc(j, \"task.Handle\")"));
    finish();

    p = start("struct Error {other: str} struct Error {n: i64} fn f(x: Error) -> void {}");
    assert(!strcmp(request(p->type, "rd_jp_0").descriptor, "struct:Error:(n=i64)"));
    finish();
    p = start("struct str { n: i64 } fn f(x: Error) -> void {}");
    assert(!strcmp(request(p->type, "rd_jp_0").descriptor,
           "struct:Error:(msg=struct:str:(n=i64);code=struct:str:(n=i64))"));
    assert(strstr(rdc_json_definitions(g).data, "RdVal fv = rd_json_read_str(j);"));
    finish();
}

static void invalid_types(void) {
    const RdcField *p = start("struct A { child: [A] } struct B { c: !C } struct C { b: {str:B} }"
        "fn f(a: A, b: B, c: str, d: i64) -> void {}");
    request(p->next->next->type, "rd_jp_0");
    reject(p->type, RDC_JSON_RECURSIVE_TYPE);
    reject(p->next->type, RDC_JSON_RECURSIVE_TYPE);
    RdcType bad = {.kind = RDC_TYPE_RESULT, .children = &bad};
    reject(&bad, RDC_JSON_RECURSIVE_TYPE);
    reject(NULL, RDC_JSON_INVALID_TYPE);
    reject(&(RdcType){.kind = RDC_TYPE_LIST}, RDC_JSON_INVALID_TYPE);
    reject(&(RdcType){.kind = RDC_TYPE_MAP, .children = &bad}, RDC_JSON_INVALID_TYPE);
    RdcToken forged = {.kind = RDC_IDENT, .as.text = {"a\"b", 3}};
    reject(&(RdcType){.kind = RDC_TYPE_NAMED, .range.first = &forged}, RDC_JSON_INVALID_TYPE);
    request(p->next->next->next->type, "rd_jp_1");
    finish();
}

static void bounds(void) {
    g = rdc_json_codegen_new(NULL);
    assert(g);
    RdcToken scalar = {.kind = RDC_IDENT, .as.text = {"str", 3}};
    RdcType levels[257] = {{.kind = RDC_TYPE_NAMED, .range.first = &scalar}};
    for (size_t i = 1; i < 257; i++)
        levels[i] = (RdcType){.kind = RDC_TYPE_LIST, .children = &levels[i - 1]};
    assert(strlen(request(&levels[255], "rd_jp_0").descriptor) == 513);
    request(&levels[1], "rd_jp_254");
    reject(&levels[256], RDC_JSON_LIMIT);
    request(levels, "rd_jp_255");
    rdc_json_codegen_free(g);

    /* A small acyclic graph can expand to a very large descriptor. */
    char src[2048] = "struct S0 { value: i64 }\n";
    for (int i = 1; i <= 20; i++) {
        size_t n = strlen(src);
        int k = snprintf(src + n, sizeof src - n, "struct S%d { a: S%d, b: S%d }\n", i, i - 1, i - 1);
        assert(k > 0 && (size_t)k < sizeof src - n);
    }
    strcat(src, "fn f(x: S20, y: S0) -> void {}");
    const RdcField *p = start(src);
    reject(p->type, RDC_JSON_LIMIT);
    request(p->next->type, "rd_jp_0");
    finish();
}

static void wide_struct(void) {
    static char src[32768] = "struct Wide {";
    size_t n = strlen(src);
    for (size_t i = 0; i < 1024; i++) {
        int k = snprintf(src + n, sizeof src - n, " field%zu: [Leaf],", i);
        assert(k > 0 && (size_t)k < sizeof src - n);
        n += (size_t)k;
    }
    strcat(src, "} struct Leaf { n: i64 } fn f(x: Wide, y: bool) -> void {}");
    const RdcField *p = start(src);
    request(p->type, "rd_jp_0");
    request(p->next->type, "rd_jp_3");
    const char *defs = rdc_json_definitions(g).data;
    assert(strstr(defs, "rd_struct_new(\"Wide\", 1024)"));
    assert(strstr(defs, "rd_struct_set(st, 1023, \"field1023\", fv);"));
    assert(strstr(defs, "if (!seen_1023) { rd_json_fail_missing(j, \"field1023\", 9);"));
    finish();
}

#ifdef RDC_JSON_ALLOC_TEST
/* Redirect only the code generator's allocation calls in this build. */
static size_t calls, fail_at;
void *test_malloc(size_t n);
void *test_realloc(void *p, size_t n);

void *test_malloc(size_t n) {
    return ++calls == fail_at ? NULL : malloc(n);
}

void *test_realloc(void *p, size_t n) {
    return ++calls == fail_at ? NULL : realloc(p, n);
}

static void allocation_failures(void) {
    calls = 0;
    fail_at = 1;
    assert(!rdc_json_codegen_new(NULL));
    fail_at = 0;
    const RdcField *p = start(nested);
    const RdcType *initial = p->next->next->next->next->next->type;
    request(initial, "rd_jp_0");
    RdcJsonCodegen *prefix = g;
    g = rdc_json_codegen_new(program.items);
    assert(g);
    request(initial, "rd_jp_0");
    calls = 0;
    request(p->type, "rd_jp_1");
    size_t total = calls;
    assert(total > 10);
    for (size_t i = 1; i <= total; i++) {
        RdcJsonCodegen *trial = rdc_json_codegen_new(program.items);
        assert(trial);
        RdcJsonParser first, result;
        assert(rdc_json_codegen_request(trial, initial, &first) == RDC_JSON_OK);
        calls = 0;
        fail_at = i;
        assert(rdc_json_codegen_request(trial, p->type, &result) == RDC_JSON_NO_MEMORY);
        fail_at = 0;
        assert(!result.name && !result.descriptor);
        same(rdc_json_prototypes(trial), rdc_json_prototypes(prefix));
        same(rdc_json_definitions(trial), rdc_json_definitions(prefix));
        assert(!strcmp(first.name, "rd_jp_0") && !strcmp(first.descriptor, "i64"));
        assert(rdc_json_codegen_request(trial, p->type, &result) == RDC_JSON_OK);
        assert(!strcmp(result.name, "rd_jp_1"));
        same(rdc_json_prototypes(trial), rdc_json_prototypes(g));
        same(rdc_json_definitions(trial), rdc_json_definitions(g));
        rdc_json_codegen_free(trial);
    }
    printf("Registry creation and %zu nested allocations checked\n", total);
    rdc_json_codegen_free(prefix);
    finish();
}
#endif

int main(void) {
    ordering();
    named_types();
    invalid_types();
    bounds();
    wide_struct();
#ifdef RDC_JSON_ALLOC_TEST
    allocation_failures();
#endif
    rdc_json_codegen_free(NULL);
    return 0;
}
