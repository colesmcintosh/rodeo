CC ?= cc
CFLAGS ?= -O2
strict = -std=c11 -Wall -Wextra -Wpedantic -Werror -UNDEBUG
out = ../target/c11

# Any part of a component requires the full source, header and test trio.
required := block diagnostic driver expr lexer types
sources := $(filter-out parser_internal.h,$(wildcard *.c *.h))
checks := $(filter-out dump.c expr_dump.c block_dump.c,$(notdir $(wildcard tests/*.c)))
components := $(sort $(required) $(basename $(sources) $(checks)))
tests := $(addprefix test-,$(components))
binaries := $(addprefix $(out)/,$(tests))

probes := $(out)/lex $(out)/expr-dump $(out)/block-dump

.PHONY: all test lex $(tests) $(binaries) $(probes)
all: $(probes) $(binaries)
lex: $(out)/lex

test: $(probes) $(tests)
	$(out)/lex < ../examples/hello.rodeo > /dev/null
	$(out)/expr-dump 'a + b * c' > /dev/null
	$(out)/block-dump '{ return a + b }' > /dev/null
ifneq ($(wildcard embed),)
	cd .. && sh compiler/embed/test.sh
endif

$(out)/lex: lexer.c lexer.h tests/dump.c
$(out)/expr-dump: expr.c expr.h tests/expr_dump.c
$(out)/block-dump: block.c block.h tests/block_dump.c
$(out)/test-block $(out)/block-dump: expr.c expr.h
$(out)/test-expr $(out)/expr-dump $(out)/test-block $(out)/block-dump: lexer.c lexer.h parser_internal.h
$(out)/expr-dump $(out)/block-dump: tests/ast_dump.h
$(out)/test-builtins: types.c types.h

$(binaries): $(out)/test-%: %.c %.h tests/%.c
$(binaries) $(probes): | $(out)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(strict) $(filter %.c,$^) $(LDFLAGS) $(LDLIBS) -o $@

# SHA-256 of the binary stdout from tests/diagnostic.rs.
diagnostic_sha256 := 44eea9517085d16021ab45b4ebc82d3bc9e00181d7b76d0a8ecd573b45d72edd
sha256 = $(shell command -v sha256sum >/dev/null && echo sha256sum || echo shasum -a 256)
verify-diagnostic = printf '%s  %s\n' $(diagnostic_sha256) $<.out | $(sha256) -c -
verify-builtins = cmp tests/builtins.expected $<.out

# Keep binary data out of CI logs. Verify fixture output after a successful run.
$(tests): test-%: $(out)/test-%
	$< > $<.out
	$(verify-$*)

$(out):
	mkdir -p $@
