#include "snap.h"

#include <float.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(SIZE_MAX >= UINT32_MAX, "snapshots require at least 32-bit size_t");
_Static_assert(sizeof(double) == 8 && FLT_RADIX == 2 && DBL_MANT_DIG == 53 &&
               DBL_MAX_EXP == 1024, "snapshots require binary64 doubles");

typedef struct {
    const unsigned char *next;
    size_t left;
    const char *error;
    unsigned char *storage;
    size_t used, capacity;
} Cursor;

static const unsigned char *take(Cursor *c, size_t n) {
    if (c->error) return NULL;
    if (n > c->left) {
        c->error = "truncated snapshot";
        return NULL;
    }
    const unsigned char *p = c->next;
    c->next += n;
    c->left -= n;
    return p;
}

static unsigned byte(Cursor *c) {
    const unsigned char *p = take(c, 1);
    return p ? *p : 0;
}

static uint32_t count(Cursor *c) {
    const unsigned char *p = take(c, 4);
    if (!p) return 0;
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void number(Cursor *c, void *out) {
    const unsigned char *p = take(c, 8);
    if (!p) return;
    uint64_t bits = 0;
    for (unsigned i = 0; i < 8; i++) bits |= (uint64_t)p[i] << (8 * i);
    memcpy(out, &bits, sizeof bits);
}

/* The first pass measures only. Defer size errors until validation finishes
 * so a bogus count cannot mask an earlier wire error or trigger allocation.
 * The second pass repeats the identical layout on the same immutable input. */
static void *reserve(Cursor *c, size_t n, size_t size, size_t alignment) {
    if (!n || c->error) return NULL;
    size_t pad = (alignment - c->used % alignment) % alignment;
    if (pad > SIZE_MAX - c->used || n > (SIZE_MAX - c->used - pad) / size) {
        if (c->storage) c->error = "snapshot changed during decoding";
        c->used = SIZE_MAX;
        return NULL;
    }
    size_t start = c->used + pad;
    c->used = start + n * size;
    if (!c->storage) return NULL;
    if (c->used > c->capacity) {
        c->error = "snapshot changed during decoding";
        return NULL;
    }
    return c->storage + start;
}

#define ARRAY(c, n, type) reserve(c, n, sizeof(type), _Alignof(type))

static bool utf8(const unsigned char *p, size_t len) {
    for (size_t i = 0; i < len;) {
        unsigned lead = p[i++];
        if (lead < 0x80) continue;
        if (lead < 0xc2 || lead > 0xf4) return false;
        size_t more = lead < 0xe0 ? 1u : lead < 0xf0 ? 2u : 3u;
        if (more > len - i) return false;
        if ((lead == 0xe0 && p[i] < 0xa0) || (lead == 0xed && p[i] >= 0xa0) ||
            (lead == 0xf0 && p[i] < 0x90) || (lead == 0xf4 && p[i] >= 0x90)) return false;
        while (more--) if ((p[i++] & 0xc0) != 0x80) return false;
    }
    return true;
}

static RdcText string(Cursor *c) {
    size_t n = count(c);
    const unsigned char *p = take(c, n);
    if (!p) return (RdcText){0};
    if (!utf8(p, n)) {
        c->error = "snapshot string is not UTF-8";
        return (RdcText){0};
    }
    char *copy = ARRAY(c, n, char);
    if (copy) memcpy(copy, p, n);
    return (RdcText){copy, n};
}

static void value(Cursor *c, unsigned depth, RdcSnapVal *out);

static RdcSnapField *fields(Cursor *c, unsigned depth, size_t n) {
    RdcSnapField *items = ARRAY(c, n, RdcSnapField);
    for (size_t i = 0; i < n && !c->error; i++) {
        RdcText name = string(c);
        if (items) items[i].name = name;
        value(c, depth, items ? &items[i].value : NULL);
    }
    return items;
}

static void record(Cursor *c, unsigned depth, RdcSnapVal *out) {
    RdcText name = string(c);
    size_t n = count(c);
    RdcSnapField *items = fields(c, depth + 1, n);
    if (out) {
        out->as.record.name = name;
        out->as.record.count = n;
        out->as.record.fields = items;
    }
}

static void value(Cursor *c, unsigned depth, RdcSnapVal *out) {
    unsigned tag = byte(c);
    if (c->error) return;
    if (depth > RDC_SNAP_MAX_DEPTH) {
        c->error = "snapshot nesting limit exceeded";
        return;
    }
    RdcSnapVal scratch;
    if (!out) out = &scratch;
    /* Wire tags 0 through 11 follow RdTag in rodeo_rt.h. */
    out->kind = tag <= 11 ? (RdcSnapKind)tag : tag == 12 ? RDC_SNAP_VOID : RDC_SNAP_OTHER;
    switch (out->kind) {
        case RDC_SNAP_VOID:
        case RDC_SNAP_OTHER:
            break;
        case RDC_SNAP_I64:
        case RDC_SNAP_DUR:
            number(c, &out->as.integer);
            break;
        case RDC_SNAP_F64:
            number(c, &out->as.floating);
            break;
        case RDC_SNAP_BOOL:
            out->as.boolean = byte(c) != 0;
            break;
        case RDC_SNAP_STR:
            out->as.str = string(c);
            break;
        case RDC_SNAP_LIST: {
            size_t n = count(c);
            RdcSnapVal *items = ARRAY(c, n, RdcSnapVal);
            out->as.list.items = items;
            out->as.list.count = n;
            for (size_t i = 0; i < n && !c->error; i++)
                value(c, depth + 1, items ? &items[i] : NULL);
            break;
        }
        case RDC_SNAP_MAP: {
            size_t n = count(c);
            RdcSnapEntry *entries = ARRAY(c, n, RdcSnapEntry);
            out->as.map.entries = entries;
            out->as.map.count = n;
            for (size_t i = 0; i < n && !c->error; i++) {
                RdcSnapKey key = {0};
                key.is_str = byte(c) != 0;
                if (key.is_str) key.as.str = string(c);
                else number(c, &key.as.integer);
                if (entries) entries[i].key = key;
                value(c, depth + 1, entries ? &entries[i].value : NULL);
            }
            break;
        }
        case RDC_SNAP_STRUCT:
        case RDC_SNAP_ENUM:
            record(c, depth, out);
            break;
        case RDC_SNAP_OK:
        case RDC_SNAP_ERR: {
            RdcSnapVal *inner = ARRAY(c, 1, RdcSnapVal);
            out->as.inner = inner;
            if (out->kind == RDC_SNAP_OK) {
                value(c, depth + 1, inner);
            } else {
                /* Err encodes the struct body without a second tag. */
                if (inner) inner->kind = RDC_SNAP_STRUCT;
                record(c, depth, inner);
            }
            break;
        }
    }
}

const char *rdc_read_snapshot(const unsigned char *bytes, size_t len, RdcSnapshot *out) {
    if (!out) return "invalid snapshot argument";
    *out = (RdcSnapshot){0};
    if (!bytes && len) return "invalid snapshot argument";
    Cursor c = {.next = bytes, .left = len};
    const unsigned char *magic = take(&c, 4);
    if (!magic) return c.error;
    if (memcmp(magic, "RDSN", 4)) return "bad snapshot magic";
    size_t n = count(&c);
    if (!n) return c.error;
    Cursor measure = c;
    fields(&measure, 1, n);
    if (measure.error) return measure.error;
    if (measure.used == SIZE_MAX) return "out of memory";
    c.capacity = measure.used;
    c.storage = malloc(c.capacity);
    if (!c.storage) return "out of memory";
    RdcSnapField *bindings = fields(&c, 1, n);
    if (c.error) {
        free(c.storage);
        return c.error;
    }
    *out = (RdcSnapshot){bindings, n, c.storage};
    return NULL; /* The reference ignores trailing bytes. */
}

void rdc_snapshot_free(RdcSnapshot *snapshot) {
    if (!snapshot) return;
    free(snapshot->storage);
    *snapshot = (RdcSnapshot){0};
}
