#include "../runtime/rodeo_rt.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

/* Traverse a complete sibling, then fail inside the second map entry.
 * The unknown nested value must be skipped without changing the path. */
#define PREFIX "{\"done\":[{\"id\":1}],\"pending\":[{\"id\":2}," \
               "{\"extra\":[null,{\"id\":5}],"
#define SUFFIX "}]}"

static RdVal decode(const char *text) {
    RdJson reader;
    rd_json_init(&reader, rd_str_static(text, (int64_t)strlen(text)));
    RdVal value = rd_json_read_desc(&reader, "{str:[struct:Item:(id=i64)]}");
    RdVal result = rd_json_finish(&reader, value);
    free(reader.err_buf);
    return result;
}

static void reject(const char *text, const char *expected) {
    RdVal result = decode(text);
    assert(result.tag == RD_ERR);
    RdStr message = rd_as_str(rd_struct_get(result, "msg"));
    size_t n = strlen(expected);
    assert(message.len > (int64_t)(n + 6));
    assert(memcmp(message.ptr, expected, n) == 0);
    assert(memcmp(message.ptr + n, "\nfix: ", 6) == 0);
}

int main(int argc, char **argv) {
    rd_init(argc, argv);
    reject(PREFIX "\"id\":null" SUFFIX,
           "json: field pending[1].id: expected i64, got null");
    reject(PREFIX "\"id\":\"3\"" SUFFIX,
           "json: field pending[1].id: expected i64, got str");
    reject(PREFIX "\"ID\":3" SUFFIX,
           "json: field pending[1].id: missing");

    /* A new parse of the same type still accepts a valid sibling. */
    RdVal groups = rd_ok_value(decode(PREFIX "\"id\":3" SUFFIX));
    RdVal rows = rd_map_get(groups, rd_str_static("pending", 7));
    assert(rd_as_i64(rd_list_len(rows)) == 2);
    RdVal last = rd_list_get(rows, rd_i64(1));
    assert(rd_as_i64(rd_struct_get(last, "id")) == 3);
    return 0;
}
