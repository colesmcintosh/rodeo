/* cc -std=c11 -Wall -Wextra -Wpedantic -Werror compiler/types.c compiler/methods.c compiler/tests/methods.c
 * Oracle: crates/rodeo/src/stdlib.rs::method_sig at e7d86308cdbdfdaebd032302244830ae95ac5271.
 */
#include "../methods.h"
#include <assert.h>
#include <string.h>

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define TEXT(s) ((RdcText){s, sizeof(s) - 1})

static const RdcTy str = {.kind = RDC_TY_STR};
static const RdcTy result = {RDC_TY_RESULT, .as.inner = &str};
static const RdcTy handle = {RDC_TY_HANDLE, .as.inner = &result};
static const RdcTy receivers[] = {
    {.kind = RDC_TY_I64}, {.kind = RDC_TY_F64}, {.kind = RDC_TY_BOOL},
    {.kind = RDC_TY_STR}, {.kind = RDC_TY_VOID}, {.kind = RDC_TY_DURATION},
    {.kind = RDC_TY_ERROR}, {RDC_TY_LIST, .as.inner = &str},
    {RDC_TY_MAP, .as.map = {&str, &handle}}, {RDC_TY_RESULT, .as.inner = &str},
    {RDC_TY_STRUCT, .as.name = {"str", 3}}, {RDC_TY_ENUM, .as.name = {"E", 1}},
    {RDC_TY_HANDLE, .as.inner = &result}, {RDC_TY_FN, .as.fn = {&str, 1, &result}},
    {.kind = RDC_TY_UNKNOWN}
};

static void expect(const RdcTy *recv, RdcText name, const char *expected) {
    RdcMethodSig sig = {.count = 1, .params = {str}, .ret = handle};
    bool found = rdc_method_sig(recv, name, &sig);
    assert(found == (expected != NULL));
    if (!found) {
        assert(sig.count == 1 && rdc_ty_equal(&sig.params[0], &str));
        assert(rdc_ty_equal(&sig.ret, &handle));
        return;
    }
    assert(sig.count <= COUNT(sig.params));
    const RdcTy fn = {RDC_TY_FN, .as.fn = {sig.params, sig.count, &sig.ret}};
    char buf[128];
    assert(rdc_ty_display(&fn, buf, sizeof buf) == strlen(expected));
    assert(!strcmp(buf, expected));
}

static void check_methods(void) {
    /* Try each name on every kind, including kinds with no methods. */
    const struct {
        const char *name, *list, *map, *string, *number;
    } cases[] = {
        {"len", "fn() -> i64", "fn() -> i64", "fn() -> i64", NULL},
        {"push", "fn(str) -> void", NULL, NULL, NULL},
        {"get", "fn(i64) -> !str", NULL, NULL, NULL},
        {"slice", "fn(i64, i64) -> [str]", NULL, "fn(i64, i64) -> str", NULL},
        {"contains", "fn(str) -> bool", NULL, "fn(str) -> bool", NULL},
        {"sort", "fn() -> void", NULL, NULL, NULL},
        {"join", "fn(str) -> str", NULL, NULL, NULL},
        {"get_or", NULL, "fn(str, task.Handle<!str>) -> task.Handle<!str>", NULL, NULL},
        {"has", NULL, "fn(str) -> bool", NULL, NULL},
        {"keys", NULL, "fn() -> [str]", NULL, NULL},
        {"set", NULL, "fn(str, task.Handle<!str>) -> void", NULL, NULL},
        {"lines", NULL, NULL, "fn() -> [str]", NULL},
        {"split", NULL, NULL, "fn(str) -> [str]", NULL},
        {"trim", NULL, NULL, "fn() -> str", NULL},
        {"lower", NULL, NULL, "fn() -> str", NULL},
        {"upper", NULL, NULL, "fn() -> str", NULL},
        {"starts_with", NULL, NULL, "fn(str) -> bool", NULL},
        {"ends_with", NULL, NULL, "fn(str) -> bool", NULL},
        {"replace", NULL, NULL, "fn(str, str) -> str", NULL},
        {"to_i64", NULL, NULL, "fn() -> !i64", NULL},
        {"to_f64", NULL, NULL, "fn() -> !f64", NULL},
        {"fmt", NULL, NULL, NULL, "fn(i64) -> str"},
        {"sort_by", NULL, NULL, NULL, NULL},
        {"unwrap", NULL, NULL, NULL, NULL},
        {"wait", NULL, NULL, NULL, NULL}
    };
    for (size_t i = 0; i < COUNT(receivers); ++i) {
        for (size_t j = 0; j < COUNT(cases); ++j) {
            const char *expected = NULL;
            switch (receivers[i].kind) {
            case RDC_TY_LIST: expected = cases[j].list; break;
            case RDC_TY_MAP: expected = cases[j].map; break;
            case RDC_TY_STR: expected = cases[j].string; break;
            case RDC_TY_I64:
            case RDC_TY_F64: expected = cases[j].number; break;
            default: break;
            }
            RdcText name = {cases[j].name, strlen(cases[j].name)};
            expect(&receivers[i], name, expected);
        }
    }
}

