#include "../runtime/rodeo_rt.h"

#include <assert.h>
#include <stdio.h>

/* Simulate an equal full hash without relying on a particular hash function.
 * The stored hash and bucket still match the query, but the bytes differ. */
static void collision(void) {
    RdVal map = rd_map_new();
    RdVal key = rd_str_static("id\0a", 4);
    rd_map_set(map, key, rd_i64(10));
    map.as.map->data[0].key_s = rd_str_static("id\0b", 4).as.s;
    assert(!rd_map_has(map, key).as.b);
    rd_map_update(map, key, rd_i64(40), rd_i64(2), rd_add);
    assert(rd_as_i64(rd_map_len(map)) == 2);
    assert(rd_as_i64(rd_map_get(map, key)) == 42);
    assert(rd_as_i64(map.as.map->data[0].value) == 10);
}

static RdVal key_for(int strings, int n) {
    if (!strings) return rd_i64(INT64_MIN + n);
    char text[64];
    int len = snprintf(text, sizeof text, "runs/%d/artifacts/%d.log", n / 7, n);
    assert(len > 0 && (size_t)len < sizeof text);
    return rd_str_lit(text, len);
}

static void growth(int strings) {
    RdVal map = rd_map_new(), alias = map;
    for (int i = 0; i < 1024; ++i) {
        rd_map_set(map, key_for(strings, i), rd_i64(i));
        rd_map_update(alias, key_for(strings, i / 2), rd_i64(-1), rd_i64(1), rd_add);
    }
    RdVal keys = rd_map_keys(alias);
    assert(rd_as_i64(rd_list_len(keys)) == 1024);
    for (int i = 0; i < 1024; ++i) {
        RdVal key = key_for(strings, i);
        assert(rd_eq(key, rd_list_get(keys, rd_i64(i))).as.b);
        assert(rd_as_i64(rd_map_get(map, key)) == i + (i < 512 ? 2 : 0));
    }
}

int main(int argc, char **argv) {
    rd_init(argc, argv);
    collision();
    growth(0);
    growth(1);
    return 0;
}
