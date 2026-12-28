.PHONY: test-float-to-int $(out)/float-to-int
all: $(out)/float-to-int
test: test-float-to-int
test-float-to-int: $(out)/float-to-int
	$<
	set -e; for input in high low inf neg-inf nan; do \
		rc=0; $< "$$input" > $(out)/float-to-int.out 2> $(out)/float-to-int.err || rc=$$?; \
		test "$$rc" = 1; test ! -s $(out)/float-to-int.out; \
		printf 'error: integer overflow\n' | cmp - $(out)/float-to-int.err; \
	done

$(out)/float-to-int: ../crates/rodeo/tests/float_to_int.c $(out)/runtime.o
	$(compile) $^ -pthread -lm $(LDFLAGS) $(LDLIBS) -o $@
