components += toolchain
$(out)/test-toolchain: cache_key.h internal/sha256.h

# Darwin hides mkdtemp under the test's strict feature set.
ifeq ($(shell uname -s),Darwin)
$(out)/test-toolchain: CPPFLAGS += -D_DARWIN_C_SOURCE
endif
