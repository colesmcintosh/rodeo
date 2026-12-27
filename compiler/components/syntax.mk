components += syntax fmt_file
helpers += fmt_file_probe.c fmt_file_alloc.c

syntax_deps := $(block_parser) program.c diagnostic.c diagnostic.h
fmt_file_deps := $(syntax_deps) syntax.c syntax.h fmt.c fmt.h
fmt_file_sources := $(filter %.c,$(fmt_file_deps)) fmt_file.c
$(out)/test-syntax: $(syntax_deps)
$(out)/test-fmt_file: $(fmt_file_deps)

.PHONY: test-file-formatting
test: test-file-formatting
test-file-formatting: $(fmt_file_deps) fmt_file.c fmt_file.h tests/fmt_file_probe.c tests/fmt_file_alloc.c | $(out)
	$(compile) $(fmt_file_sources) tests/fmt_file_probe.c $(LDFLAGS) $(LDLIBS) -o $(out)/fmt-file
	set -e; for src in $(fmt_file_sources); do \
		$(compile) -Dmalloc=rdc_test_malloc -Drealloc=rdc_test_realloc -c $$src -o $(out)/file-$${src%.c}.o; \
	done
	$(compile) $(addprefix $(out)/file-,$(fmt_file_sources:.c=.o)) tests/fmt_file_alloc.c $(LDFLAGS) $(LDLIBS) -o $(out)/fmt-file-alloc
	cd $(out) && ./fmt-file-alloc
	printf 'fn f()->T{return x}' > $(out)/file.rodeo
	$(out)/fmt-file $(out)/file.rodeo
	printf 'fn f() -> T {\n    return x\n}\n' | cmp - $(out)/file.rodeo
	printf 'struct S { x T }' > $(out)/file.rodeo
	rc=0; $(out)/fmt-file $(out)/file.rodeo 2> $(out)/file.err || rc=$$?; test "$$rc" = 1
	grep -q E0106 $(out)/file.err
	printf 'struct S { x T }' | cmp - $(out)/file.rodeo
