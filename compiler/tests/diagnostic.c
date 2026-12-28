/* Run from the repo root. stdout is binary, including embedded NUL.
 * mkdir -p target/c11
 * cc -std=c11 -Wall -Wextra -Wpedantic -Werror compiler/diagnostic.c compiler/tests/diagnostic.c -o target/c11/diag
 * target/c11/diag > target/c11/c.out
 * rustc --edition=2021 compiler/tests/diagnostic.rs -o target/c11/reference
 * target/c11/reference > target/c11/rust.out
 * cmp target/c11/c.out target/c11/rust.out
 */
#include "../diagnostic.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEXT(s) ((RdcText){(s), sizeof(s) - 1})
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static void check(RdcRendered result, RdcText want) {
    assert(result.len == want.len);
    assert(result.data[result.len] == '\0');
    assert(memcmp(result.data, want.data, want.len) == 0);
    free(result.data);
}

static void invalid(void) {
    RdcText bad[] = {
        TEXT("\x80"), TEXT("\xc0\x80"), TEXT("\xc2"), TEXT("\xe0\x9f\x80"),
        TEXT("\xed\xa0\x80"), TEXT("\xf0\x8f\x80\x80"), TEXT("\xf4\x90\x80\x80"),
        TEXT("\xf5\x80\x80\x80"), TEXT("\xe1\x80"), TEXT("\xf0\x90\x80!"),
    };
    RdcRendered r;
    RdcDiagnostic ds[2] = {0};
    for (size_t i = 0; i < COUNT(bad); ++i) {
        ds[1].expected = bad[i]; /* Duplicate with an unprinted field. */
        assert(rdc_render_human(ds, 2, &r) == RDC_DIAG_INVALID_UTF8);
        assert(!r.data && !r.len);
        assert(rdc_render_json(bad[i], NULL, 0, &r) == RDC_DIAG_INVALID_UTF8);
        assert(!r.data && !r.len);
    }
    ds[0].code.len = 1;
    assert(rdc_render_human(ds, 1, &r) == RDC_DIAG_INVALID_ARGUMENT);
    assert(rdc_render_human(NULL, 1, &r) == RDC_DIAG_INVALID_ARGUMENT);
    assert(rdc_render_human(NULL, 0, NULL) == RDC_DIAG_INVALID_ARGUMENT);
    assert(rdc_render_human(ds, SIZE_MAX, &r) == RDC_DIAG_NO_MEMORY);
    assert(!r.data && !r.len);
}

static void keys(void) {
    RdcDiagnostic ds[11] = {0};
    ds[0].code = ds[0].message = ds[0].fix = TEXT("a\0b");
    for (size_t i = 1; i < COUNT(ds); ++i) ds[i] = ds[0];
    ds[1].span.start.offset++;
    ds[2].span.start.line++;
    ds[3].span.start.column++;
    ds[4].span.end.offset++;
    ds[5].span.end.line++;
    ds[6].span.end.column++;
    ds[7].code = TEXT("a\0c");
    ds[8].message = TEXT("a\0c");
    ds[9].fix = TEXT("a\0c");
    char copy[] = {'a', 0, 'b'};
    ds[10].code = (RdcText){copy, sizeof copy};
    ds[10].file = ds[10].expected = ds[10].actual = TEXT("ignored");
    RdcDiagnostics unique;
    assert(rdc_dedupe(ds, COUNT(ds), &unique) == RDC_DIAG_OK);
    assert(unique.count == 10 && !unique.items[0].file.data);
    assert(unique.items[4].span.end.offset == 1);
    free(unique.items);
}

static void out_of_order(void) {
    /* A later pass can revisit both an old offset and the current maximum.
     * Distinct messages at the same position must remain in first-seen order. */
    const size_t offsets[] = {0, 7, 7, 2, 7, 2, 0, SIZE_MAX, 7, SIZE_MAX};
    RdcDiagnostic ds[COUNT(offsets)] = {0};
    for (size_t i = 0; i < COUNT(ds); ++i) {
        ds[i].span.start.offset = ds[i].span.end.offset = offsets[i];
        ds[i].file = TEXT("later");
    }
    ds[1].file = TEXT("first");
    ds[2].message = ds[8].message = TEXT("other");
    RdcDiagnostics unique;
    assert(rdc_dedupe(ds, COUNT(ds), &unique) == RDC_DIAG_OK);
    assert(unique.count == 5);
    assert(unique.items[0].span.start.offset == 0);
    assert(unique.items[1].file.data == ds[1].file.data);
    assert(unique.items[2].message.data == ds[2].message.data);
    assert(unique.items[3].span.start.offset == 2);
    assert(unique.items[4].span.start.offset == SIZE_MAX);
    free(unique.items);
}

static void emit(RdcRendered r) {
    assert(r.data && !r.data[r.len]);
    if (fwrite(r.data, 1, r.len, stdout) != r.len) exit(1);
    free(r.data);
}

static void compare(const RdcDiagnostic *ds, size_t n) {
    RdcRendered r;
    assert(rdc_render_human(ds, n, &r) == RDC_DIAG_OK);
    emit(r);
    assert(rdc_render_json(TEXT("root\0\""), ds, n, &r) == RDC_DIAG_OK);
    emit(r);
}

int main(void) {
    invalid();
    keys();
    out_of_order();
    RdcRendered r;
    assert(rdc_render_human(NULL, 0, &r) == RDC_DIAG_OK);
    check(r, TEXT(""));
    assert(rdc_render_json(TEXT(""), NULL, 0, &r) == RDC_DIAG_OK);
    check(r, TEXT("{\n  \"ok\": true,\n  \"file\": \"\",\n  \"diagnostics\": []\n}\n"));
    compare(NULL, 0);

    char controls[97];
    size_t n = 0;
    for (int i = 0; i < 32; ++i) controls[n++] = (char)i;
    controls[n++] = 127;
    for (int i = 128; i <= 159; ++i) {
        controls[n++] = (char)0xc2;
        controls[n++] = (char)i;
    }
    assert(n == sizeof controls);
    RdcDiagnostic first = {
        .code = TEXT("E\0\""), .file = TEXT("f\n\\"),
        .span = {{8, 12, 3}, {10, 13, 4}},
        .message = {controls, n}, .expected = TEXT(""), .actual = TEXT("x\0y"),
        .fix = TEXT("\"\\/\xc2\xa0\xe2\x80\xa8\xf0\x9f\x90\x8e\xf4\x8f\xbf\xbf")
    };
    RdcDiagnostic ds[] = {first, first, first, first, first};
    ds[1].span.start.offset++;
    ds[1].expected = (RdcText){0};
    ds[2].file = ds[2].expected = ds[2].actual = TEXT("ignored");
    ds[3].span.end.offset++;
    ds[3].actual = (RdcText){0};
    ds[4].message = ds[4].expected = ds[4].actual = (RdcText){0};
    compare(ds, COUNT(ds));
    return fflush(stdout) == 0 ? 0 : 1;
}
