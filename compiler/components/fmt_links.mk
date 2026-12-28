.PHONY: test-fmt-links
test: test-fmt-links
test-fmt-links: test-file-formatting
	sh tests/fmt_links.sh "$(abspath $(out))/fmt-file"
