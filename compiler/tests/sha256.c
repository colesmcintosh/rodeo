#include "../internal/sha256.h"

#include <assert.h>

#if defined(RDC_SHA256_PORTABLE) && defined(RDC_SHA256_BLOCKS)
#error "Portable builds must exclude the hardware implementation"
#endif

int main(void) {
    /* hashlib.sha256(bytes(range(256)) * 32 + bytes(1)).hexdigest() */
    const char *expected = "db8e82fcacaeceb336ecb8be90fad31da698c72a6c10fd1ea68a2e5874b78b17";
    const size_t chunks[] = {63, 4095, 4096, 4097, 8193};
    unsigned char storage[8193 + 16];

    /* Vary the input alignment, the dispatch threshold and the buffered
     * prefix before a bulk update. Each stream ends with a one-byte tail. */
    for (size_t offset = 0; offset < 16; ++offset) {
        unsigned char *data = storage + offset;
        for (size_t i = 0; i < 8193; ++i) data[i] = (unsigned char)i;
        for (size_t j = 0; j < sizeof chunks / sizeof *chunks; ++j) {
            Sha256 s = initial;
            for (size_t pos = 0; pos < 8193; pos += chunks[j]) {
                size_t left = 8193 - pos;
                assert(update(&s, data + pos, left < chunks[j] ? left : chunks[j]));
            }
            char digest[65];
            finish(&s, digest);
            assert(!strcmp(digest, expected));
        }
    }
}
