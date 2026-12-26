/* cc -std=c11 -Wall -Wextra -Wpedantic -Werror compiler/types.c compiler/tests/types.c
 * Oracle: crates/rodeo/src/types.rs at e7d86308cdbdfdaebd032302244830ae95ac5271.
 */
#include "../types.h"
#include <assert.h>
#include <string.h>

static void expect(const RdcTy *ty, const char *bytes, size_t len) {
    char buf[128];
    assert(len + 1 < sizeof buf);
    assert(rdc_ty_display(ty, NULL, 0) == len);
    for (size_t cap = 0; cap <= len; ++cap) {
        memset(buf, 'x', sizeof buf);
        assert(rdc_ty_display(ty, buf, cap) == SIZE_MAX);
        assert(buf[cap] == 'x');
    }
    memset(buf, 'x', sizeof buf);
    assert(rdc_ty_display(ty, buf, len + 1) == len);
    assert(!memcmp(buf, bytes, len) && buf[len] == 0 && buf[len + 1] == 'x');
}

#define EXPECT(ty, s) expect(ty, s, sizeof(s) - 1)

static void check_variants(void) {
    const RdcTy unknown = {.kind = RDC_TY_UNKNOWN};
    const struct {
        RdcTy ty;
        const char *display;
        bool numeric, comparable, result;
    } cases[] = {
        {{.kind = RDC_TY_I64}, "i64", true, true, false},
        {{.kind = RDC_TY_F64}, "f64", true, true, false},
        {{.kind = RDC_TY_BOOL}, "bool", false, true, false},
        {{.kind = RDC_TY_STR}, "str", false, true, false},
        {{.kind = RDC_TY_VOID}, "void", false, false, false},
        {{.kind = RDC_TY_DURATION}, "Duration", false, true, false},
        {{.kind = RDC_TY_ERROR}, "Error", false, false, false},
        {{RDC_TY_LIST, .as.inner = &unknown}, "[unknown]", false, false, false},
        {{RDC_TY_MAP, .as.map = {&unknown, &unknown}}, "{unknown: unknown}", false, false, false},
        {{RDC_TY_RESULT, .as.inner = &unknown}, "!unknown", false, false, true},
        {{RDC_TY_STRUCT, .as.name = {"Foo", 3}}, "Foo", false, false, false},
        {{RDC_TY_ENUM, .as.name = {"Foo", 3}}, "Foo", false, false, false},
        {{RDC_TY_HANDLE, .as.inner = &unknown}, "task.Handle", false, false, false},
        {{RDC_TY_FN, .as.fn = {NULL, 0, &unknown}}, "fn() -> unknown", false, false, false},
        {unknown, "unknown", false, true, false}
    };
    const size_t count = sizeof cases / sizeof cases[0];
    for (size_t i = 0; i < count; ++i) {
        const RdcTy *ty = &cases[i].ty;
        expect(ty, cases[i].display, strlen(cases[i].display));
        assert(rdc_ty_is_numeric(ty) == cases[i].numeric);
        assert(rdc_ty_is_comparable(ty) == cases[i].comparable);
        assert(rdc_ty_is_result(ty) == cases[i].result);
        assert(rdc_ty_result_inner(ty) == (cases[i].result ? &unknown : NULL));
        for (size_t j = 0; j < count; ++j)
            assert(rdc_ty_equal(ty, &cases[j].ty) == (i == j));
    }
}

