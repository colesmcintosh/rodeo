#include "diagnostic.h"

#include <limits.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/* Validate even fields that human output or deduplication would omit. */
static RdcDiagStatus validate(RdcText text) {
    if (!text.data && text.len) return RDC_DIAG_INVALID_ARGUMENT;
    const unsigned char *p = (const unsigned char *)text.data;
    size_t left = text.len;
    while (left) {
        unsigned c = *p++;
        --left;
        if (c < 0x80) continue;
        if (c < 0xc2 || c > 0xf4) return RDC_DIAG_INVALID_UTF8;
        size_t n = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        if (left < n || (c == 0xe0 && *p < 0xa0) || (c == 0xed && *p >= 0xa0) ||
            (c == 0xf0 && *p < 0x90) || (c == 0xf4 && *p >= 0x90))
            return RDC_DIAG_INVALID_UTF8;
        left -= n;
        while (n--) {
            if ((*p++ & 0xc0) != 0x80) return RDC_DIAG_INVALID_UTF8;
        }
    }
    return RDC_DIAG_OK;
}

static bool same_text(RdcText a, RdcText b) {
    return a.len == b.len && (!a.len || memcmp(a.data, b.data, a.len) == 0);
}

static bool same_position(RdcPosition a, RdcPosition b) {
    return a.offset == b.offset && a.line == b.line && a.column == b.column;
}

static bool duplicate(const RdcDiagnostic *a, const RdcDiagnostic *b) {
    return same_position(a->span.start, b->span.start) &&
           same_position(a->span.end, b->span.end) &&
           same_text(a->code, b->code) &&
           same_text(a->message, b->message) && same_text(a->fix, b->fix);
}

RdcDiagStatus rdc_dedupe(const RdcDiagnostic *items, size_t count, RdcDiagnostics *out) {
    if (!out) return RDC_DIAG_INVALID_ARGUMENT;
    *out = (RdcDiagnostics){0};
    if (!count) return RDC_DIAG_OK;
    if (!items) return RDC_DIAG_INVALID_ARGUMENT;
    if (count > SIZE_MAX / sizeof *items) return RDC_DIAG_NO_MEMORY;
    RdcDiagnostic *unique = malloc(count * sizeof *items);
    if (!unique) return RDC_DIAG_NO_MEMORY;
    size_t used = 0, max_start = 0, first_max = 0;
    for (size_t i = 0; i < count; ++i) {
        const RdcDiagnostic *d = &items[i];
        RdcText fields[] = {d->code, d->file, d->message, d->expected, d->actual, d->fix};
        for (size_t j = 0; j < sizeof fields / sizeof fields[0]; ++j) {
            RdcDiagStatus status = validate(fields[j]);
            if (status != RDC_DIAG_OK) {
                free(unique);
                return status;
            }
        }
        /* A new maximum start offset cannot match an earlier span. For
         * ties, search from its first occurrence. Diagnostics can arrive
         * out of order across phases, so earlier offsets need a full scan. */
        size_t start = d->span.start.offset;
        if (start > max_start) {
            max_start = start;
            first_max = used;
        }
        size_t j = start == max_start ? first_max : 0;
        while (j < used && !duplicate(&unique[j], d)) ++j;
        if (j == used) unique[used++] = *d;
    }
    *out = (RdcDiagnostics){unique, used};
    return RDC_DIAG_OK;
}

typedef struct {
    char *data;
    size_t len, capacity;
    bool failed;
} Buffer;

static void append(Buffer *b, RdcText s) {
    if (b->failed) return;
    if (s.len > SIZE_MAX - b->len - 1) {
        b->failed = true;
        return;
    }
    size_t need = b->len + s.len + 1;
    if (need > b->capacity) {
        size_t cap = b->capacity ? b->capacity : 128;
        while (cap < need) cap = cap > SIZE_MAX / 2 ? need : cap * 2;
        char *p = realloc(b->data, cap);
        if (!p) {
            b->failed = true;
            return;
        }
        b->data = p;
        b->capacity = cap;
    }
    if (s.len) memcpy(b->data + b->len, s.data, s.len);
    b->len += s.len;
    b->data[b->len] = '\0';
}

static void literal(Buffer *b, const char *s) {
    append(b, (RdcText){s, strlen(s)});
}

