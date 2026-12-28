.PHONY: test-signed-division $(out)/signed-division
all: $(out)/signed-division
test: test-signed-division
test-signed-division: $(out)/signed-division
	$<

$(out)/signed-division: ../crates/rodeo/tests/signed_division.c $(out)/runtime.o
	$(compile) $^ -pthread -lm $(LDFLAGS) $(LDLIBS) -o $@
