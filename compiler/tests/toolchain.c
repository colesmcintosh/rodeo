#define _XOPEN_SOURCE 700
#include "../toolchain.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fake_cc(int argc, char **argv) {
    assert(argc == 2 && !strcmp(argv[1], "--version"));
    FILE *log = fopen("calls", "a");
    assert(log && fputc('x', log) == 'x' && fclose(log) == 0);
    const char *mode = getenv("FAKE_CC_MODE");
    if (!strcmp(mode, "fail")) return 7;
    if (!strcmp(mode, "empty")) return 0;
    if (!strcmp(mode, "limit") || !strcmp(mode, "overflow")) {
        char block[RDC_TOOLCHAIN_LIMIT];
        memset(block, 'x', sizeof block);
        assert(fwrite(block, 1, sizeof block, stderr) == sizeof block);
        assert(fwrite(block, 1, sizeof block, stdout) == sizeof block);
        if (!strcmp(mode, "overflow")) fputc('x', stderr);
    } else {
        assert(fwrite("v\0x", 1, 3, stdout) == 3);
        fputs("warning", stderr);
    }
    return 0;
}

static void calls(int expected) {
    struct stat st;
    assert(stat("calls", &st) == 0 && st.st_size == expected);
}

static void copy_compiler(const char *self) {
    FILE *src = fopen(self, "rb"), *dst = fopen("one/cc", "wb");
    assert(src && dst);
    unsigned char buf[8192];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, src))) assert(fwrite(buf, 1, n, dst) == n);
    assert(!ferror(src) && fclose(src) == 0 && fclose(dst) == 0);
    assert(chmod("one/cc", 0700) == 0);
}

int main(int argc, char **argv) {
    if (argc > 1) return fake_cc(argc, argv);
    char *self = realpath(argv[0], NULL);
    char cwd[PATH_MAX], tmp[PATH_MAX];
    const char *base = getenv("TMPDIR");
    int n = snprintf(tmp, sizeof tmp, "%s/rdc-tc-XXXXXX", base && *base ? base : "/tmp");
    assert(n > 0 && n < PATH_MAX && self && getcwd(cwd, sizeof cwd));
    assert(mkdtemp(tmp) && chdir(tmp) == 0);
    assert(mkdir("one", 0700) == 0 && mkdir("two", 0700) == 0);
    copy_compiler(self);
    assert(symlink(self, "two/cc") == 0 && symlink(self, "cc ; false") == 0);
    free(self);

    unsigned char record[RDC_TOOLCHAIN_MAX], second[RDC_TOOLCHAIN_MAX];
    size_t len, size;
    char scope[65], other[65];
    RdcCacheBuild b = {.http = true};
    assert(unsetenv("CC") == 0 && setenv("PATH", "absent:one:two", 1) == 0);
    assert(setenv("FAKE_CC_MODE", "ok", 1) == 0);
    assert(rdc_toolchain_probe(record, &len) == 0);
    assert(rdc_toolchain_restore(record, len, &b, scope) == RDC_TC_CURRENT);
    assert(b.http && b.cc.len == 2 && !memcmp(b.cc.data, "cc", 2));
    assert(b.cc_stdout.len == 3 && !memcmp(b.cc_stdout.data, "v\0x", 3));
    assert(b.cc_stderr.len == 7 && !memcmp(b.cc_stderr.data, "warning", 7));
    assert(strlen(scope) == 64);

    assert(setenv("PATH", "two:one", 1) == 0);
    assert(rdc_toolchain_restore(record, len, &b, other) == RDC_TC_CHANGED);
    assert(!b.cc.data && !other[0]);
    assert(setenv("PATH", "/nonexistent", 1) == 0);
    assert(rdc_toolchain_restore(record, len, &b, other) == RDC_TC_OFFLINE);
    assert(!strcmp(scope, other));
    assert(rdc_toolchain_probe(second, &size) == -1 && errno == ENOENT && !size);
    assert(setenv("CC", "missing", 1) == 0);
    assert(rdc_toolchain_restore(record, len, &b, other) == RDC_TC_CHANGED);
    assert(setenv("CC", "cc", 1) == 0);

    for (size_t i = 0; i < len; ++i) {
        record[i] ^= 1;
        assert(rdc_toolchain_restore(record, len, &b, other) == RDC_TC_INVALID);
        record[i] ^= 1;
        assert(rdc_toolchain_restore(record, i, &b, other) == RDC_TC_INVALID);
    }
    assert(rdc_toolchain_restore(record, len + 1, &b, other) == RDC_TC_INVALID);
    assert(rdc_toolchain_restore(record, SIZE_MAX, &b, other) == RDC_TC_INVALID);
    assert(setenv("PATH", "one", 1) == 0);
    assert(chmod("one/cc", 0600) == 0);
    assert(rdc_toolchain_restore(record, len, &b, other) == RDC_TC_ERROR && errno == EACCES);
    assert(chmod("one/cc", 0700) == 0);
    int fd = open("one/cc", O_WRONLY);
    assert(fd >= 0 && write(fd, "!", 1) == 1 && close(fd) == 0);
    assert(rdc_toolchain_restore(record, len, &b, other) == RDC_TC_CHANGED);
    calls(1);

    assert(setenv("CC", "./cc ; false", 1) == 0);
    assert(rdc_toolchain_probe(second, &size) == 0);
    assert(rdc_toolchain_restore(second, size, &b, other) == RDC_TC_CURRENT);
    assert(strcmp(scope, other) && !memcmp(b.cc_stdout.data, "v\0x", 3));
    calls(2);
    assert(setenv("FAKE_CC_MODE", "limit", 1) == 0);
    assert(rdc_toolchain_probe(second, &size) == 0 && size == sizeof second);
    assert(rdc_toolchain_restore(second, size, &b, other) == RDC_TC_CURRENT);
    assert(setenv("FAKE_CC_MODE", "overflow", 1) == 0);
    assert(rdc_toolchain_probe(second, &size) == -1 && errno == E2BIG && !size);
    assert(setenv("FAKE_CC_MODE", "fail", 1) == 0);
    assert(rdc_toolchain_probe(second, &size) == -1 && errno == ENOEXEC && !size);
    assert(setenv("FAKE_CC_MODE", "empty", 1) == 0);
    assert(rdc_toolchain_probe(second, &size) == -1 && errno == ENOEXEC && !size);
    calls(6);
    assert(unlink("one/cc") == 0 && unlink("two/cc") == 0 && unlink("cc ; false") == 0);
    assert(unlink("calls") == 0 && rmdir("one") == 0 && rmdir("two") == 0);
    assert(chdir(cwd) == 0 && rmdir(tmp) == 0);
}
