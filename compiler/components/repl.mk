components += repl

$(out)/test-repl: lexer.h

.PHONY: test-repl-streams
test: test-repl-streams
test-repl-streams: $(out)/test-repl
	printf ':quit\n' | $< --pipe > $(out)/repl-pipe.out
	test ! -s $(out)/repl-pipe.out
	printf '{}\n:quit\n' | $< --json > $(out)/repl-json.out
	grep -Fq '"code":"E0504"' $(out)/repl-json.out
