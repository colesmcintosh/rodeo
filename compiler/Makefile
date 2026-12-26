CC ?= cc
CFLAGS ?= -O2
strict = -std=c11 -Wall -Wextra -Wpedantic -Werror -UNDEBUG
out = ../target/c11

# Any part of a component requires the full source, header and test trio.
sources := $(wildcard *.c *.h)
checks := $(filter-out tests/dump.c,$(wildcard tests/*.c))
components := $(sort lexer $(basename $(sources) $(notdir $(checks))))
tests := $(addprefix test-,$(components))
binaries := $(addprefix $(out)/,$(tests))

.PHONY: all test lex $(tests) $(binaries)
all: lex $(binaries)

test: lex $(tests)
	$(out)/lex < ../examples/hello.rodeo > /dev/null

lex: lexer.c lexer.h tests/dump.c | $(out)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(strict) lexer.c tests/dump.c $(LDFLAGS) $(LDLIBS) -o $(out)/lex

$(binaries): $(out)/test-%: %.c %.h tests/%.c | $(out)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(strict) $*.c tests/$*.c $(LDFLAGS) $(LDLIBS) -o $@

# Diagnostic fixtures include binary data. Keep stdout out of CI logs.
$(tests): test-%: $(out)/test-%
	$< > $<.out

$(out):
	mkdir -p $@
