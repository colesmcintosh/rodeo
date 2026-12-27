components += json_codegen
helpers += json_codegen_probe.c

$(out)/test-json_codegen: $(block_parser) program.c

.PHONY: test-json_codegen-extras
test: test-json_codegen-extras
test-json_codegen-extras: $(out)/runtime.o $(block_parser) program.c json_codegen.c json_codegen.h tests/json_codegen.c tests/json_codegen_probe.c | $(out)
	$(compile) $(filter %.c,$(block_parser)) program.c json_codegen.c tests/json_codegen_probe.c $(LDFLAGS) $(LDLIBS) -o $(out)/json_codegen_probe
	$(out)/json_codegen_probe 'fn main() -> !void { if true { let x: i64 = json.parse<i64>("1")? } }' > $(out)/json-helpers.out
	grep -qx rd_jp_0 $(out)/json-helpers.out
	$(compile) -Dmalloc=test_malloc -Drealloc=test_realloc -c json_codegen.c -o $(out)/json-alloc.o
	$(compile) -DRDC_JSON_ALLOC_TEST $(filter %.c,$(block_parser)) program.c tests/json_codegen.c $(out)/json-alloc.o $(LDFLAGS) $(LDLIBS) -o $(out)/json-alloc
	$(out)/json-alloc
	printf '%s\n' '#include "rodeo_rt.h"' > $(out)/json-run.c
	sed '1,2d' $(out)/json-helpers.out >> $(out)/json-run.c
	printf '%s\n' 'int main(int argc, char **argv) {' '    rd_init(argc, argv);' '    return rd_as_i64(rd_ok_value(rd_jp_0(rd_str_static("42", 2)))) != 42;' '}' >> $(out)/json-run.c
	$(compile) -I$(runtime) $(out)/json-run.c $(out)/runtime.o -pthread -lm $(LDFLAGS) $(LDLIBS) -o $(out)/json-run
	$(out)/json-run
