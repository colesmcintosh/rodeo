/* Redirect allocations in diagnostic.c only. */
#include "../diagnostic.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

static size_t calls, fail_at;

void *test_malloc(size_t size) {
    return ++calls == fail_at ? NULL : malloc(size);
}

void *test_realloc(void *old, size_t size) {
    return ++calls == fail_at ? NULL : realloc(old, size);
}

static RdcDiagStatus render(int json, RdcRendered *out) {
    static const char controls[1024] = {0};
    RdcText file = {"test", 4};
    RdcDiagnostic d = {.file = file, .message = {controls, sizeof controls}};
    return json ? rdc_render_json(file, &d, 1, out) : rdc_render_human(&d, 1, out);
}

static void check(int json) {
    RdcRendered expected;
    calls = fail_at = 0;
    assert(render(json, &expected) == RDC_DIAG_OK);
    size_t allocations = calls;
    assert(allocations > 2); /* Deduplication, initial buffer and growth. */

    for (size_t i = 1; i <= allocations; ++i) {
        RdcRendered out = {expected.data, expected.len};
        calls = 0;
        fail_at = i;
        assert(render(json, &out) == RDC_DIAG_NO_MEMORY);
        assert(!out.data && !out.len);

        fail_at = 0;
        assert(render(json, &out) == RDC_DIAG_OK);
        assert(out.len == expected.len && !memcmp(out.data, expected.data, out.len + 1));
        free(out.data);
    }
    free(expected.data);
}

int main(void) {
    check(0);
    check(1);
}