static void check_nested(void) {
    const RdcTy key = {.kind = RDC_TY_STR}, num = {.kind = RDC_TY_I64};
    const RdcTy list = {RDC_TY_LIST, .as.inner = &num};
    const RdcTy map = {RDC_TY_MAP, .as.map = {&key, &list}};
    const RdcTy nested = {RDC_TY_MAP, .as.map = {&num, &map}};
    const RdcTy result = {RDC_TY_RESULT, .as.inner = &nested};
    const RdcTy handle = {RDC_TY_HANDLE, .as.inner = &result};
    const RdcTy callback = {RDC_TY_FN, .as.fn = {NULL, 0, &key}};
    const RdcTy params[] = {callback, list}, reversed[] = {list, callback};
    const RdcTy fn = {RDC_TY_FN, .as.fn = {params, 2, &handle}};
    EXPECT(&fn, "fn(fn() -> str, [i64]) -> task.Handle<!{i64: {str: [i64]}}>");
    assert(rdc_ty_result_inner(&result) == &nested);

    const RdcTy unknown = {.kind = RDC_TY_UNKNOWN};
    const RdcTy generic = {RDC_TY_HANDLE, .as.inner = &unknown};
    const RdcTy wrapped = {RDC_TY_HANDLE, .as.inner = &generic};
    EXPECT(&wrapped, "task.Handle<task.Handle>");
    assert(!rdc_ty_equal(&handle, &generic));

    const RdcTy copy = num;
    const RdcTy other[] = {callback, {RDC_TY_LIST, .as.inner = &copy}};
    RdcTy alt = {RDC_TY_FN, .as.fn = {other, 2, &handle}};
    assert(rdc_ty_equal(&fn, &alt));
    alt.as.fn.params = reversed;
    assert(!rdc_ty_equal(&fn, &alt));
    alt.as.fn.params = other;
    alt.as.fn.count = 1;
    assert(!rdc_ty_equal(&fn, &alt));
    alt.as.fn.count = 2;
    alt.as.fn.ret = &result;
    assert(!rdc_ty_equal(&fn, &alt));
    assert(!rdc_ty_equal(&map, &(RdcTy){RDC_TY_MAP, .as.map = {&num, &list}}));
    assert(!rdc_ty_equal(&map, &(RdcTy){RDC_TY_MAP, .as.map = {&key, &num}}));
}

static void check_names(void) {
    const char bytes[] = {'A', 0, 'B'};
    const RdcTy a = {RDC_TY_ENUM, .as.name = {bytes, sizeof bytes}};
    EXPECT(&a, "A\0B");
    assert(rdc_ty_equal(&a, &(RdcTy){RDC_TY_ENUM, .as.name = {"A\0B", 3}}));
    assert(!rdc_ty_equal(&a, &(RdcTy){RDC_TY_ENUM, .as.name = {"A\0C", 3}}));
    assert(!rdc_ty_equal(&a, &(RdcTy){RDC_TY_ENUM, .as.name = {"A", 1}}));
    EXPECT((&(RdcTy){RDC_TY_STRUCT, .as.name = {NULL, 0}}), "");
}

static void check_invalid(void) {
    const RdcTy num = {.kind = RDC_TY_I64};
    const RdcTy invalid[] = {
        {.kind = (RdcTyKind)99},
        {RDC_TY_RESULT, .as.inner = NULL},
        {RDC_TY_HANDLE, .as.inner = NULL},
        {RDC_TY_MAP, .as.map = {&num, NULL}},
        {RDC_TY_STRUCT, .as.name = {NULL, 1}},
        {RDC_TY_FN, .as.fn = {NULL, 1, &num}},
        {RDC_TY_FN, .as.fn = {&num, SIZE_MAX, &num}},
        {RDC_TY_FN, .as.fn = {NULL, 0, NULL}}
    };
    for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
        assert(rdc_ty_display(&invalid[i], NULL, 0) == SIZE_MAX);
        assert(!rdc_ty_equal(&invalid[i], &invalid[i]));
    }
    assert(!rdc_ty_equal(NULL, NULL));
    assert(rdc_ty_display(NULL, NULL, 0) == SIZE_MAX);
    assert(rdc_ty_display(&num, NULL, 4) == SIZE_MAX);
    const RdcTy huge = {RDC_TY_STRUCT, .as.name = {"x", SIZE_MAX - 1}};
    const RdcTy overflow = {RDC_TY_RESULT, .as.inner = &huge};
    assert(rdc_ty_display(&overflow, NULL, 0) == SIZE_MAX);
}

int main(void) {
    check_variants();
    check_nested();
    check_names();
    check_invalid();
    return 0;
}
