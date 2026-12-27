#ifndef RODEO_INTERNAL_SHA256_H
#define RODEO_INTERNAL_SHA256_H

#include <stdbool.h>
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

static const uint32_t sha256_k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

/* Use the CPU's SHA-256 rounds for complete blocks on supported x86-64
 * hosts. Dispatch on large spans only to amortize the feature check. The
 * generic path still handles buffering, padding and the final digest. */
#if defined(__x86_64__) && !defined(RDC_SHA256_PORTABLE) && \
    ((defined(__clang__) && __clang_major__ >= 8) || (defined(__GNUC__) && __GNUC__ >= 7))
#include <stdatomic.h>
#include <cpuid.h>
#include <immintrin.h>

static bool has_sha256(void) {
    /* CPUID can be expensive under virtualization. Remember just the CPU
     * capability, never a digest, file identity or validation result. */
    static atomic_int supported;
    int value = atomic_load_explicit(&supported, memory_order_relaxed);
    if (!value) {
        unsigned a, b, c, d;
        bool ok = __get_cpuid(1, &a, &b, &c, &d) && (c & bit_SSSE3) &&
                  __get_cpuid_count(7, 0, &a, &b, &c, &d) && (b & (1u << 29));
        value = ok ? 1 : -1;
        atomic_store_explicit(&supported, value, memory_order_relaxed);
    }
    return value > 0;
}

__attribute__((target("ssse3,sha")))
static void sha256_blocks(Sha256 *s, const unsigned char *p, size_t blocks) {
    /* SHA256RNDS2 groups the state into ABEF and CDGH, high lane first. */
    uint32_t lanes[] = {s->h[5], s->h[4], s->h[1], s->h[0],
                        s->h[7], s->h[6], s->h[3], s->h[2]};
    __m128i abef, cdgh;
    memcpy(&abef, lanes, 16);
    memcpy(&cdgh, lanes + 4, 16);
    const __m128i swap = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    for (size_t n = 0; n < blocks; ++n, p += 64) {
        __m128i left = abef, right = cdgh, w[4];
        for (int j = 0; j < 4; ++j) {
            memcpy(&w[j], p + 16 * j, 16);
            w[j] = _mm_shuffle_epi8(w[j], swap);
        }
        /* Keep the most recent sixteen schedule words in a ring. */
        for (int i = 0; i < 16; ++i) {
            int j = i % 4;
            if (i >= 4) {
                __m128i prev = w[(j + 3) % 4];
                __m128i t = _mm_sha256msg1_epu32(w[j], w[(j + 1) % 4]);
                t = _mm_add_epi32(t, _mm_alignr_epi8(prev, w[(j + 2) % 4], 4));
                w[j] = _mm_sha256msg2_epu32(t, prev);
            }
            __m128i k;
            memcpy(&k, sha256_k + 4 * i, 16);
            __m128i wk = _mm_add_epi32(w[j], k);
            cdgh = _mm_sha256rnds2_epu32(cdgh, abef, wk);
            abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_srli_si128(wk, 8));
        }
        abef = _mm_add_epi32(abef, left);
        cdgh = _mm_add_epi32(cdgh, right);
    }
    memcpy(lanes, &abef, 16);
    memcpy(lanes + 4, &cdgh, 16);
    s->h[0] = lanes[3]; s->h[1] = lanes[2]; s->h[2] = lanes[7]; s->h[3] = lanes[6];
    s->h[4] = lanes[1]; s->h[5] = lanes[0]; s->h[6] = lanes[5]; s->h[7] = lanes[4];
}
#define RDC_SHA256_BLOCKS 1
#endif

static void compress(Sha256 *s) {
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
        uint32_t t1 = h + sum1 + ((e & f) ^ (~e & g)) + sha256_k[i] + w[i];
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
#ifdef RDC_SHA256_BLOCKS
    bool bulk = len >= 4096 && has_sha256();
#endif
    while (len) {
        size_t used = s->bytes % 64;
#ifdef RDC_SHA256_BLOCKS
        if (!used && bulk && len >= 64) {
            size_t blocks = len / 64;
            sha256_blocks(s, p, blocks);
            s->bytes += blocks * 64;
            p += blocks * 64;
            len %= 64;
            continue;
        }
#endif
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

#endif
