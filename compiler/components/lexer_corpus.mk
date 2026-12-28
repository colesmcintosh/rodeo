helpers += lexer_cases.c

# Pin the original c_lexer.rs fixture bytes separately: all invalid UTF-8
# sequences produce the same E0403 dump. The second digest covers all dumps.
lexer_inputs_sha256 := 1532c0a5ea91b9fec6f1a43668812f00f0e3aaedf8ab38c46e2e8ede83eba165
lexer_dump_sha256 := fe3bef447c13d5a783a9be23027700140a351a1e0ca462e9d6a96a58f4153948

.PHONY: test-lexer-corpus
test: test-lexer-corpus
test-lexer-corpus: tests/lexer_cases.c $(out)/lex
	$(compile) $< $(LDFLAGS) $(LDLIBS) -o $(out)/lexer-cases
	sh tests/lexer_corpus.sh $(out)/lex "$(abspath $(out))/lexer-cases" \
		$(lexer_inputs_sha256) $(lexer_dump_sha256) $(sha256)