static void check_elements(void) {
    for (size_t i = 0; i < COUNT(receivers); ++i) {
        const RdcTy *elem = &receivers[i];
        const RdcTy list = {RDC_TY_LIST, .as.inner = elem};
        bool comparable = elem->kind == RDC_TY_I64 || elem->kind == RDC_TY_F64 ||
                          elem->kind == RDC_TY_BOOL || elem->kind == RDC_TY_STR ||
                          elem->kind == RDC_TY_DURATION || elem->kind == RDC_TY_UNKNOWN;
        RdcMethodSig sig;
        assert(rdc_method_sig(&list, TEXT("contains"), &sig) == comparable);
        if (comparable) {
            assert(sig.count == 1 && rdc_ty_equal(&sig.params[0], elem));
            assert(sig.ret.kind == RDC_TY_BOOL);
        }
        expect(&list, TEXT("sort"), comparable ? "fn() -> void" : NULL);
        expect(&list, TEXT("join"), elem->kind == RDC_TY_STR ? "fn(str) -> str" : NULL);
        assert(rdc_method_sig(&list, TEXT("get"), &sig));
        assert(sig.ret.kind == RDC_TY_RESULT && sig.ret.as.inner == elem);
        assert(rdc_method_sig(&list, TEXT("slice"), &sig));
        assert(rdc_ty_equal(&sig.ret, &list));
        assert(rdc_method_sig(&list, TEXT("push"), &sig));
        assert(sig.count == 1 && rdc_ty_equal(&sig.params[0], elem));
    }
}

static void check_borrows(void) {
    const RdcTy key = {.kind = RDC_TY_I64};
    const RdcTy map = {RDC_TY_MAP, .as.map = {&key, &result}};
    RdcMethodSig keys, split;
    {
        const char name[] = {'k', 'e', 'y', 's'};
        assert(rdc_method_sig(&map, (RdcText){name, sizeof name}, &keys));
        const RdcTy local = {.kind = RDC_TY_STR};
        assert(rdc_method_sig(&local, TEXT("split"), &split));
    }
    expect(&map, TEXT("get_or"), "fn(i64, !str) -> !str");
    expect(&map, TEXT("has"), "fn(i64) -> bool");
    expect(&map, TEXT("set"), "fn(i64, !str) -> void");
    assert(keys.ret.kind == RDC_TY_LIST && keys.ret.as.inner == &key);
    assert(split.ret.kind == RDC_TY_LIST && rdc_ty_equal(split.ret.as.inner, &str));
    expect(&str, TEXT("Len"), NULL);
    expect(&str, TEXT("len\0x"), NULL);
    expect(&str, (RdcText){NULL, 0}, NULL);
}

int main(void) {
    check_methods();
    check_elements();
    check_borrows();
    return 0;
}
