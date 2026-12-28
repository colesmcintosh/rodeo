.PHONY: test-sort-key-ties $(out)/sort-key-ties
all: $(out)/sort-key-ties
test: test-sort-key-ties
test-sort-key-ties: $(out)/sort-key-ties
	$<

$(out)/sort-key-ties: ../crates/rodeo/tests/sort_key_ties.c $(out)/runtime.o
	$(compile) $^ -pthread -lm $(LDFLAGS) $(LDLIBS) -o $@
