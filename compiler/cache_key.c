#include "cache_key.h"

#include <stdint.h>
#include <string.h>

/* Private streaming SHA-256 (FIPS 180-4, sections 5 and 6.2). Keep the
 * standalone compiler free of crypto library and subprocess dependencies. */
typedef struct {
    uint32_t h[8];
    uint64_t bytes;
    unsigned char block[64];
} Sha256;

static const Sha256 initial = {
    .h = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
          0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19}
};

static uint32_t rotate(uint32_t x, unsigned n) {
    return (x >> n) | (x << (32 - n));
}

static void compress(Sha256 *s) {
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
    };
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        const unsigned char *p = s->block + 4 * i;
        w[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    }
    for (int i = 16; i < 64; ++i) {
        uint32_t x = w[i - 15], y = w[i - 2];
        uint32_t s0 = rotate(x, 7) ^ rotate(x, 18) ^ (x >> 3);
        uint32_t s1 = rotate(y, 17) ^ rotate(y, 19) ^ (y >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3];
    uint32_t e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t sum1 = rotate(e, 6) ^ rotate(e, 11) ^ rotate(e, 25);
        uint32_t sum0 = rotate(a, 2) ^ rotate(a, 13) ^ rotate(a, 22);
        uint32_t t1 = h + sum1 + ((e & f) ^ (~e & g)) + k[i] + w[i];
        uint32_t t2 = sum0 + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d;
    s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static bool update(Sha256 *s, const void *data, size_t len) {
    if ((!data && len) || len > UINT64_MAX / 8 - s->bytes) return false;
    const unsigned char *p = data;
    while (len) {
        size_t used = s->bytes % 64;
        size_t n = len < 64 - used ? len : 64 - used;
        memcpy(s->block + used, p, n);
        s->bytes += n;
        if (used + n == 64) compress(s);
        p += n;
        len -= n;
    }
    return true;
}

static void big_endian(unsigned char *p, uint64_t n) {
    for (int i = 7; i >= 0; --i, n >>= 8) p[i] = (unsigned char)n;
}

static void finish(Sha256 *s, char *hex) {
    size_t used = s->bytes % 64;
    s->block[used++] = 0x80;
    if (used > 56) {
        memset(s->block + used, 0, 64 - used);
        compress(s);
        used = 0;
    }
    memset(s->block + used, 0, 56 - used);
    big_endian(s->block + 56, s->bytes * 8);
    compress(s);
    for (int i = 0; i < 64; ++i)
        hex[i] = "0123456789abcdef"[(s->h[i / 8] >> (28 - 4 * (i % 8))) & 15];
    hex[64] = '\0';
}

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
