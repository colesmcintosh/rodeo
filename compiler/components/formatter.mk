components += fmt
helpers += fmt_alloc.c fmt_probe.c

$(out)/test-fmt: $(block_parser) program.c

.PHONY: test-formatting
test: test-formatting
test-formatting: fmt.c fmt.h tests/fmt_probe.c tests/fmt_alloc.c $(block_parser) program.c | $(out)
	$(compile) $(filter %.c,$(block_parser)) program.c fmt.c tests/fmt_probe.c $(LDFLAGS) $(LDLIBS) -o $(out)/fmt
	$(out)/fmt < ../examples/json_repo.rodeo > $(out)/fmt.out
	cmp ../examples/json_repo.rodeo $(out)/fmt.out
	$(out)/fmt < $(out)/fmt.out > $(out)/fmt-again.out
	cmp $(out)/fmt.out $(out)/fmt-again.out
	$(compile) -Drealloc=rdc_test_realloc -c fmt.c -o $(out)/fmt-alloc.o
	$(compile) $(filter %.c,$(block_parser)) program.c tests/fmt_alloc.c $(out)/fmt-alloc.o $(LDFLAGS) $(LDLIBS) -o $(out)/fmt-alloc
	$(out)/fmt-alloc
