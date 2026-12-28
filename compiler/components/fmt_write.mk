helpers += fmt_write.c

.PHONY: test-fmt-write
test: test-fmt-write
test-fmt-write: test-file-formatting
	$(compile) -Dfwrite=test_fwrite -Dfclose=test_fclose -c fmt_file.c -o $(out)/fmt-write.o
	$(compile) $(filter-out fmt_file.c,$(fmt_file_sources)) tests/fmt_write.c $(out)/fmt-write.o $(LDFLAGS) $(LDLIBS) -o $(out)/fmt-write
	set -e; dir=$$(mktemp -d $(out)/write.XXXXXXXX); \
	trap 'rm -rf "$$dir"' EXIT; \
	$(out)/fmt-write "$$dir/input.rodeo"
