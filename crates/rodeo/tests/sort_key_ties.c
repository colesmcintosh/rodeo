#include "../runtime/rodeo_rt.h"

#include <assert.h>

static RdVal odd(RdVal id) {
    return rd_bool(rd_as_i64(id) % 2 != 0);
}

static RdVal delay(RdVal id) {
    static const int64_t ms[] = {0, INT64_MAX, 5, INT64_MAX, 5, 0, 0, 5};
    return rd_dur(ms[rd_as_i64(id)]);
}

static void check(RdFn1 key, const int64_t expected[8]) {
    /* Each key starts with an ordered prefix containing ties. The first
     * inversion moves a later item into an earlier equal-key group. */
    static const int64_t ids[] = {6, 2, 7, 3, 5, 0, 4, 1};
    for (int cached = 0; cached <= 1; ++cached) {
        RdVal list = rd_list_new_i64();
        for (int i = 0; i < 8; ++i) rd_list_push_i64(list, ids[i]);
        RdVal alias = list;
        /* The second pass exercises the already ordered path. */
        for (int pass = 0; pass < 2; ++pass) {
            RdVal result = cached ? rd_list_sort_by_cached(list, key) : rd_list_sort_by(list, key);
            assert(result.tag == RD_VOID && rd_as_i64(rd_list_len(alias)) == 8);
            for (int i = 0; i < 8; ++i)
                assert(rd_list_get_i64(alias, i) == expected[i]);
        }
    }
}

int main(int argc, char **argv) {
    rd_init(argc, argv);
    check(odd, (int64_t[]){6, 2, 0, 4, 7, 3, 5, 1});
    check(delay, (int64_t[]){6, 5, 0, 2, 7, 4, 3, 1});
    return 0;
}
