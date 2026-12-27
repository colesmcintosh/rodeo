#ifndef RODEO_SESSION_BUFFER_H
#define RODEO_SESSION_BUFFER_H

#include <stdint.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>

typedef struct {
    char *data;
    size_t len, cap;
} Buffer;

static bool reserve(Buffer *b, size_t len) {
    if (len >= SIZE_MAX - b->len) return false;
    size_t need = b->len + len + 1;
    if (b->data && need <= b->cap) return true;
    size_t cap = b->cap ? b->cap : 128;
    while (cap < need) {
        if (cap > PTRDIFF_MAX / 2) return false;
        cap *= 2;
    }
    char *p = realloc(b->data, cap);
    if (!p) return false;
    b->data = p;
    b->cap = cap;
    return true;
}

static bool append(Buffer *b, const char *text, size_t len) {
    if (!reserve(b, len)) return false;
    if (len) memcpy(b->data + b->len, text, len);
    b->len += len;
    return true;
}

#define PUT(b, str) append(b, str, sizeof(str) - 1)

static char *finish(Buffer *b, size_t *len, bool ok) {
    if (!ok || !reserve(b, 0)) {
        free(b->data);
        *len = 0;
        return NULL;
    }
    b->data[b->len] = 0;
    *len = b->len;
    return b->data;
}

#endif
