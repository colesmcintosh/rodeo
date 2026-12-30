.PHONY: test-fs-walk $(out)/fs-walk
all: $(out)/fs-walk
test: test-fs-walk
test-fs-walk: $(out)/fs-walk
	set -e; dir=$$(mktemp -d $(out)/walk.XXXXXXXX); \
	trap 'rm -rf "$$dir"' EXIT; \
	mkdir -p "$$dir/tree/a" "$$dir/tree/empty" "$$dir/loops/real"; \
	printf xyz > "$$dir/tree/a/z"; printf x > "$$dir/tree/a.txt"; \
	printf 'hi\n' > "$$dir/loops/real/f.txt"; \
	ln -s tree/a "$$dir/link"; \
	ln -s real "$$dir/loops/linkdir"; \
	ln -s .. "$$dir/loops/real/loop"; \
	$< "$$dir"

$(out)/fs-walk: ../crates/rodeo/tests/fs_walk.c $(out)/runtime.o
	$(compile) $^ -pthread -lm $(LDFLAGS) $(LDLIBS) -o $@
