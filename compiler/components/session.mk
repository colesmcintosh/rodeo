.PHONY: test-session $(out)/test-session
all: $(out)/test-session
test: test-session

$(out)/test-session: $(block_parser) program.c types.c types.h session/session.c session/session.h session/test.c | $(out)
	$(compile) $(filter %.c,$^) $(LDFLAGS) $(LDLIBS) -o $@

test-session: $(out)/test-session
	$<
