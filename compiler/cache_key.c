#include "cache_key.h"

#include "internal/sha256.h"

/* c1 format: seven literal prefix bytes, build fields in declaration order,
 * then program fields for binaries. Byte lengths and argument counts are
 * unsigned big-endian 64-bit integers. HTTP is a single byte, 0 or 1. */
static bool number(Sha256 *s, uint64_t n) {
    unsigned char bytes[8];
    big_endian(bytes, n);
    return update(s, bytes, sizeof bytes);
}

static bool field(Sha256 *s, RdcCacheBytes b) {
    return number(s, b.len) && update(s, b.data, b.len);
}

static bool flags(Sha256 *s, RdcCacheFlags args) {
    if ((!args.items && args.count) || args.count > SIZE_MAX / sizeof *args.items ||
        !number(s, args.count)) return false;
    for (size_t i = 0; i < args.count; ++i) {
        if (!field(s, args.items[i])) return false;
    }
    return true;
}

bool rdc_cache_key(const RdcCacheBuild *b, const RdcCacheProgram *p, RdcCacheKey *out) {
    if (!out) return false;
    out->text[0] = '\0';
    const char *prefix = p ? "c1-bin-" : "c1-obj-";
    Sha256 s = initial;
    if (!b || !update(&s, prefix, 7) ||
        !field(&s, b->runtime_c) || !field(&s, b->runtime_h) ||
        !field(&s, b->version) || !field(&s, b->cc) ||
        !field(&s, b->cc_stdout) || !field(&s, b->cc_stderr) ||
        !update(&s, (unsigned char[]){b->http}, 1) || !flags(&s, b->runtime_flags))
        return false;
    if (p && (!field(&s, p->source) || !field(&s, p->emitted_c) ||
              !field(&s, p->extra) || !flags(&s, p->link_flags)))
        return false;
    memcpy(out->text, prefix, 7);
    finish(&s, out->text + 7);
    return true;
}
