components += repl_input
helpers += repl_input_probe.c

repl_input_deps := $(block_parser) program.c repl_parse.c repl_parse.h diagnostic.c diagnostic.h
repl_input_sources := $(filter %.c,$(repl_input_deps)) repl_input.c
$(out)/test-repl_input: $(repl_input_deps)

.PHONY: test-repl-input
test: test-repl-input
test-repl-input: $(repl_input_deps) repl_input.c repl_input.h tests/repl_input.c tests/repl_input_probe.c | $(out)
	$(compile) $(repl_input_sources) tests/repl_input_probe.c $(LDFLAGS) $(LDLIBS) -o $(out)/repl_input_probe
	printf '1 + 2\n' | $(out)/repl_input_probe > $(out)/repl-expr.out
	grep -qx Expr $(out)/repl-expr.out
	rc=0; printf 'return\n' | $(out)/repl_input_probe > $(out)/repl-error.out || rc=$$?; test "$$rc" = 1
	grep -qx Stmt $(out)/repl-error.out
	grep -q '"code": "E0502"' $(out)/repl-error.out
	set -e; for src in $(repl_input_sources); do \
		$(compile) -Dmalloc=test_malloc -Drealloc=test_realloc -c $$src -o $(out)/input-$${src%.c}.o; \
	done
	$(compile) -DTEST_ALLOC $(addprefix $(out)/input-,$(repl_input_sources:.c=.o)) tests/repl_input.c $(LDFLAGS) $(LDLIBS) -o $(out)/repl-input-alloc
	$(out)/repl-input-alloc
