#include "../runtime/rodeo_rt.h"

#include <assert.h>
#include <string.h>

static RdStr message(RdVal result) {
    assert(result.tag == RD_ERR);
    return rd_as_str(rd_struct_get(result, "msg"));
}

int main(int argc, char **argv) {
    rd_init(argc, argv);
    RdVal input = rd_str_static("null", 4);
    RdJson reader;
    rd_json_init(&reader, input);
    RdVal value = rd_json_read_i64(&reader);
    RdStr saved = message(rd_json_finish(&reader, value));
    assert(!reader.err_buf);
    assert(reader.err && strcmp(reader.err, saved.ptr) == 0);
    assert(strstr(saved.ptr, "expected i64, got null") != NULL);

    /* The descriptor parser and generated readers share finalization.
     * Reusing the reader must leave previously returned errors intact. */
    for (int i = 0; i < 64; ++i) {
        RdStr direct = message(rd_json_parse(input, "i64"));
        assert(strcmp(direct.ptr, saved.ptr) == 0);
        rd_json_init(&reader, rd_str_static("7", 1));
        value = rd_json_read_i64(&reader);
        assert(rd_as_i64(rd_ok_value(rd_json_finish(&reader, value))) == 7);
    }

    /* Static diagnostics have no temporary buffer to release. */
    RdStr trailing = message(rd_json_parse(rd_str_static("7!", 2), "i64"));
    assert(strcmp(trailing.ptr, "trailing JSON input") == 0);
    return 0;
}
