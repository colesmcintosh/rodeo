.PHONY: test-expr-corpus
test: test-expr-corpus
test-expr-corpus: $(out)/expr-dump
	sh tests/expr_corpus.sh "$<" $(sha256)
