#include "../runtime/rodeo_rt.h"

#include <assert.h>

/* Valid neighbors of the MIN / -1 overflow case must still succeed.
 * The remainder follows the dividend, even for negative divisors. */
static void check(int64_t a, int64_t b, int64_t quotient, int64_t remainder) {
    RdVal q = rd_div(rd_i64(a), rd_i64(b));
    RdVal r = rd_rem(rd_i64(a), rd_i64(b));
    assert(q.tag == RD_I64 && q.as.i == quotient);
    assert(r.tag == RD_I64 && r.as.i == remainder);
}

int main(int argc, char **argv) {
    rd_init(argc, argv);
    check(7, 3, 2, 1);
    check(-7, 3, -2, -1);
    check(7, -3, -2, 1);
    check(-7, -3, 2, -1);
    check(INT64_MIN, 1, INT64_MIN, 0);
    check(INT64_MIN + 1, -1, INT64_MAX, 0);
    check(INT64_MIN, -3, INT64_C(3074457345618258602), -2);
    check(INT64_MIN, INT64_MAX, -1, -1);
    check(INT64_MIN, INT64_MIN, 1, 0);
    check(INT64_MAX, INT64_MIN, 0, INT64_MAX);
    check(-1, INT64_MIN, 0, -1);
    check(0, INT64_MIN, 0, 0);
    return 0;
}
