checker_deps += builtins.c builtins.h program.c
helpers += collect.c check_dump.c

# The checker re-enters the lexer and parser for each interpolation.
collect_fault_units := lexer expr block scopes check
.PHONY: test-collect
test: test-collect
test-collect: $(checker_deps) check.c check.h tests/collect.c | $(out)
	$(compile) $(filter %.c,$^) $(LDFLAGS) $(LDLIBS) -o $(out)/test-collect
	$(out)/test-collect
	set -e; for unit in $(collect_fault_units); do \
		$(compile) -Dmalloc=test_malloc -Drealloc=test_realloc -Dfree=test_free -c $$unit.c -o $(out)/collect-$$unit.o; \
	done
	$(compile) -DRDC_TEST_ALLOC $(filter-out $(addsuffix .c,$(collect_fault_units)),$(filter %.c,$^)) \
		$(collect_fault_units:%=$(out)/collect-%.o) $(LDFLAGS) $(LDLIBS) -o $(out)/collect-oom
	$(out)/collect-oom

# Frozen e7d86308 checker output, including the raw diagnostic stream.
checker_sha256 := e235136ec223f3756a4f6a3558e4884e71ae51a4540aafea5cf6785c8d8393ae
.PHONY: test-check-corpus
test: test-check-corpus
test-check-corpus: $(checker_deps) check.c check.h tests/check_dump.c | $(out)
	$(compile) $(filter %.c,$^) $(LDFLAGS) $(LDLIBS) -o $(out)/check-dump
	sh tests/check_corpus.sh $(out)/check-dump $(checker_sha256) $(sha256)
