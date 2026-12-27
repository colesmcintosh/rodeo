helpers += sha256.c

.PHONY: test-sha256
test: test-sha256
test-sha256: internal/sha256.h tests/sha256.c cache_key.c cache_key.h tests/cache_key.c | $(out)
	$(compile) tests/sha256.c $(LDFLAGS) $(LDLIBS) -o $(out)/sha256
	$(out)/sha256
	$(compile) -DRDC_SHA256_PORTABLE tests/sha256.c $(LDFLAGS) $(LDLIBS) -o $(out)/sha256-portable
	$(out)/sha256-portable
	$(compile) -DRDC_SHA256_PORTABLE cache_key.c tests/cache_key.c $(LDFLAGS) $(LDLIBS) -o $(out)/cache-key-portable
	$(out)/cache-key-portable
