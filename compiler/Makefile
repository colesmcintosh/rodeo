CC ?= cc
CFLAGS ?= -O2
strict = -std=c11 -Wall -Wextra -Wpedantic -Werror -UNDEBUG
out = ../target/c11

# Any part of a component requires the full source, header and test trio.
sources := $(wildcard *.c *.h)
checks := $(filter-out dump.c,$(notdir $(wildcard tests/*.c)))
components := $(sort lexer $(basename $(sources) $(checks:expr_dump.c=expr.c)))
tests := $(addprefix test-,$(components))
binaries := $(addprefix $(out)/,$(tests))

probes := $(out)/lex $(if $(filter expr,$(components)),$(out)/expr-dump)

.PHONY: all test lex $(tests) $(binaries) $(probes)
all: $(probes) $(binaries)
lex: $(out)/lex

test: $(probes) $(tests)
	$(out)/lex < ../examples/hello.rodeo > /dev/null
ifneq ($(filter expr,$(components)),)
	$(out)/expr-dump 'a + b * c' > /dev/null
endif

$(out)/lex: lexer.c lexer.h tests/dump.c
$(out)/expr-dump: expr.c expr.h tests/expr_dump.c
$(out)/test-expr $(out)/expr-dump: lexer.c lexer.h
$(out)/test-builtins: types.c types.h

$(binaries): $(out)/test-%: %.c %.h tests/%.c
$(binaries) $(probes): | $(out)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(strict) $(filter %.c,$^) $(LDFLAGS) $(LDLIBS) -o $@

# Diagnostic fixtures include binary data. Keep stdout out of CI logs.
$(tests): test-%: $(out)/test-%
	$< > $<.out

$(out):
	mkdir -p $@
