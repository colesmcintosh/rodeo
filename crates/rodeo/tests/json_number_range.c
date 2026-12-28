#include "../runtime/rodeo_rt.h"

#include <assert.h>
#include <errno.h>
#include <float.h>
#include <stdlib.h>
#include <string.h>

static RdVal decode(const char *input, const char *type) {
    RdJson reader;
    rd_json_init(&reader, rd_str_static(input, (int64_t)strlen(input)));
    RdVal value = rd_json_read_desc(&reader, type);
    RdVal result = rd_json_finish(&reader, value);
    free(reader.err_buf);
    return result;
}

static void reject(const char *input, const char *type, const char *reason) {
    RdVal result = decode(input, type);
    assert(result.tag == RD_ERR);
    RdStr message = rd_as_str(rd_struct_get(result, "msg"));
    assert(strstr(message.ptr, reason) != NULL);
    assert(strstr(message.ptr, "\nfix: ") != NULL);
}

int main(int argc, char **argv) {
    rd_init(argc, argv);
    reject("9223372036854775808", "i64", "number outside i64 range");
    reject("-9223372036854775809", "i64", "number outside i64 range");
    reject("[1,1e400]", "[f64]", "field [1]: expected f64, got number outside f64 range");
    reject("-1e400", "f64", "number outside f64 range");
    reject("[0,9223372036854775808]", "[i64]",
           "field [1]: expected i64, got number outside i64 range");

    errno = ERANGE;
    assert(rd_as_i64(rd_ok_value(decode("9223372036854775807", "i64"))) == INT64_MAX);
    assert(rd_as_i64(rd_ok_value(decode("-9223372036854775808", "i64"))) == INT64_MIN);
    assert(rd_ok_value(decode("1.7976931348623157e308", "f64")).as.f == DBL_MAX);
    assert(rd_ok_value(decode("5e-324", "f64")).as.f == DBL_TRUE_MIN);
    return 0;
}
