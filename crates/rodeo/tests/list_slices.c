#include "../runtime/rodeo_rt.h"

#include <assert.h>

#define STR(s) rd_str_static(s, sizeof(s) - 1)

static void expect(RdVal list, int64_t index, RdVal expected) {
    RdVal result = rd_list_get_ok(list, rd_i64(index));
    assert(result.tag == RD_OK);
    RdVal actual = rd_ok_value(result);
    assert(actual.tag == expected.tag && rd_eq(actual, expected).as.b);
}

static void slices(RdVal source, const RdVal items[5]) {
    for (int i = 0; i < 5; ++i) rd_list_push(source, items[i]);
    RdVal alias = source;
    RdVal middle = rd_list_slice(source, rd_i64(1), rd_i64(4));
    RdVal all = rd_list_slice(source, rd_i64(0), rd_i64(5));
    RdVal tail = rd_list_slice(source, rd_i64(5), rd_i64(5));
    assert(rd_as_i64(rd_list_len(middle)) == 3);
    assert(rd_as_i64(rd_list_len(all)) == 5);
    assert(rd_as_i64(rd_list_len(tail)) == 0);
    assert(rd_list_get_ok(tail, rd_i64(0)).tag == RD_ERR);
    assert(rd_list_get_ok(middle, rd_i64(-1)).tag == RD_ERR);
    assert(rd_list_get_ok(middle, rd_i64(3)).tag == RD_ERR);
    for (int i = 0; i < 3; ++i) expect(middle, i, items[i + 1]);

    /* An alias shares edits. Even a full-range slice owns its list slots. */
    rd_list_set(alias, rd_i64(1), items[0]);
    expect(source, 1, items[0]);
    expect(middle, 0, items[1]);
    expect(all, 1, items[1]);
    rd_list_set(middle, rd_i64(2), items[4]);
    expect(middle, 2, items[4]);
    expect(source, 3, items[3]);
    expect(all, 3, items[3]);

    rd_list_push(tail, items[2]);
    expect(tail, 0, items[2]);
    assert(rd_as_i64(rd_list_len(source)) == 5);
    expect(all, 4, items[4]);
}

int main(int argc, char **argv) {
    rd_init(argc, argv);
    RdVal ints[] = {rd_i64(INT64_MIN), rd_i64(-1), rd_i64(0), rd_i64(1), rd_i64(INT64_MAX)};
    RdVal words[] = {STR("first"), STR(""), STR("a"), STR("a\0b"), STR("last")};
    slices(rd_list_new_i64(), ints);
    slices(rd_list_new(), ints);
    slices(rd_list_new_str(), words);
    slices(rd_list_new(), words);
    return 0;
}
