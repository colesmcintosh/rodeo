components += optimizer_sort
helpers += sort_probe.c

$(out)/test-optimizer_sort: $(block_parser) program.c

.PHONY: test-optimizer_sort-extras
test: test-optimizer_sort-extras
test-optimizer_sort-extras: $(block_parser) program.c optimizer_sort.c optimizer_sort.h tests/optimizer_sort.c tests/sort_probe.c | $(out)
	$(compile) $(filter %.c,$(block_parser)) program.c optimizer_sort.c tests/sort_probe.c $(LDFLAGS) $(LDLIBS) -o $(out)/sort_probe
	$(out)/sort_probe 'fn key(x: i64) -> i64 { return x } fn f(xs: [i64]) -> void { xs.sort_by(key) }' > $(out)/sort.out
	printf C | cmp - $(out)/sort.out
	set -e; for unit in lexer expr block program optimizer_sort; do \
		$(compile) -Dmalloc=sort_test_malloc -Drealloc=sort_test_realloc -c $$unit.c -o $(out)/sort-$$unit.o; \
	done
	$(compile) -DRDC_SORT_ALLOC_TEST $(addprefix $(out)/sort-,lexer.o expr.o block.o program.o optimizer_sort.o) tests/optimizer_sort.c $(LDFLAGS) $(LDLIBS) -o $(out)/sort-alloc
	$(out)/sort-alloc
