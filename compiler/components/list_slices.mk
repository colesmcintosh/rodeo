.PHONY: test-list-slices $(out)/list-slices
all: $(out)/list-slices
test: test-list-slices
test-list-slices: $(out)/list-slices
	$<

$(out)/list-slices: ../crates/rodeo/tests/list_slices.c $(out)/runtime.o
	$(compile) $^ -pthread -lm $(LDFLAGS) $(LDLIBS) -o $@
