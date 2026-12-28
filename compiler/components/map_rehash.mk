.PHONY: test-map-rehash $(out)/map-rehash
all: $(out)/map-rehash
test: test-map-rehash
test-map-rehash: $(out)/map-rehash
	$<

$(out)/map-rehash: ../crates/rodeo/tests/map_rehash.c $(out)/runtime.o
	$(compile) $^ -pthread -lm $(LDFLAGS) $(LDLIBS) -o $@
