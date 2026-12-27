/* Pass a disposable output path. Build with ../runtime/rodeo_rt.c and -pthread. */
#include "../runtime/rodeo_rt.h"

#include <assert.h>

static void check_output(const char *path, const char *expected, size_t len) {
    FILE *file = fopen(path, "rb");
    assert(file);
    for (size_t i = 0; i < len; i++) {
        assert(fgetc(file) == (unsigned char)expected[i]);
    }
    assert(fgetc(file) == EOF && feof(file));
    assert(fclose(file) == 0);
}

static void check(const char *path, RdVal list, const char *expected, size_t len) {
    const char *name = "xs";
    rd_repl_write_snapshot(path, 1, &name, &list);
    check_output(path, expected, len);
}

static void display(const char *path, RdVal value, const char *expected, size_t len) {
    rd_repl_write_display(path, value);
    check_output(path, expected, len);
}

/* One binding named xs. The element tag and payload must be identical for
 * the boxed and specialized layouts, including inside other values. */
#define HEADER "RDSN\1\0\0\0\2\0\0\0xs"
#define EMPTY "\6\0\0\0\0"
#define INTS "\6\2\0\0\0" "\1\1\0\0\0\0\0\0\0" "\1\2\0\0\0\0\0\0\0"
#define STRS "\6\2\0\0\0" "\4\0\0\0\0" "\4\3\0\0\0a\0b"
#define CHECK(value, bytes) check(argv[1], value, HEADER bytes, sizeof(HEADER bytes) - 1)
#define DISPLAY(value, text) display(argv[1], value, text, sizeof(text) - 1)

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    rd_init(argc, argv);
    RdVal ints = rd_list_new_i64(), strs = rd_list_new_str();
    RdVal boxed_ints = rd_list_new(), boxed_strs = rd_list_new();
    CHECK(ints, EMPTY);
    CHECK(strs, EMPTY);
    CHECK(boxed_ints, EMPTY);
    DISPLAY(ints, "[]");
    DISPLAY(strs, "[]");
    DISPLAY(boxed_ints, "[]");

    for (int64_t i = 1; i <= 2; i++) {
        rd_list_push_i64(ints, i);
        rd_list_push(boxed_ints, rd_i64(i));
    }
    RdVal strings[] = {rd_str_static("", 0), rd_str_static("a\0b", 3)};
    for (size_t i = 0; i < 2; i++) {
        rd_list_push_str(strs, strings[i].as.s);
        rd_list_push(boxed_strs, strings[i]);
    }
    CHECK(boxed_ints, INTS);
    CHECK(boxed_strs, STRS);
    CHECK(ints, INTS);
    CHECK(strs, STRS);
    DISPLAY(ints, "[1, 2]");
    DISPLAY(boxed_ints, "[1, 2]");
    DISPLAY(strs, "[\"\", \"a\0b\"]");
    DISPLAY(boxed_strs, "[\"\", \"a\0b\"]");

    RdVal nested = rd_list_new();
    rd_list_push(nested, ints);
    rd_list_push(nested, rd_ok(strs));
    rd_list_push(nested, rd_bool(1));
    CHECK(nested, "\6\3\0\0\0" INTS "\12" STRS "\3\1");
    DISPLAY(nested, "[[1, 2], Ok(value: [\"\", \"a\0b\"]), true]");
    CHECK(nested, "\6\3\0\0\0" INTS "\12" STRS "\3\1");
    assert(ints.as.list->elem == 1 && !ints.as.list->data);
    assert(strs.as.list->elem == 2 && !strs.as.list->data);
}
