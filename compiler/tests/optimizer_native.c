#include "../optimizer_native.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static RdcLexed lexed;
static RdcParsedProgram program;

static RdcItem *parse(const char *src) {
    assert(rdc_lex(src, strlen(src), &lexed) == RDC_LEX_OK && !lexed.error_count);
    assert(rdc_parse_program(&lexed, &program) == RDC_PARSE_OK && !program.errors);
    assert(program.items);
    return program.items;
}

static void clear(void) {
    rdc_program_free(&program);
    rdc_lex_free(&lexed);
}

static void mapping(void) {
    assert(!strcmp(rdc_native_c_type(RDC_NATIVE_I64), "int64_t"));
    assert(!strcmp(rdc_native_c_type(RDC_NATIVE_F64), "double"));
    assert(!strcmp(rdc_native_c_type(RDC_NATIVE_BOOL), "int"));
    assert(!strcmp(rdc_native_field(RDC_NATIVE_I64), "as.i"));
    assert(!strcmp(rdc_native_field(RDC_NATIVE_F64), "as.f"));
    assert(!strcmp(rdc_native_field(RDC_NATIVE_BOOL), "as.b"));
    assert(!rdc_native_c_type(RDC_NATIVE_NONE) && !rdc_native_field(RDC_NATIVE_NONE));
    assert(!rdc_native_of(NULL) && !rdc_is_result_type(NULL) && !rdc_returns_voidish(NULL));
    assert(!rdc_is_i64_list(NULL) && !rdc_is_str_list(NULL));
}

static void matrix(void) {
    /* Include syntax-only shapes to exercise the emitter's spelling rules
     * independently of which signatures the semantic checker permits. */
    const struct {
        const char *name;
        RdcNativeKind scalar;
        bool voidish;
    } types[] = {
        {"i64", RDC_NATIVE_I64, false}, {"f64", RDC_NATIVE_F64, false},
        {"bool", RDC_NATIVE_BOOL, false}, {"void", RDC_NATIVE_NONE, true},
        {"!void", RDC_NATIVE_NONE, true}, {"!!void", RDC_NATIVE_NONE, true},
        {"!i64", RDC_NATIVE_NONE, false}, {"!bool", RDC_NATIVE_NONE, false},
        {"!f64", RDC_NATIVE_NONE, false}, {"!!i64", RDC_NATIVE_NONE, false},
        {"str", RDC_NATIVE_NONE, false}, {"Duration", RDC_NATIVE_NONE, false},
        {"Error", RDC_NATIVE_NONE, false}, {"Row", RDC_NATIVE_NONE, false},
        {"[str]", RDC_NATIVE_NONE, false}, {"[i64]", RDC_NATIVE_NONE, false},
        {"[f64]", RDC_NATIVE_NONE, false}, {"[bool]", RDC_NATIVE_NONE, false},
        {"![i64]", RDC_NATIVE_NONE, false}, {"[!i64]", RDC_NATIVE_NONE, false},
        {"[!str]", RDC_NATIVE_NONE, false}, {"[[str]]", RDC_NATIVE_NONE, false},
        {"[[i64]]", RDC_NATIVE_NONE, false}, {"{str: i64}", RDC_NATIVE_NONE, false},
        {"task.Handle<i64>", RDC_NATIVE_NONE, false}, {"lib.i64", RDC_NATIVE_NONE, false},
        {"lib.void", RDC_NATIVE_NONE, false}, {"[lib.str]", RDC_NATIVE_NONE, false},
        {"i64<T>", RDC_NATIVE_I64, false}
    };
    size_t count = 0;
    for (size_t i = 0; i < sizeof types / sizeof *types; i++) {
        for (size_t j = 0; j <= sizeof types / sizeof *types; j++) {
            for (unsigned main_fn = 0; main_fn < 2; main_fn++) {
                char src[256];
                int n = snprintf(src, sizeof src, "fn %s(%s%s) -> %s {}",
                                 main_fn ? "main" : "main_2", j ? "x: " : "",
                                 j ? types[j - 1].name : "", types[i].name);
                assert(n > 0 && (size_t)n < sizeof src);
                RdcItem *fn = parse(src);
                RdcType *ret = fn->as.function.ret;
                RdcNativeSig sig;
                assert(rdc_native_signature(fn, &sig) == RDC_NATIVE_OK);
                bool result = types[i].name[0] == '!';
                assert(sig.count == (j ? 1u : 0u));
                if (j) assert(sig.params[0] == types[j - 1].scalar);
                else assert(!sig.params);
                assert(sig.ret_native == types[i].scalar && sig.ret_void == types[i].voidish);
                assert(sig.ret_result == result && rdc_is_result_type(ret) == result);
                bool native = !main_fn && (!j || types[j - 1].scalar) && !result &&
                              (types[i].voidish || types[i].scalar);
                assert(sig.native_abi == native);
                const char *expected = !native ? "RdVal" : sig.ret_void ? "void" :
                                       rdc_native_c_type(types[i].scalar);
                assert(!strcmp(rdc_native_impl_type(&sig), expected));
                assert(rdc_is_i64_list(ret) == !strcmp(types[i].name, "[i64]"));
                assert(rdc_is_str_list(ret) == !strcmp(types[i].name, "[str]"));
                rdc_native_sig_free(&sig);
                assert(!sig.params && !sig.count && !sig.native_abi && !sig.ret_result);
                clear();
                count++;
            }
        }
    }
    printf("%zu signature combinations checked\n", count);
}

