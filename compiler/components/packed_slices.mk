.PHONY: test-packed-slices
test: test-packed-slices

# Count arena blocks in the runtime only, without timing the copy.
test-packed-slices: $(runtime)/rodeo_rt.c $(runtime)/rodeo_rt.h ../crates/rodeo/tests/packed_slices.c | $(out)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -pthread -Dmalloc=slice_malloc -c $< -o $(out)/packed-slices-rt.o
	$(compile) ../crates/rodeo/tests/packed_slices.c $(out)/packed-slices-rt.o -pthread -lm $(LDFLAGS) $(LDLIBS) -o $(out)/packed-slices
	$(out)/packed-slices
