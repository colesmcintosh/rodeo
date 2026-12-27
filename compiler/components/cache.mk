components += cache
$(out)/test-cache: cache_key.h internal/sha256.h
$(out)/test-cache_key: internal/sha256.h
# Darwin hides mkdtemp under the cache test's strict POSIX feature set.
ifeq ($(shell uname -s),Darwin)
$(out)/test-cache: CPPFLAGS += -D_DARWIN_C_SOURCE
endif
