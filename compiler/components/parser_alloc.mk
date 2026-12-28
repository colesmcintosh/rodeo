helpers += parser_alloc.c

# Redirect allocations only in these private objects. The test uses libc directly.
parser_alloc_objects := $(addprefix $(out)/fault-,lexer.o expr.o block.o program.o)
$(parser_alloc_objects): $(out)/fault-%.o: %.c $(filter %.h,$(block_parser)) | $(out)
	$(compile) -Dmalloc=fault_malloc -Drealloc=fault_realloc -Dfree=fault_free -c $< -o $@

$(out)/parser-alloc: tests/parser_alloc.c $(parser_alloc_objects)
	$(compile) $^ $(LDFLAGS) $(LDLIBS) -o $@

.PHONY: test-lexer-oom test-parser-oom $(out)/parser-alloc $(parser_alloc_objects)
test: test-lexer-oom test-parser-oom
test-lexer-oom: $(out)/parser-alloc
	$< lexer
test-parser-oom: $(out)/parser-alloc
	$< parser
