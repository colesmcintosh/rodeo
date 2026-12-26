/* From the repository root, with -std=c11 -Wall -Wextra -Wpedantic -Werror:
 * cc compiler/scopes.c compiler/tests/scopes.c -o test-scopes
 * For allocation failures, compile only scopes.c with -Drealloc=test_realloc
 * and link its object with this test compiled with -DRDC_TEST_ALLOC.
 * Oracle: crates/rodeo/src/check.rs at e7d86308cdbdfdaebd032302244830ae95ac5271.
 */
#include "../scopes.h"
#include <assert.h>
#include <stdlib.h>

static const RdcTy integer = {.kind = RDC_TY_I64};
static const RdcTy list = {RDC_TY_LIST, .as.inner = &integer};
static const RdcText x = {"x", 1}, y = {"y", 1};

static void expect(const RdcScopes *s, RdcText name, const RdcTy *ty, bool mutable) {
    const RdcBinding *binding = rdc_scopes_lookup(s, name);
    assert(binding && binding->ty == ty && binding->mutable == mutable);
}

static void check_blocks(void) {
    RdcScopes s = {0};
    assert(!rdc_scopes_lookup(&s, x));
    /* A parameter and the function body share the root. */
    assert(rdc_scopes_declare(&s, x, &integer, false) == RDC_DECLARE_OK);
    assert(!rdc_scopes_pop(&s));
    assert(rdc_scopes_declare(&s, x, &list, true) == RDC_DECLARE_DUPLICATE);
    expect(&s, x, &integer, false);

    assert(rdc_scopes_push(&s));
    assert(rdc_scopes_declare(&s, x, &list, true) == RDC_DECLARE_OK);
    assert(rdc_scopes_declare(&s, y, &integer, false) == RDC_DECLARE_OK);
    assert(rdc_scopes_declare(&s, x, &integer, false) == RDC_DECLARE_DUPLICATE);
    assert(rdc_scopes_push(&s));
    expect(&s, x, &list, true);
    assert(rdc_scopes_pop(&s));
    expect(&s, y, &integer, false);
    assert(rdc_scopes_pop(&s));
    expect(&s, x, &integer, false);
    assert(!rdc_scopes_lookup(&s, y));

    /* Sibling arms can reuse a payload name. */
    assert(rdc_scopes_push(&s));
    assert(rdc_scopes_declare(&s, y, &list, false) == RDC_DECLARE_OK);
    expect(&s, y, &list, false);
    rdc_scopes_free(&s);
    assert(!s.bindings && !s.depth && !s.capacity && !s.count);
    assert(!rdc_scopes_lookup(&s, x));
    assert(rdc_scopes_declare(&s, x, &list, true) == RDC_DECLARE_OK);
    rdc_scopes_free(&s);
    rdc_scopes_free(&s);
}

static void check_names(void) {
    RdcScopes s = {0};
    const char bytes[] = {'x', 0, 'a'};
    const RdcText full = {bytes, sizeof bytes}, empty = {NULL, 0};
    assert(rdc_scopes_declare(&s, full, &list, true) == RDC_DECLARE_OK);
    assert(rdc_scopes_declare(&s, x, &integer, false) == RDC_DECLARE_OK);
    assert(rdc_scopes_declare(&s, empty, &integer, true) == RDC_DECLARE_OK);
    expect(&s, (RdcText){"x\0a", 3}, &list, true);
    expect(&s, (RdcText){bytes, 1}, &integer, false);
    expect(&s, empty, &integer, true);
    assert(!rdc_scopes_lookup(&s, (RdcText){"x\0b", 3}));
    assert(!rdc_scopes_lookup(&s, (RdcText){"X", 1}));
    rdc_scopes_free(&s);
}

#ifdef RDC_TEST_ALLOC
static bool fail;
void *test_realloc(void *ptr, size_t size) {
    return fail ? NULL : realloc(ptr, size);
}
#endif

static void check_growth(void) {
    RdcScopes s = {.depth = SIZE_MAX};
    assert(!rdc_scopes_push(&s) && s.depth == SIZE_MAX);
    rdc_scopes_free(&s);
    for (size_t i = 0; i < 512; ++i) {
        assert(rdc_scopes_push(&s));
#ifdef RDC_TEST_ALLOC
        if (s.count == s.capacity) {
            fail = true;
            assert(rdc_scopes_declare(&s, x, &integer, false) == RDC_DECLARE_NO_MEMORY);
            assert(s.count == i && s.depth == i + 1);
            if (i) expect(&s, x, &list, (i - 1) % 2);
            else assert(!rdc_scopes_lookup(&s, x));
            fail = false;
        }
#endif
        assert(rdc_scopes_declare(&s, x, &list, i % 2) == RDC_DECLARE_OK);
    }
    for (size_t i = 512; i; --i) {
        expect(&s, x, &list, (i - 1) % 2);
        assert(rdc_scopes_pop(&s));
    }
    assert(!rdc_scopes_lookup(&s, x));
    rdc_scopes_free(&s);
}

int main(void) {
    check_blocks();
    check_names();
    check_growth();
    return 0;
}
