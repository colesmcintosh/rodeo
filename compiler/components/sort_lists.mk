.PHONY: test-sort-lists $(out)/sort-lists
all: $(out)/sort-lists
test: test-sort-lists
test-sort-lists: $(out)/sort-lists
	$<

$(out)/sort-lists: ../crates/rodeo/tests/sort_lists.c $(out)/runtime.o
	$(compile) $^ -pthread -lm $(LDFLAGS) $(LDLIBS) -o $@
