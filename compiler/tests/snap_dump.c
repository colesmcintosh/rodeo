/* Length-prefixed text, numeric tags and exact float bits for the Rust oracle. */
#include "../snap.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static void text(RdcText s) {
    printf("%zu:", s.len);
    if (s.len) fwrite(s.data, 1, s.len, stdout);
}

static void value(const RdcSnapVal *v);

static void fields(const RdcSnapField *items, size_t count) {
    printf("%zu ", count);
    for (size_t i = 0; i < count; i++) {
        text(items[i].name);
        value(&items[i].value);
    }
}

static void value(const RdcSnapVal *v) {
    printf("%d ", (int)v->kind);
    switch (v->kind) {
        case RDC_SNAP_VOID: case RDC_SNAP_OTHER: break;
        case RDC_SNAP_I64: case RDC_SNAP_DUR:
            printf("%" PRId64 " ", v->as.integer);
            break;
        case RDC_SNAP_F64: {
            uint64_t bits;
            memcpy(&bits, &v->as.floating, sizeof bits);
            printf("%016" PRIx64 " ", bits);
            break;
        }
        case RDC_SNAP_BOOL: printf("%d ", v->as.boolean); break;
        case RDC_SNAP_STR: text(v->as.str); break;
        case RDC_SNAP_LIST:
            printf("%zu ", v->as.list.count);
            for (size_t i = 0; i < v->as.list.count; i++) value(&v->as.list.items[i]);
            break;
        case RDC_SNAP_MAP:
            printf("%zu ", v->as.map.count);
            for (size_t i = 0; i < v->as.map.count; i++) {
                const RdcSnapEntry *e = &v->as.map.entries[i];
                if (e->key.is_str) {
                    putchar('s');
                    text(e->key.as.str);
                } else printf("i%" PRId64 " ", e->key.as.integer);
                value(&e->value);
            }
            break;
        case RDC_SNAP_STRUCT: case RDC_SNAP_ENUM:
            text(v->as.record.name);
            fields(v->as.record.fields, v->as.record.count);
            break;
        case RDC_SNAP_OK: case RDC_SNAP_ERR: value(v->as.inner); break;
    }
}

int main(void) {
    static unsigned char data[65536];
    size_t len = fread(data, 1, sizeof data, stdin);
    if (getchar() != EOF || ferror(stdin)) return 2;
    RdcSnapshot s;
    const char *error = rdc_read_snapshot(data, len, &s);
    if (error) {
        fputs(error, stdout);
        return 1;
    }
    fields(s.bindings, s.count);
    rdc_snapshot_free(&s);
    return 0;
}
