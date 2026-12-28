#include "../runtime/rodeo_rt.h"

#include <assert.h>
#include <math.h>
#include <string.h>

static int64_t convert(double value) {
    return rd_as_i64(rd_i64_from_f64(rd_f64(value)));
}

int main(int argc, char **argv) {
    rd_init(argc, argv);
    if (argc == 1) {
        assert(convert(-0x1p63) == INT64_MIN);
        assert(convert(0x1.fffffffffffffp62) == INT64_MAX - 1023);
        assert(convert(-3.75) == -3);
        assert(convert(3.75) == 3);
        assert(convert(-0.0) == 0);
        return 0;
    }
    if (strcmp(argv[1], "high") == 0) convert(0x1p63);
    else if (strcmp(argv[1], "low") == 0) convert(-0x1.0000000000001p63);
    else if (strcmp(argv[1], "inf") == 0) convert(INFINITY);
    else if (strcmp(argv[1], "neg-inf") == 0) convert(-INFINITY);
    else if (strcmp(argv[1], "nan") == 0) convert(NAN);
    return 2; /* Each invalid conversion must abort before returning. */
}
