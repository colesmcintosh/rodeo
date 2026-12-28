# Concatenated output of e7d86308 fmt in c_expr/files.txt order.
fmt_corpus_sha256 := e3b0084785024ec1208c4871cd8d6dfffe820cd85036aeac9e2b5e8a79f3322c

.PHONY: test-fmt-corpus
test: test-fmt-corpus
test-fmt-corpus: test-file-formatting
	sh tests/fmt_corpus.sh $(out)/fmt-file $(fmt_corpus_sha256) $(sha256)
