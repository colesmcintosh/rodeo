/* Compile the formatter separately with realloc redirected to this test. */
#include "../fmt.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

static size_t calls, fail_at;

void *rdc_test_realloc(void *old, size_t size) {
    return ++calls == fail_at ? NULL : realloc(old, size);
}

static void check(const char *src) {
    RdcFormatted out;
    calls = fail_at = 0;
    assert(rdc_format_source(src, strlen(src), &out) == RDC_FMT_OK);
    assert(out.data && out.len && calls);
    size_t allocations = calls;
    rdc_formatted_free(&out);

    for (fail_at = 1; fail_at <= allocations; fail_at++) {
        calls = 0;
        assert(rdc_format_source(src, strlen(src), &out) == RDC_FMT_NO_MEMORY);
        assert(!out.data && !out.len);
        rdc_formatted_free(&out);
    }
}

int main(void) {
    check("");
    check("enum E { Ok(value: T) } fn f() -> T {return g(x: 1.5)?}");
    static char src[32768];
    strcpy(src, "fn f() -> f64 {return ");
    memset(src + strlen(src), '9', 512);
    strcat(src, ".0}");
    check(src);
    strcpy(src, "fn f() -> void { match x { Pair(v: i64) => f(v");
    for (int i = 0; i < 2048; i++) strcat(src, ".key?");
    strcat(src, "), _ => {print(\"");
    for (int i = 0; i < 2048; i++) strcat(src, "\\t🐴");
    strcat(src, "\")} } }");
    check(src);
}
