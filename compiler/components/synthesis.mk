.PHONY: test-synthesis $(out)/test-synthesis
all: $(out)/test-synthesis
test: test-synthesis

$(out)/test-session $(out)/test-synthesis: session/buffer.h session/test_input.h
$(out)/test-synthesis: $(block_parser) program.c types.c types.h session/session.c session/session.h \
                       session/synthesis.c session/synthesis.h session/synthesis_test.c \
                       tests/block_dump.h tests/ast_dump.h | $(out)
	$(compile) $(filter %.c,$^) $(LDFLAGS) $(LDLIBS) -o $@

test-synthesis: $(out)/test-synthesis
	$<
