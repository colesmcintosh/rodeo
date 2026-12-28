.PHONY: test-json-diagnostics $(out)/json-diagnostics
all: $(out)/json-diagnostics
test: test-json-diagnostics
test-json-diagnostics: $(out)/json-diagnostics
	$<

$(out)/json-diagnostics: ../crates/rodeo/tests/json_diagnostics.c $(out)/runtime.o
	$(compile) $^ -pthread -lm $(LDFLAGS) $(LDLIBS) -o $@
