/* Model the eight-byte file limit in fmt_file.py without changing OS limits.
 * Redirect only fmt_file.c's writes and closes. */
#include "../fmt_file.h"

#include <assert.h>
#include <errno.h>
#include <string.h>

static FILE *output;
static int deferred;

#ifdef EFBIG
#define LIMIT_ERROR EFBIG
#else
#define LIMIT_ERROR 0
#endif

size_t test_fwrite(const void *data, size_t size, size_t count, FILE *stream) {
    assert(!output && size == 1 && count > 8);
    output = stream;
    assert(fwrite(data, 1, 8, stream) == 8);
    if (deferred) return count;
    errno = LIMIT_ERROR;
    return 8;
}

int test_fclose(FILE *stream) {
    if (stream != output) return fclose(stream);
    output = NULL;
    assert(!fclose(stream));
    /* A successful close must not erase the original short-write error. */
    errno = deferred ? LIMIT_ERROR : 0;
    return deferred ? EOF : 0;
}

static void check(const char *path) {
    FILE *in = fopen(path, "wb");
    assert(in && fputs("fn f()->void{print(1)}", in) >= 0 && !fclose(in));
    FILE *errors = tmpfile();
    assert(errors);
    assert(rdc_fmt_file(path, errors) == 1 && !output);
    rewind(errors);
    char expected[512], actual[512];
    int n;
    if (LIMIT_ERROR)
        n = snprintf(expected, sizeof expected, "error: cannot write `%s`: %s (os error %d)\n",
                     path, strerror(LIMIT_ERROR), LIMIT_ERROR);
    else
        n = snprintf(expected, sizeof expected, "error: cannot write `%s`: I/O error\n", path);
    assert(n > 0 && (size_t)n < sizeof expected);
    assert(fread(actual, 1, sizeof actual, errors) == (size_t)n && feof(errors));
    assert(!memcmp(actual, expected, (size_t)n) && !fclose(errors));

    in = fopen(path, "rb");
    assert(in && fread(actual, 1, sizeof actual, in) == 8 && feof(in));
    assert(!memcmp(actual, "fn f() -", 8) && !fclose(in));
}

int main(int argc, char **argv) {
    assert(argc == 2);
    for (deferred = 0; deferred <= 1; ++deferred) check(argv[1]);
}
