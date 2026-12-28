#include "../runtime/rodeo_rt.h"

#include <assert.h>
#include <math.h>

static void number(RdVal field, double expected) {
    RdVal results[] = {rd_f64_parse(field), rd_str_to_f64(field)};
    for (int i = 0; i < 2; ++i) {
        RdVal value = rd_ok_value(results[i]);
        assert(value.tag == RD_F64 && value.as.f == expected);
        assert(!!signbit(value.as.f) == !!signbit(expected));
    }
}

static void invalid(RdVal field) {
    assert(rd_f64_parse(field).tag == RD_ERR);
    assert(rd_str_to_f64(field).tag == RD_ERR);
}

int main(int argc, char **argv) {
    rd_init(argc, argv);
    /* Split fields borrow ranges. A parser reading through to the next
     * delimiter would reject a valid field or accept a partial number. */
    static const char line[] = "-1.25e+2,1e9999,0.125,1e+,4.5x,,+5E-1,-0.0,";
    RdVal fields = rd_str_split(rd_str_static(line, sizeof line - 1), rd_str_static(",", 1));
    assert(rd_as_i64(rd_list_len(fields)) == 9);
    number(rd_list_get(fields, rd_i64(0)), -125.0);
    invalid(rd_list_get(fields, rd_i64(1)));
    /* A previous range error must not poison later valid conversions. */
    number(rd_list_get(fields, rd_i64(2)), 0.125);
    invalid(rd_list_get(fields, rd_i64(3)));
    invalid(rd_list_get(fields, rd_i64(4)));
    invalid(rd_list_get(fields, rd_i64(5)));
    number(rd_list_get(fields, rd_i64(6)), 0.5);
    number(rd_list_get(fields, rd_i64(7)), -0.0);
    invalid(rd_list_get(fields, rd_i64(8)));
    return 0;
}
