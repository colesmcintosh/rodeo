.PHONY: test-json-number-range $(out)/json-number-range
all: $(out)/json-number-range
test: test-json-number-range
test-json-number-range: $(out)/json-number-range
	$<

$(out)/json-number-range: ../crates/rodeo/tests/json_number_range.c $(out)/runtime.o
	$(compile) $^ -pthread -lm $(LDFLAGS) $(LDLIBS) -o $@
