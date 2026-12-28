helpers += block_bodies.c

.PHONY: test-block-corpus
test: test-block-corpus
test-block-corpus: $(out)/block-dump $(block_parser) program.c tests/block_bodies.c
	$(compile) $(filter %.c,$^) $(LDFLAGS) $(LDLIBS) -o $(out)/block-bodies
	sh tests/block_corpus.sh "$<" "$(abspath $(out))/block-bodies" $(sha256)
