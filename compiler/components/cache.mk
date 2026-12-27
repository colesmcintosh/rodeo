components += cache
$(out)/test-cache: cache_key.h internal/sha256.h
$(out)/test-cache_key: internal/sha256.h
# Darwin hides mkdtemp and O_NOFOLLOW under the strict POSIX feature set.
ifeq ($(shell uname -s),Darwin)
$(out)/test-cache test-cache-lock: CPPFLAGS += -D_DARWIN_C_SOURCE
endif

helpers += cache_lock.c
.PHONY: test-cache-lock
test: test-cache-lock
test-cache-lock: tests/cache_lock.c cache.c cache.h cache_key.h internal/cache.h internal/sha256.h | $(out)
	$(compile) tests/cache_lock.c $(LDFLAGS) $(LDLIBS) -o $(out)/cache-lock
	dir=$$(mktemp -d "$(out)/locks.XXXXXXXX") || exit 1; \
	trap 'rm -rf "$$dir"' EXIT; \
	(cd "$$dir" && ../cache-lock)
