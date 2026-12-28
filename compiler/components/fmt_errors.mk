# Binary stderr of e7d86308 fmt for the invalid inputs in fmt_file.py.
fmt_errors_sha256 := 0e9bc89aa14a96fcc92a5a4d84eda26b939436b9097bcf6fae0ac295df3b0270

.PHONY: test-fmt-errors
test: test-fmt-errors
test-fmt-errors: test-file-formatting
	sh tests/fmt_errors.sh "$(abspath $(out))/fmt-file" $(fmt_errors_sha256) $(sha256)
