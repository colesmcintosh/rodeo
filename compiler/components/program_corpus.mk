# The Rust parser oracle independently checks this same transcript digest.
program_expected := ../crates/rodeo/tests/c_expr/program.sha256

.PHONY: test-program-corpus
test: test-program-corpus
test-program-corpus: $(out)/program-dump
	sh tests/program_corpus.sh "$<" "$(program_expected)" $(sha256)
