#include "../snap.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#define ONE "RDSN\1\0\0\0\1\0\0\0x"
#define BAD(bytes, error) invalid((const unsigned char *)(bytes), sizeof(bytes) - 1, error)

#ifdef FAIL_ALLOC
static size_t allocations;
void *fail_alloc(size_t n) {
    (void)n;
    allocations++;
    return NULL;
}
#endif

static void invalid(const unsigned char *data, size_t len, const char *expected) {
    RdcSnapshot s;
    const char *error = rdc_read_snapshot(data, len, &s);
    assert(error && strcmp(error, expected) == 0);
    assert(!s.count && !s.storage && !s.bindings);
    rdc_snapshot_free(&s);
}

int main(void) {
    RdcSnapshot s;
    invalid(NULL, 0, "truncated snapshot");
    BAD("XYZ", "truncated snapshot");
    BAD("XYZW", "bad snapshot magic");
    BAD("RDSN\xff\xff\xff\xff", "truncated snapshot");
    BAD(ONE "\4\xff\xff\xff\xff", "truncated snapshot");
    BAD(ONE "\6\xff\xff\xff\xff\4\1\0\0\0\xff", "snapshot string is not UTF-8");
    BAD(ONE "\4\2\0\0\0\xff", "truncated snapshot");
    BAD(ONE "\4\3\0\0\0\xed\xa0\x80", "snapshot string is not UTF-8");
    BAD(ONE "\4\4\0\0\0\xf4\x90\x80\x80", "snapshot string is not UTF-8");
    BAD(ONE "\7\1\0\0\0\2\2\0\0\0\xc0\x80", "snapshot string is not UTF-8");
    BAD(ONE "\x0b\1\0\0\0\x80", "snapshot string is not UTF-8");

    unsigned char data[] = ONE "\6\7\0\0\0"
        "\1\0\0\0\0\0\0\0\x80"
        "\2\1\0\0\0\0\0\xf8\x7f"
        "\3\xff"
        "\4\5\0\0\0\0\xf4\x8f\xbf\xbf"
        "\x0c\xff"
        "\x0b\5\0\0\0Error\0\0\0\0";
    for (size_t n = 0; n < sizeof data - 1; n++) invalid(data, n, "truncated snapshot");

    unsigned char deep[sizeof ONE + RDC_SNAP_MAX_DEPTH];
    memcpy(deep, ONE, sizeof ONE - 1);
    memset(deep + sizeof ONE - 1, 10, RDC_SNAP_MAX_DEPTH);
    deep[sizeof deep - 1] = 0;
    invalid(deep, sizeof deep, "snapshot nesting limit exceeded");

    const unsigned char empty[] = "RDSN\0\0\0\0ignored\xff";
    assert(!rdc_read_snapshot(empty, sizeof empty, &s) && !s.count);
    rdc_snapshot_free(&s);
#ifdef FAIL_ALLOC
    assert(!allocations);
    invalid(data, sizeof data, "out of memory");
    assert(allocations == 1);
#else
    deep[sizeof deep - 2] = 0;
    assert(!rdc_read_snapshot(deep, sizeof deep, &s));
    rdc_snapshot_free(&s);
    assert(!rdc_read_snapshot(data, sizeof data, &s));
    memset(data, 0, sizeof data);
    assert(s.count == 1 && s.bindings[0].name.len == 1 && *s.bindings[0].name.data == 'x');
    const RdcSnapVal *list = &s.bindings[0].value;
    assert(list->kind == RDC_SNAP_LIST && list->as.list.count == 7);
    const RdcSnapVal *v = list->as.list.items;
    assert(v[0].kind == RDC_SNAP_I64 && v[0].as.integer == INT64_MIN);
    uint64_t bits;
    memcpy(&bits, &v[1].as.floating, sizeof bits);
    assert(v[1].kind == RDC_SNAP_F64 && bits == UINT64_C(0x7ff8000000000001));
    assert(v[2].kind == RDC_SNAP_BOOL && v[2].as.boolean);
    assert(v[3].kind == RDC_SNAP_STR && v[3].as.str.len == 5);
    assert(!memcmp(v[3].as.str.data, "\0\xf4\x8f\xbf\xbf", 5));
    assert(v[4].kind == RDC_SNAP_VOID && v[5].kind == RDC_SNAP_OTHER);
    assert(v[6].kind == RDC_SNAP_ERR && v[6].as.inner->kind == RDC_SNAP_STRUCT);
    assert(!memcmp(v[6].as.inner->as.record.name.data, "Error", 5));
    rdc_snapshot_free(&s);
    assert(!s.bindings && !s.count && !s.storage);
    rdc_snapshot_free(&s);

    /* A wide list exercises the full u32 length without recursive siblings. */
    static const unsigned char wide[sizeof ONE - 1 + 5 + 65536] = ONE "\6\0\0\1\0";
    assert(!rdc_read_snapshot(wide, sizeof wide, &s));
    assert(s.bindings[0].value.as.list.count == 65536);
    assert(s.bindings[0].value.as.list.items[65535].kind == RDC_SNAP_VOID);
    rdc_snapshot_free(&s);
#endif
}
