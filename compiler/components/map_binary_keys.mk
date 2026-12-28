.PHONY: test-map-binary-keys $(out)/map-binary-keys
all: $(out)/map-binary-keys
test: test-map-binary-keys
test-map-binary-keys: $(out)/map-binary-keys
	$<

$(out)/map-binary-keys: ../crates/rodeo/tests/map_binary_keys.c $(out)/runtime.o
	$(compile) $^ -pthread -lm $(LDFLAGS) $(LDLIBS) -o $@
