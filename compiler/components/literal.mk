components += literal
helpers += literal_probe.c

literal_base := $(block_parser) program.c types.c types.h snap.c snap.h
literal_deps := $(literal_base) fmt.c fmt.h internal/fmt.h
$(out)/test-literal: $(literal_deps)
$(out)/test-fmt $(out)/test-fmt_file test-formatting test-file-formatting: internal/fmt.h

.PHONY: test-literal-extras
test: test-literal-extras
test-literal-extras: $(literal_deps) literal.c literal.h tests/literal.c tests/literal_probe.c $(out)/snap-writer | $(out)
	$(compile) $(filter %.c,$(literal_deps)) literal.c tests/literal_probe.c $(LDFLAGS) $(LDLIBS) -o $(out)/literal_probe
	$(out)/snap-writer $(out)/literal.bin
	$(out)/literal_probe 'struct Fixture { value: !E } enum E { Some(n: f64) }' result < $(out)/literal.bin > $(out)/literal.out
	printf '%s' 'Fixture { value: Ok(value: Some(n: 1.5)) }' | cmp - $(out)/literal.out
	set -e; for unit in fmt literal; do \
		$(compile) -Dmalloc=test_malloc -Drealloc=test_realloc -c $$unit.c -o $(out)/literal-$$unit.o; \
	done
	$(compile) -DTEST_ALLOC $(filter %.c,$(literal_base)) tests/literal.c $(out)/literal-fmt.o $(out)/literal-literal.o $(LDFLAGS) $(LDLIBS) -o $(out)/literal-alloc
	$(out)/literal-alloc
