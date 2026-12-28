#include "../runtime/rodeo_rt.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

static size_t allocated;

void *slice_malloc(size_t n) {
    allocated += n;
    return malloc(n);
}

static void windows(int strings) {
    enum { width = 4097, rounds = 64 };
    RdVal source = strings ? rd_list_new_str() : rd_list_new_i64();
    for (int i = 0; i < width + rounds; ++i) {
        if (strings) {
            char buf[32];
            int n = snprintf(buf, sizeof buf, "row-%d", i);
            assert(n > 0 && (size_t)n < sizeof buf);
            rd_list_push_str(source, rd_str_lit(buf, n).as.s);
        } else {
            rd_list_push_i64(source, i);
        }
    }

    size_t start = allocated;
    for (int offset = 1; offset <= rounds; ++offset) {
        RdVal part = rd_list_slice(source, rd_i64(offset), rd_i64(offset + width));
        RdList *p = part.as.list;
        assert(p->len == width && p->elem == source.as.list->elem);
        assert(p->cap == 8192);
        if (strings) {
            assert(p->sdata != source.as.list->sdata + offset);
            for (int j = 0; j < width; ++j) {
                RdStr original = source.as.list->sdata[offset + j];
                assert(p->sdata[j].ptr == original.ptr && p->sdata[j].len == original.len);
            }
        } else {
            assert(p->idata != source.as.list->idata + offset);
            for (int j = 0; j < width; ++j) assert(p->idata[j] == offset + j);
        }
        rd_list_push(part, rd_list_get(source, rd_i64(0)));
        assert(rd_eq(rd_list_get(part, rd_i64(width)), rd_list_get(source, rd_i64(0))).as.b);
        assert(source.as.list->len == width + rounds);
    }

    /* Budget one final buffer per window plus two 1 MiB blocks for
     * metadata and unused block tails. Retaining all growth steps exceeds it. */
    size_t stride = strings ? sizeof(RdStr) : sizeof(int64_t);
    assert(allocated - start <= rounds * 8192 * stride + 2 * 1024 * 1024);
}

int main(int argc, char **argv) {
    rd_init(argc, argv);
    windows(0);
    windows(1);
    return 0;
}
