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

# Frozen checker corpus output, including the raw diagnostic stream.
checker_sha256 := 43fc2ae1530d749cee50216759c74db892d9deea371604e7d835ace328514f1b
.PHONY: test-check-corpus
test: test-check-corpus
test-check-corpus: $(checker_deps) check.c check.h tests/check_dump.c | $(out)
	$(compile) $(filter %.c,$^) $(LDFLAGS) $(LDLIBS) -o $(out)/check-dump
	sh tests/check_corpus.sh $(out)/check-dump $(checker_sha256) $(sha256)
