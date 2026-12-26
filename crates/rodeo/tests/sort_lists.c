#include "../runtime/rodeo_rt.h"

#include <assert.h>
#include <string.h>

#define STR(s) rd_str_static(s, sizeof(s) - 1)

static void check_strings(RdVal list, const RdVal *expected, int64_t count) {
    RdVal alias = list;
    RdStr *storage = list.as.list->sdata;
    assert(rd_list_sort(list).tag == RD_VOID);
    assert(alias.as.list->len == count);
    assert(alias.as.list->sdata == storage);
    for (int64_t i = 0; i < count; ++i) {
        RdStr got = rd_list_get_str(alias, i);
        RdStr want = expected[i].as.s;
        assert(got.len == want.len);
        assert(!got.len || !memcmp(got.ptr, want.ptr, (size_t)got.len));
    }
}

int main(int argc, char **argv) {
    rd_init(argc, argv);
    check_strings(rd_list_new_str(), NULL, 0);
    RdVal words[] = {STR(""), STR("a"), STR("a"), STR("ab"), STR("z")};
    RdVal split = rd_str_split(STR("z,ab,,a,a"), STR(","));
    assert(split.as.list->sdata);
    check_strings(split, words, 5);
    check_strings(rd_str_lines(STR("z\nab\n\na\na\n")), words, 5);
    RdLocalSplit local = {0};
    check_strings(rd_str_split_local(STR("ab,a"), STR(","), &local), words + 2, 2);

    /* Compare byte ranges past a NUL and keep prefixes before extensions. */
    RdVal bytes[] = {STR("a"), STR("a\0b"), STR("a\0c"), STR("\xff")};
    RdVal packed = rd_list_new_str(), boxed = rd_list_new();
    for (int i = 3; i >= 0; --i) {
        rd_list_push_str(packed, bytes[i].as.s);
        rd_list_push(boxed, bytes[i]);
    }
    check_strings(packed, bytes, 4);
    check_strings(boxed, bytes, 4);

    int64_t nums[] = {INT64_MIN, 0, 0, INT64_MAX};
    RdVal ints = rd_list_new_i64(), alias = ints;
    boxed = rd_list_new();
    for (int i = 3; i >= 0; --i) {
        rd_list_push_i64(ints, nums[i]);
        rd_list_push(boxed, rd_i64(nums[i]));
    }
    assert(rd_list_sort(ints).tag == RD_VOID);
    assert(rd_list_sort(boxed).tag == RD_VOID);
    for (int i = 0; i < 4; ++i) {
        assert(rd_list_get_i64(alias, i) == nums[i]);
        assert(rd_list_get_i64(boxed, i) == nums[i]);
    }
    return 0;
}
