components += optimizer_interp optimizer_uses

$(out)/test-optimizer_uses: $(block_parser)
$(out)/test-optimizer_stream $(out)/test-optimizer_interp: optimizer_uses.c optimizer_uses.h
$(out)/test-optimizer_interp: $(stream_deps)

# The shared walk now owns the stream table allocation. Link an injected
# copy only into the existing stream failure test.
.PHONY: $(out)/stream-uses.o
$(out)/stream-uses.o: optimizer_uses.c optimizer_uses.h | $(out)
	$(compile) -Drealloc=rdc_test_realloc -c $< -o $@
$(out)/stream-oom: $(out)/stream-uses.o
$(out)/stream-oom: override LDLIBS += $(out)/stream-uses.o

.PHONY: test-interpolation
test: test-interpolation
test-interpolation: $(out)/test-optimizer_interp
	$< 'fn main() -> void { let piece: str = "P{7}" }' > $(out)/interp.out
	printf D | cmp - $(out)/interp.out
	$(compile) -Dmalloc=test_malloc -Drealloc=test_realloc -c optimizer_uses.c -o $(out)/interp-uses.o
	$(compile) -Dmalloc=test_malloc -Drealloc=test_realloc -c optimizer_interp.c -o $(out)/interp-injected.o
	$(compile) -DRDC_INTERP_ALLOC_TEST $(filter %.c,$(block_parser)) program.c tests/optimizer_interp.c $(out)/interp-uses.o $(out)/interp-injected.o $(LDFLAGS) $(LDLIBS) -o $(out)/interp-alloc
	$(out)/interp-alloc
