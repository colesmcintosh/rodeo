.PHONY: test-json-paths $(out)/json-paths
all: $(out)/json-paths
test: test-json-paths
test-json-paths: $(out)/json-paths
	$<

$(out)/json-paths: ../crates/rodeo/tests/json_paths.c $(out)/runtime.o
	$(compile) $^ -pthread -lm $(LDFLAGS) $(LDLIBS) -o $@
