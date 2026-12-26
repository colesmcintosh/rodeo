CC ?= cc
CFLAGS ?= -O2
strict = -std=c11 -Wall -Wextra -Wpedantic -Werror -UNDEBUG
compile = $(CC) $(CPPFLAGS) $(CFLAGS) $(strict)
out = ../target/c11
runtime = ../crates/rodeo/runtime

# Register each suite here. Helpers have their own build and run rules below.
components := block builtins cache_key check cli codegen diagnostic driver expr lexer \
              methods optimizer_stream program scopes snap types
helpers := dump.c expr_dump.c block_dump.c program_dump.c codegen_dump.c snap_dump.c snap_writer.c
components += codegen_native
helpers += codegen_native_probe.c
components += optimizer_native
helpers += native_probe.c
sources := $(addsuffix .c,$(components))
registered := $(sources) $(components:%=%.h) parser_internal.h block_internal.h \
              $(addprefix tests/,$(sources) $(helpers))
unregistered := $(filter-out $(registered),$(wildcard *.c *.h tests/*.c))
ifneq ($(unregistered),)
$(error Register these files in compiler/Makefile: $(unregistered))
endif
tests := $(addprefix test-,$(components) dispatch)
binaries := $(addprefix $(out)/,$(tests))
probes := $(addprefix $(out)/,lex expr-dump block-dump program-dump codegen-dump snap-dump)
tools := $(out)/check-oom $(out)/stream-oom $(out)/scopes-oom $(out)/snap-writer $(out)/snap-oom $(out)/snapshot-lists $(out)/runtime.o

.PHONY: all test lex test-embed test-snapshot-lists $(tests) $(binaries) $(probes) $(tools)
all: $(binaries) $(probes) $(tools)
lex: $(out)/lex

test: $(tests) $(probes) $(tools) test-embed test-snapshot-lists
	$(out)/lex < ../examples/hello.rodeo > /dev/null
	$(out)/expr-dump 'a + b * c' > /dev/null
	$(out)/block-dump '{ return a + b }' > /dev/null
	$(out)/program-dump < ../examples/json_repo.rodeo > $(out)/program.out
	test -s $(out)/program.out
	$(out)/codegen-dump 'x + y * 3' 'false && x / z == y' > $(out)/generated.c
	$(compile) -I$(runtime) $(out)/generated.c $(out)/runtime.o -pthread -lm $(LDFLAGS) $(LDLIBS) -o $(out)/generated
	$(out)/generated > $(out)/generated.out
	printf '13\nfalse\n' | cmp - $(out)/generated.out
	$(out)/test-optimizer_stream 'fn main() -> !void { for x: str in "a,b".split(",") { print(x) } }' > $(out)/stream.out
	printf 'split iterate\n' | cmp - $(out)/stream.out
	$(out)/check-oom
	$(out)/stream-oom
	$(out)/scopes-oom
	$(out)/snap-oom
	$(out)/snap-writer $(out)/snap.bin
	$(out)/snap-dump < $(out)/snap.bin > $(out)/snap.out
	printf '%s  %s\n' $(snapshot_sha256) $(out)/snap.out | $(sha256) -c -

test-embed:
	cd .. && sh compiler/embed/test.sh

test-snapshot-lists: $(out)/snapshot-lists
	file=$$(mktemp $(out)/lists.XXXXXXXX) || exit 1; \
	trap 'rm -f "$$file"' EXIT; \
	$< "$$file"

$(out)/lex: lexer.c lexer.h tests/dump.c
$(out)/expr-dump: expr.c expr.h tests/expr_dump.c
$(out)/block-dump: block.c block.h tests/block_dump.c
$(out)/program-dump: program.c program.h tests/program_dump.c
$(out)/codegen-dump: codegen.c codegen.h tests/codegen_dump.c
$(out)/snap-dump: snap.c snap.h tests/snap_dump.c
$(out)/expr-dump $(out)/block-dump $(out)/program-dump: tests/ast_dump.h
$(out)/block-dump $(out)/program-dump: tests/block_dump.h
$(out)/test-builtins $(out)/test-methods: types.c types.h
$(out)/test-scopes $(out)/scopes-oom: types.h lexer.h
$(out)/test-dispatch: cli.c cli.h experimental/dispatch.c experimental/dispatch.h experimental/test.c

# The codegen unit test includes codegen.c with an allocation failure hook.
$(out)/test-codegen: tests/codegen.c codegen.h
$(out)/test-program $(out)/program-dump: block.c block.h
block_targets := test-block block-dump test-program program-dump
$(addprefix $(out)/,$(block_targets)): block_internal.h program.h
expr_users := $(block_targets) test-codegen codegen-dump
$(addprefix $(out)/,$(expr_users)): expr.c expr.h
$(addprefix $(out)/,$(expr_users) test-expr expr-dump): lexer.c lexer.h parser_internal.h

block_parser := lexer.c lexer.h expr.c expr.h parser_internal.h block.c block.h block_internal.h program.h
checker_deps := $(block_parser) diagnostic.c diagnostic.h scopes.c scopes.h types.c types.h
stream_deps := $(block_parser) program.c
$(out)/test-check: $(checker_deps)
$(out)/test-optimizer_stream: $(stream_deps)

ordinary := $(filter-out $(out)/test-codegen $(out)/test-dispatch,$(binaries))
$(ordinary): $(out)/test-%: %.c %.h tests/%.c
$(binaries) $(probes): | $(out)
	$(compile) $(filter %.c,$^) $(LDFLAGS) $(LDLIBS) -o $@

# Keep the shared runtime on its own build flags, separate from compiler tests.
$(out)/runtime.o: $(runtime)/rodeo_rt.c $(runtime)/rodeo_rt.h | $(out)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -pthread -c $< -o $@
$(out)/snap-writer: tests/snap_writer.c
$(out)/snapshot-lists: ../crates/rodeo/tests/snapshot_lists.c
$(out)/snap-writer $(out)/snapshot-lists: $(out)/runtime.o
	$(compile) $^ -pthread -lm $(LDFLAGS) $(LDLIBS) -o $@

# Redirect allocations only in the component under test.
$(out)/check-oom: check.c check.h tests/check.c $(checker_deps) | $(out)
	$(compile) -Dmalloc=test_malloc -Drealloc=test_realloc -c check.c -o $@.o
	$(compile) -DRDC_TEST_ALLOC $(filter %.c,$(checker_deps)) tests/check.c $@.o $(LDFLAGS) $(LDLIBS) -o $@
$(out)/stream-oom: optimizer_stream.c optimizer_stream.h tests/optimizer_stream.c $(stream_deps) | $(out)
	$(compile) -Drealloc=rdc_test_realloc -c optimizer_stream.c -o $@.o
	$(compile) -DRDC_STREAM_ALLOC_TEST $(filter %.c,$(stream_deps)) tests/optimizer_stream.c $@.o $(LDFLAGS) $(LDLIBS) -o $@
$(out)/scopes-oom: scopes.c scopes.h tests/scopes.c | $(out)
	$(compile) -Drealloc=test_realloc -c scopes.c -o $(out)/scopes-oom.o
	$(compile) -DRDC_TEST_ALLOC tests/scopes.c $(out)/scopes-oom.o $(LDFLAGS) $(LDLIBS) -o $@
$(out)/snap-oom: snap.c snap.h tests/snap.c | $(out)
	$(compile) -Dmalloc=fail_alloc -c snap.c -o $(out)/snap-oom.o
	$(compile) -DFAIL_ALLOC tests/snap.c $(out)/snap-oom.o $(LDFLAGS) $(LDLIBS) -o $@

# Binary stdout from tests/diagnostic.rs and the decoded snap_writer.c fixture.
diagnostic_sha256 := 44eea9517085d16021ab45b4ebc82d3bc9e00181d7b76d0a8ecd573b45d72edd
snapshot_sha256 := 2596b1c80c01cdf4e76e30273bdb71a9e6a0b47d4e8a2eab6b39c6ac87c067de
sha256 = $(shell command -v sha256sum >/dev/null && echo sha256sum || echo shasum -a 256)
verify-diagnostic = printf '%s  %s\n' $(diagnostic_sha256) $<.out | $(sha256) -c -
verify-builtins = cmp tests/builtins.expected $<.out

# Keep binary data out of CI logs. Verify fixture output after a successful run.
$(tests): test-%: $(out)/test-%
	$< > $<.out
	$(verify-$*)

$(out):
	mkdir -p $@

# The scalar tests include codegen.c for the internal float printer.
scalar_deps := $(block_parser) program.c optimizer_native.c optimizer_native.h codegen.h
$(out)/test-codegen_native: $(scalar_deps) | codegen.c

.PHONY: test-native-scalar
test: test-native-scalar
test-native-scalar: $(scalar_deps) codegen.c codegen_native.c codegen_native.h tests/codegen_native.c tests/codegen_native_probe.c $(out)/runtime.o | $(out)
	$(compile) $(filter %.c,$(scalar_deps)) codegen_native.c tests/codegen_native_probe.c $(LDFLAGS) $(LDLIBS) -o $(out)/scalar-probe
	$(compile) -Drealloc=test_realloc -c codegen_native.c -o $(out)/scalar-alloc.o
	$(compile) -DRDC_SCALAR_ALLOC_TEST $(filter %.c,$(scalar_deps)) tests/codegen_native.c $(out)/scalar-alloc.o $(LDFLAGS) $(LDLIBS) -o $(out)/scalar-alloc
	$(out)/scalar-alloc
	set -e; for expr in '-x' 'x / y' 'x % y'; do \
		$(out)/scalar-probe "fn edge(x: i64, y: i64) -> i64 { return $$expr }" > $(out)/scalar-body; \
		grep -qx '@edge native' $(out)/scalar-body; \
		printf '%s\n' '#include "rodeo_rt.h"' 'static int64_t edge(int64_t _nv_x, int64_t _nv_y) {' '    (void)_nv_y;' > $(out)/scalar-edge.c; \
		sed '1d' $(out)/scalar-body >> $(out)/scalar-edge.c; \
		printf '%s\n' '}' 'int main(int argc, char **argv) {' '    rd_init(argc, argv);' \
			'    volatile int64_t low = INT64_MIN, minus_one = -1;' '    rd_print(rd_i64(edge(low, minus_one)));' '}' >> $(out)/scalar-edge.c; \
		$(compile) -I$(runtime) $(out)/scalar-edge.c $(out)/runtime.o -pthread -lm $(LDFLAGS) $(LDLIBS) -o $(out)/scalar-edge; \
		rc=0; $(out)/scalar-edge > $(out)/scalar.out 2> $(out)/scalar.err || rc=$$?; \
		test "$$rc" = 1; test ! -s $(out)/scalar.out; \
		printf 'error: integer overflow\n' | cmp - $(out)/scalar.err; \
	done

$(out)/test-optimizer_native: $(block_parser) program.c

.PHONY: test-optimizer_native-extras
test: test-optimizer_native-extras
test-optimizer_native-extras: $(block_parser) program.c optimizer_native.c optimizer_native.h tests/optimizer_native.c tests/native_probe.c | $(out)
	$(compile) $(filter %.c,$(block_parser)) program.c optimizer_native.c tests/native_probe.c $(LDFLAGS) $(LDLIBS) -o $(out)/native_probe
	$(out)/native_probe 'fn key(x: i64) -> i64 { return x }' > $(out)/native.out
	printf 'fn key int64_t 0 0 x int64_t as.i\n' | cmp - $(out)/native.out
	$(compile) -Dmalloc=native_test_malloc -c optimizer_native.c -o $(out)/native-alloc.o
	$(compile) -DRDC_NATIVE_ALLOC_TEST $(filter %.c,$(block_parser)) program.c tests/optimizer_native.c $(out)/native-alloc.o $(LDFLAGS) $(LDLIBS) -o $(out)/native-alloc
	$(out)/native-alloc
