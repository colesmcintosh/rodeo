#include "../cache_key.h"

#include <assert.h>
#include <stdint.h>
#include <string.h>

#define BYTES(s) {s, sizeof(s) - 1}

static const RdcCacheBytes runtime_flags[] = {
    BYTES("-O3"), BYTES("-std=c11"), BYTES("-pthread"), BYTES("-DRD_WITH_CURL")
};
static const RdcCacheBytes link_flags[] = {
    BYTES("-O3"), BYTES("-std=c11"), BYTES("-pthread"), BYTES("-lcurl")
};
static const RdcCacheBuild build = {
    .runtime_c = BYTES("rt.c"), .runtime_h = BYTES("rt.h"),
    .version = BYTES("0.1.0"), .cc = BYTES("cc"), .cc_stdout = BYTES("cc 1.0\n"),
    .http = true, .runtime_flags = {runtime_flags, 4}
};
static const RdcCacheProgram program = {
    .source = BYTES("print()"), .emitted_c = BYTES("main()"),
    .extra = BYTES("a\0b"), .link_flags = {link_flags, 4}
};

static RdcCacheKey key(const RdcCacheBuild *b, const RdcCacheProgram *p) {
    RdcCacheKey out;
    assert(rdc_cache_key(b, p, &out));
    return out;
}

/* Independent hashlib.sha256 vectors over the documented c1 encoding.
 * The zero-initialized build contributes exactly 64 bytes with its prefix,
 * so runtime_c lengths below exercise the SHA-256 padding boundaries. */
static void vectors(void) {
    assert(!strcmp(key(&build, NULL).text,
        "c1-obj-df6d54aaabf9fe55eaa018d7e1c669e3d6bb437086f464b7b8f90691511a8eae"));
    assert(!strcmp(key(&build, &program).text,
        "c1-bin-cadd9de0568bb10a1ff588555b32766ae268d0594c6d29ab0f76a9680e978c1c"));
    static const struct { size_t len; const char *expected; } cases[] = {
        {55, "c1-obj-140f76dd0ff9342ee379bdb919c8b4fea96ec89f488b93029bc57c883a6d3d3f"},
        {56, "c1-obj-993f9c8bf0182d63741cb58d6c26958c755d086835352efbcd7c7b3788128d79"},
        {63, "c1-obj-5f46654b26c0b62f776070c47dc9bd7b8bcdeb95d7ef306c67d92ede885dffda"},
        {64, "c1-obj-e79ae2adf5bccf1f3f5d03ef52bd308b37bbae7243f8f909041fc9fb54242712"},
        {65, "c1-obj-3f3d44bfe14c846a912ed75e6ba9146c64df630e5850f715010b74625458521e"},
        {4095, "c1-obj-db2f8df72c066b4eb6ac08651fc50b8a2156d1fcdc3cfb72eeab25862effff75"},
        {4096, "c1-obj-a60d868952fe8eb51cd81e68281c2423d72df293a14fbe00dff59dc5aaaef1f0"},
        {4097, "c1-obj-685cdba512f23c85139139dc879768b9f2d1dcf8a0e1afbd77ebded497c387fb"},
        {16384, "c1-obj-eedfc5335881ced53d197e841b73a4fda87f1f2c21f8ae8907f28c6a649fa074"}
    };
    unsigned char bytes[16384];
    for (size_t i = 0; i < sizeof bytes; ++i) bytes[i] = (unsigned char)i;
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        RdcCacheBuild b = {.runtime_c = {bytes, cases[i].len}};
        assert(!strcmp(key(&b, NULL).text, cases[i].expected));
    }
}

static void changed_build(const RdcCacheBuild *b) {
    assert(strcmp(key(b, NULL).text, key(&build, NULL).text));
    assert(strcmp(key(b, &program).text, key(&build, &program).text));
}

static void invalidation(void) {
    RdcCacheBuild b = build;
    RdcCacheBytes *fields[] = {
        &b.runtime_c, &b.runtime_h, &b.version, &b.cc, &b.cc_stdout, &b.cc_stderr
    };
    for (size_t i = 0; i < sizeof fields / sizeof fields[0]; ++i) {
        *fields[i] = (RdcCacheBytes)BYTES("changed");
        changed_build(&b);
        b = build;
    }
    b.http = false;
    changed_build(&b);
    b = build;
    b.runtime_flags.count--;
    changed_build(&b);

    RdcCacheKey original = key(&build, &program);
    RdcCacheProgram p = program;
    p.source = (RdcCacheBytes)BYTES("other");
    assert(strcmp(original.text, key(&build, &p).text));
    p = program;
    p.emitted_c = (RdcCacheBytes)BYTES("different C");
    assert(strcmp(original.text, key(&build, &p).text));
    p = program;
    p.extra = (RdcCacheBytes)BYTES("a\0c");
    assert(strcmp(original.text, key(&build, &p).text));
    p = program;
    p.link_flags.count--;
    assert(strcmp(original.text, key(&build, &p).text));
    assert(!strcmp(original.text, key(&build, &program).text));
}

static void boundaries(void) {
    RdcCacheProgram p = {.source = BYTES("a"), .emitted_c = BYTES("bc")};
    RdcCacheProgram q = {.source = BYTES("ab"), .emitted_c = BYTES("c")};
    assert(strcmp(key(&build, &p).text, key(&build, &q).text));
    RdcCacheBytes args[] = {BYTES("a"), BYTES("bc")};
    p.link_flags = (RdcCacheFlags){args, 2};
    RdcCacheKey first = key(&build, &p);
    args[0] = (RdcCacheBytes)BYTES("ab");
    args[1] = (RdcCacheBytes)BYTES("c");
    assert(strcmp(first.text, key(&build, &p).text));
    args[0] = (RdcCacheBytes)BYTES("bc");
    args[1] = (RdcCacheBytes)BYTES("a");
    assert(strcmp(first.text, key(&build, &p).text));
}

static void invalid_inputs(void) {
    RdcCacheKey out = key(&build, NULL);
    RdcCacheProgram p = program;
    p.extra.data = NULL;
    assert(!rdc_cache_key(&build, &p, &out) && !out.text[0]);
    p = program;
    p.link_flags.items = NULL;
    assert(!rdc_cache_key(&build, &p, &out));
    p = program;
    p.link_flags.count = SIZE_MAX;
    assert(!rdc_cache_key(&build, &p, &out));
#if SIZE_MAX > UINT64_MAX / 8
    p = program;
    p.source.len = UINT64_MAX / 8;
    assert(!rdc_cache_key(&build, &p, &out));
#endif
    assert(!rdc_cache_key(NULL, NULL, &out));
    assert(!rdc_cache_key(&build, NULL, NULL));
}

int main(void) {
    vectors();
    invalidation();
    boundaries();
    invalid_inputs();
}
