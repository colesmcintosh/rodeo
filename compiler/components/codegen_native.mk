components += codegen_native
helpers += codegen_native_probe.c

# The scalar tests include codegen.c for the internal float printer.
scalar_deps := $(block_parser) program.c optimizer_native.c optimizer_native.h codegen.h
$(out)/test-codegen_native: $(scalar_deps) | codegen.c

.PHONY: test-native-scalar
test: test-native-scalar
test-native-scalar: $(scalar_deps) codegen.c codegen_native.c codegen_native.h tests/codegen_native.c tests/codegen_native_probe.c $(out)/runtime.o | $(out)
	$(compile) $(filter %.c,$(scalar_deps)) codegen_native.c tests/codegen_native_probe.c $(LDFLAGS) $(LDLIBS) -o $(out)/scalar-probe
	$(compile) -Drealloc=test_realloc -c codegen_native.c -o $(out)/scalar-alloc.o
	$(compile) -DRDC_SCALAR_ALLOC_TEST $(filter %.c,$(scalar_deps)) tests/codegen_native.c $(out)/scalar-alloc.o $(LDFLAGS) $(LDLIBS) -o $(out)/scalar-alloc
	$(out)/scalar-alloc
	set -e; for expr in '-x' 'x / y' 'x % y'; do \
		$(out)/scalar-probe "fn edge(x: i64, y: i64) -> i64 { return $$expr }" > $(out)/scalar-body; \
		grep -qx '@edge native' $(out)/scalar-body; \
		printf '%s\n' '#include "rodeo_rt.h"' 'static int64_t edge(int64_t _nv_x, int64_t _nv_y) {' '    (void)_nv_y;' > $(out)/scalar-edge.c; \
		sed '1d' $(out)/scalar-body >> $(out)/scalar-edge.c; \
		printf '%s\n' '}' 'int main(int argc, char **argv) {' '    rd_init(argc, argv);' \
			'    volatile int64_t low = INT64_MIN, minus_one = -1;' '    rd_print(rd_i64(edge(low, minus_one)));' '}' >> $(out)/scalar-edge.c; \
		$(compile) -I$(runtime) $(out)/scalar-edge.c $(out)/runtime.o -pthread -lm $(LDFLAGS) $(LDLIBS) -o $(out)/scalar-edge; \
		rc=0; $(out)/scalar-edge > $(out)/scalar.out 2> $(out)/scalar.err || rc=$$?; \
		test "$$rc" = 1; test ! -s $(out)/scalar.out; \
		printf 'error: integer overflow\n' | cmp - $(out)/scalar.err; \
	done
