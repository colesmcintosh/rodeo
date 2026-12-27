checker_deps += builtins.c builtins.h program.c
helpers += collect.c check_dump.c

.PHONY: test-collect
test: test-collect
test-collect: $(checker_deps) check.c check.h tests/collect.c | $(out)
	$(compile) $(filter %.c,$^) $(LDFLAGS) $(LDLIBS) -o $(out)/test-collect
	$(out)/test-collect
	set -e; for unit in scopes check; do \
		$(compile) -Dmalloc=test_malloc -Drealloc=test_realloc -c $$unit.c -o $(out)/collect-$$unit.o; \
	done
	$(compile) -DRDC_TEST_ALLOC $(filter-out scopes.c check.c,$(filter %.c,$^)) \
		$(out)/collect-scopes.o $(out)/collect-check.o $(LDFLAGS) $(LDLIBS) -o $(out)/collect-oom
	$(out)/collect-oom
