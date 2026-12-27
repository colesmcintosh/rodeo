components += cached_driver
$(out)/test-cached_driver: tests/cached_driver_trace.h
$(out)/test-cached_driver: CPPFLAGS += -include tests/cached_driver_trace.h
$(out)/test-cached_driver: driver.c cache.c cache_key.c toolchain.c
$(out)/test-cached_driver: driver.h cache.h cache_key.h toolchain.h internal/sha256.h
$(out)/test-cached_driver $(out)/test-driver: internal/driver.h
$(out)/test-cached_driver $(out)/test-cache: internal/cache.h

# Darwin hides mkdtemp under the test's strict feature set. Exercise the
# intermittent concurrent cold build on that platform with 16 fresh caches.
ifeq ($(shell uname -s),Darwin)
$(out)/test-cached_driver: CPPFLAGS += -D_DARWIN_C_SOURCE -DRDC_CACHED_DRIVER_ROUNDS=16
endif
