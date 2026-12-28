#include "../runtime/rodeo_rt.h"

#include <assert.h>
#include <string.h>

#define STR(s) rd_str_static(s, sizeof(s) - 1)

static void check_keys(RdVal keys, const RdVal *expected, int64_t count) {
    assert(rd_as_i64(rd_list_len(keys)) == count);
    for (int64_t i = 0; i < count; ++i) {
        RdStr key = rd_list_get_str(keys, i);
        RdStr want = expected[i].as.s;
        assert(key.len == want.len);
        assert(memcmp(key.ptr, want.ptr, (size_t)want.len) == 0);
    }
}

int main(int argc, char **argv) {
    rd_init(argc, argv);
    /* The first four keys collide in the initial eight buckets. They have
     * identical C string prefixes and differ only after the embedded NUL. */
    RdVal keys[] = {
        STR("k\0a"), STR("k\0i"), STR("k\0q"), STR("k\0y"),
        STR("k"), STR("k\0"), STR(""), STR("\0"), STR("k\0a\0")
    };
    RdVal map = rd_map_new();
    for (int i = 0; i < 4; ++i) rd_map_set(map, keys[i], rd_i64(i));
    RdVal first = rd_map_keys(map);
    check_keys(first, keys, 4);

    /* Grow the table, then update a key from a distinct allocation.
     * The longer key is still absent and must use the default exactly once. */
    for (int i = 4; i < 8; ++i) rd_map_set(map, keys[i], rd_i64(i));
    rd_map_update(map, rd_str_lit("k\0i", 3), rd_i64(99), rd_i64(5), rd_sub);
    assert(!rd_map_has(map, keys[8]).as.b);
    assert(rd_as_i64(rd_map_get_or(map, keys[8], rd_i64(42))) == 42);
    assert(rd_as_i64(rd_map_len(map)) == 8);
    rd_map_update(map, keys[8], rd_i64(20), rd_i64(3), rd_sub);

    int64_t values[] = {0, -4, 2, 3, 4, 5, 6, 7, 17};
    assert(rd_as_i64(rd_map_len(map)) == 9);
    check_keys(first, keys, 4);
    check_keys(rd_map_keys(map), keys, 9);
    for (int i = 0; i < 9; ++i) {
        assert(rd_map_has(map, keys[i]).as.b);
        assert(rd_as_i64(rd_map_get(map, keys[i])) == values[i]);
    }
    return 0;
}
