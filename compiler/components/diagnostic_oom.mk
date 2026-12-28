helpers += diagnostic_oom.c

.PHONY: test-diagnostic-oom
test: test-diagnostic-oom
test-diagnostic-oom: diagnostic.c diagnostic.h lexer.h tests/diagnostic_oom.c | $(out)
	$(compile) -Dmalloc=test_malloc -Drealloc=test_realloc -c diagnostic.c -o $(out)/diagnostic-oom.o
	$(compile) tests/diagnostic_oom.c $(out)/diagnostic-oom.o $(LDFLAGS) $(LDLIBS) -o $(out)/diagnostic-oom
	$(out)/diagnostic-oom
