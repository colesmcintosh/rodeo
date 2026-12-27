components += repl_parse
helpers += repl_dump.c repl_alloc.c

$(out)/test-repl_parse: $(block_parser) program.c
$(out)/program-dump: tests/program_dump.h

.PHONY: test-repl-parser
test: test-repl-parser
test-repl-parser: $(block_parser) program.c repl_parse.c repl_parse.h tests/repl_dump.c tests/repl_alloc.c tests/program_dump.h tests/block_dump.h tests/ast_dump.h | $(out)
	$(compile) $(filter %.c,$(block_parser)) program.c repl_parse.c tests/repl_dump.c $(LDFLAGS) $(LDLIBS) -o $(out)/repl-dump
	printf '1 + 2\n' | $(out)/repl-dump > $(out)/repl-parse.out
	grep -qx '0 0 Stmt' $(out)/repl-parse.out
	set -e; for unit in expr block program repl_parse; do \
		$(compile) -Dmalloc=rdc_test_malloc -c $$unit.c -o $(out)/repl-$$unit.o; \
	done
	$(compile) lexer.c tests/repl_alloc.c $(addprefix $(out)/repl-,expr.o block.o program.o repl_parse.o) $(LDFLAGS) $(LDLIBS) -o $(out)/repl-alloc
	$(out)/repl-alloc
