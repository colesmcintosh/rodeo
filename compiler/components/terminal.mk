# The adapter is opt-in. Its probe only dispatches loop-owned commands.
.PHONY: test-terminal $(out)/test-terminal
all: $(out)/test-terminal
test: test-terminal
$(out)/test-terminal: repl.c repl.h lexer.h terminal/terminal.c terminal/terminal.h terminal/test.c | $(out)
	$(compile) $(filter %.c,$^) $(LDFLAGS) $(LDLIBS) -o $@

test-terminal: $(out)/test-terminal
	printf ':quit\n' | $< > $(out)/terminal-pipe.out
	test ! -s $(out)/terminal-pipe.out
	printf '{}\n:quit\n' | $< --json > $(out)/terminal-json.out
	grep -Fq '"code":"E0504"' $(out)/terminal-json.out