static void number(Buffer *b, size_t value) {
    char digits[sizeof value * CHAR_BIT];
    size_t i = sizeof digits;
    do {
        digits[--i] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    append(b, (RdcText){digits + i, sizeof digits - i});
}

static void json_string(Buffer *b, RdcText s) {
    static const char hex[] = "0123456789abcdef";
    literal(b, "\"");
    size_t start = 0;
    for (size_t i = 0; i < s.len; ++i) {
        unsigned c = (unsigned char)s.data[i];
        /* In valid UTF-8 the only non-ASCII controls are C2 80..9F. */
        bool c1 = c == 0xc2 && (unsigned char)s.data[i + 1] <= 0x9f;
        if (!c1 && c >= 0x20 && c != 0x7f && c != '"' && c != '\\') continue;
        append(b, (RdcText){s.data + start, i - start});
        if (c1) c = (unsigned char)s.data[++i];
        switch (c) {
        case '"': literal(b, "\\\""); break;
        case '\\': literal(b, "\\\\"); break;
        case '\n': literal(b, "\\n"); break;
        case '\r': literal(b, "\\r"); break;
        case '\t': literal(b, "\\t"); break;
        default: {
            char escape[] = {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 15]};
            append(b, (RdcText){escape, sizeof escape});
        }
        }
        start = i + 1;
    }
    if (start < s.len) append(b, (RdcText){s.data + start, s.len - start});
    literal(b, "\"");
}

static void human(Buffer *b, const RdcDiagnostic *d) {
    literal(b, "error[");
    append(b, d->code);
    literal(b, "]: ");
    append(b, d->message);
    literal(b, "\n  --> ");
    append(b, d->file);
    literal(b, ":");
    number(b, d->span.start.line);
    literal(b, ":");
    number(b, d->span.start.column);
    if (d->expected.data && d->actual.data) {
        literal(b, "\n  expected ");
        append(b, d->expected);
        literal(b, ", got ");
        append(b, d->actual);
    }
    literal(b, "\n  fix: ");
    append(b, d->fix);
    literal(b, "\n");
}

static void json(Buffer *b, const RdcDiagnostic *d) {
    literal(b, "\n    {\n      \"code\": ");
    json_string(b, d->code);
    literal(b, ",\n      \"severity\": \"error\",\n      \"span\": { \"file\": ");
    json_string(b, d->file);
    literal(b, ", \"start_line\": ");
    number(b, d->span.start.line);
    literal(b, ", \"start_col\": ");
    number(b, d->span.start.column);
    literal(b, ", \"end_line\": ");
    number(b, d->span.end.line);
    literal(b, ", \"end_col\": ");
    number(b, d->span.end.column);
    literal(b, " },\n      \"message\": ");
    json_string(b, d->message);
    literal(b, ",\n      \"expected\": ");
    if (d->expected.data) json_string(b, d->expected);
    else literal(b, "null");
    literal(b, ",\n      \"actual\": ");
    if (d->actual.data) json_string(b, d->actual);
    else literal(b, "null");
    literal(b, ",\n      \"fix\": ");
    json_string(b, d->fix);
    literal(b, "\n    }");
}

static RdcDiagStatus render(const RdcText *file, const RdcDiagnostic *items,
                            size_t count, RdcRendered *out) {
    if (!out) return RDC_DIAG_INVALID_ARGUMENT;
    *out = (RdcRendered){0};
    if (file) {
        RdcDiagStatus status = validate(*file);
        if (status != RDC_DIAG_OK) return status;
    }
    RdcDiagnostics ds;
    RdcDiagStatus status = rdc_dedupe(items, count, &ds);
    if (status != RDC_DIAG_OK) return status;
    Buffer b = {0};
    if (file) {
        literal(&b, "{\n  \"ok\": ");
        literal(&b, ds.count ? "false" : "true");
        literal(&b, ",\n  \"file\": ");
        json_string(&b, *file);
        literal(&b, ",\n  \"diagnostics\": [");
    }
    for (size_t i = 0; i < ds.count && !b.failed; ++i) {
        if (file) {
            if (i) literal(&b, ",");
            json(&b, &ds.items[i]);
        } else {
            human(&b, &ds.items[i]);
        }
    }
    free(ds.items);
    if (file) literal(&b, ds.count ? "\n  ]\n}\n" : "]\n}\n");
    else if (!ds.count) literal(&b, "");
    if (b.failed) {
        free(b.data);
        return RDC_DIAG_NO_MEMORY;
    }
    *out = (RdcRendered){b.data, b.len};
    return RDC_DIAG_OK;
}

RdcDiagStatus rdc_render_human(const RdcDiagnostic *items, size_t count, RdcRendered *out) {
    return render(NULL, items, count, out);
}

RdcDiagStatus rdc_render_json(RdcText file, const RdcDiagnostic *items, size_t count,
                              RdcRendered *out) {
    return render(&file, items, count, out);
}
