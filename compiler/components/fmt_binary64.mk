# Canonical output from e7d86308 fmt for the c_fmt.rs binary64 corpus.
# For each biased exponent 1, 2, 10, 900, 1023, 1073, 1200 and 2046,
# the three lines are the predecessor, power of two and successor.
.PHONY: test-fmt-binary64
test: test-fmt-binary64
test-fmt-binary64: test-formatting
	$(out)/fmt < tests/fmt_binary64.rodeo > $(out)/binary64.out 2> $(out)/binary64.err
	test ! -s $(out)/binary64.err
	cmp tests/fmt_binary64.rodeo $(out)/binary64.out
