/* Compile only the compiler objects with malloc and realloc redirected. */
#include "../fmt_file.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

static size_t calls, fail_at;

void *rdc_test_malloc(size_t size) {
    return ++calls == fail_at ? NULL : malloc(size);
}

void *rdc_test_realloc(void *old, size_t size) {
    return ++calls == fail_at ? NULL : realloc(old, size);
}

static void check(const char *input, int expected) {
    const char *path = "fmt_file_alloc.rodeo";
    size_t len = strlen(input), allocations = 0;
    for (fail_at = 0; fail_at <= allocations; fail_at++) {
        FILE *file = fopen(path, "wbx");
        assert(file && fwrite(input, 1, len, file) == len && !fclose(file));

        FILE *errors = tmpfile();
        assert(errors);
        calls = 0;
        int status = rdc_fmt_file(path, errors);
        if (!fail_at) {
            allocations = calls;
            assert(allocations && status == expected);
        } else {
            assert(status == 1 && calls >= fail_at);
            rewind(errors);
            char message[256];
            assert(fgets(message, sizeof message, errors) && strstr(message, "out of memory"));
            file = fopen(path, "rb");
            assert(file);
            for (size_t i = 0; i < len; i++) assert(fgetc(file) == (unsigned char)input[i]);
            assert(fgetc(file) == EOF && feof(file) && !fclose(file));
        }
        assert(!fclose(errors));
        assert(!remove(path));
    }
    printf("%zu allocation failures checked\n", allocations);
}

int main(void) {
    static char source[20000];
    memset(source, ' ', sizeof source - 1);
    strcpy(source + 18000, "fn f()->T{ return caller(\"a\", one + two, 2.5)? }");
    check(source, 0);
    check("fn f()->T{let a = 1\nreturn @}\nstruct S { a T }\n@", 1);
    check("", 0);
}
