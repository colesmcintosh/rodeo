.PHONY: test-float-fields $(out)/float-fields
all: $(out)/float-fields
test: test-float-fields
test-float-fields: $(out)/float-fields
	$<

$(out)/float-fields: ../crates/rodeo/tests/float_fields.c $(out)/runtime.o
	$(compile) $^ -pthread -lm $(LDFLAGS) $(LDLIBS) -o $@