static RdcNativeKind lookup(void *data, RdcText name) {
    assert(data);
    if (name.len == 1 && name.data[0] == 'x') return RDC_NATIVE_I64;
    if (name.len == 1 && name.data[0] == 'b') return RDC_NATIVE_BOOL;
    return RDC_NATIVE_NONE;
}

static const RdcType *local_type(void *data, RdcText name) {
    return name.len == 2 && !memcmp(name.data, "xs", 2) ? data : NULL;
}

static void expressions(void) {
    RdcItem *fn = parse(
        "fn f(xs: [i64], x: i64, b: bool, r: !i64) -> void {\n"
        " 1\n ((1.5))\n true\n false\n (x)\n b\n r\n missing\n 1ms\n \"str\"\n"
        " -1\n !false\n x+1\n x.n\n x[0]\n f()\n x?\n"
        " ((xs))\n [x, (1)]\n []\n [x, -1]\n [1.0]\n [x, r]\n [true]\n [x + 1]\n}");
    const RdcField *p = fn->as.function.params;
    RdcNativeContext ctx = {true, p->type, lookup, local_type};
    assert(rdc_native_local(&ctx, p->next->type) == RDC_NATIVE_I64);
    assert(!rdc_native_local(&ctx, p->next->next->next->type));
    ctx.unbox = false;
    assert(!rdc_native_local(&ctx, p->next->type));
    const RdcStmt *s = fn->as.function.body->statements;
    const RdcNativeKind expected[] = {
        RDC_NATIVE_I64, RDC_NATIVE_F64, RDC_NATIVE_BOOL, RDC_NATIVE_BOOL,
        RDC_NATIVE_I64, RDC_NATIVE_BOOL, RDC_NATIVE_NONE, RDC_NATIVE_NONE,
        RDC_NATIVE_NONE, RDC_NATIVE_NONE, RDC_NATIVE_NONE, RDC_NATIVE_NONE,
        RDC_NATIVE_NONE, RDC_NATIVE_NONE, RDC_NATIVE_NONE, RDC_NATIVE_NONE, RDC_NATIVE_NONE
    };
    for (size_t i = 0; i < sizeof expected / sizeof *expected; i++, s = s->next) {
        assert(rdc_native_peek(&ctx, s->as.expr) == expected[i]);
        assert(!rdc_expr_is_i64_list(&ctx, s->as.expr));
    }
    assert(rdc_expr_is_i64_list(&ctx, s->as.expr));
    assert(!rdc_expr_is_i64_list(NULL, s->as.expr));
    s = s->next;
    assert(rdc_native_i64_items(&ctx, s->as.expr));
    assert(!rdc_native_i64_items(NULL, s->as.expr));
    assert(!rdc_expr_is_i64_list(&ctx, s->as.expr));
    for (s = s->next; s; s = s->next) assert(!rdc_native_i64_items(&ctx, s->as.expr));
    assert(!rdc_native_peek(&ctx, NULL) && !rdc_native_i64_items(&ctx, NULL));
    clear();
}

#ifdef RDC_NATIVE_ALLOC_TEST
static bool fail;
void *native_test_malloc(size_t n) {
    return fail ? NULL : malloc(n);
}
#endif

static void many_params(void) {
    enum { N = 32768, DEPTH = 255 };
    static char src[20 * N + 1024];
    const char *head = "fn huge(";
    strcpy(src, head);
    size_t pos = strlen(head);
    for (int i = 0; i < N; i++) {
        int n = snprintf(src + pos, sizeof src - pos, "p%d: %s,", i,
                         i % 3 == 0 ? "i64" : i % 3 == 1 ? "f64" : "bool");
        assert(n > 0 && (size_t)n < sizeof src - pos);
        pos += (size_t)n;
    }
    strcpy(src + pos, ") -> void {}");
    RdcItem *fn = parse(src);
    RdcNativeSig sig;
#ifdef RDC_NATIVE_ALLOC_TEST
    fail = true;
    assert(rdc_native_signature(fn, &sig) == RDC_NATIVE_NO_MEMORY && !sig.params && !sig.count);
    rdc_native_sig_free(&sig);
    fail = false;
#endif
    assert(rdc_native_signature(fn, &sig) == RDC_NATIVE_OK);
    clear(); /* The summary remains valid after releasing the entire AST. */
    assert(sig.count == N && sig.native_abi && sig.ret_void);
    for (size_t i = 0; i < N; i++)
        assert(sig.params[i] == (i % 3 == 0 ? RDC_NATIVE_I64 :
                                 i % 3 == 1 ? RDC_NATIVE_F64 : RDC_NATIVE_BOOL));
    rdc_native_sig_free(&sig);
    strcpy(src + pos, "last: !i64) -> ");
    pos += strlen("last: !i64) -> ");
    memset(src + pos, '!', DEPTH);
    strcpy(src + pos + DEPTH, "void {}");
    fn = parse(src);
    assert(rdc_native_signature(fn, &sig) == RDC_NATIVE_OK && !sig.native_abi);
    assert(sig.count == N + 1 && !sig.params[N] && sig.ret_result && sig.ret_void);
    rdc_native_sig_free(&sig);
    fn->as.function.params->type = NULL;
    assert(rdc_native_signature(fn, &sig) == RDC_NATIVE_INVALID_FUNCTION && !sig.params);
    clear();
    assert(rdc_native_signature(parse("struct Row {}"), &sig) == RDC_NATIVE_INVALID_FUNCTION);
    clear();
    assert(rdc_native_signature(NULL, &sig) == RDC_NATIVE_INVALID_FUNCTION);
}

int main(void) {
    mapping();
    matrix();
    expressions();
    many_params();
    return 0;
}
