# Typed JSON helpers

[json_codegen.h](json_codegen.h) generates the C helpers for `json.parse<T>`
from the [whole-file parser](programs.md) AST at #118
(`80b0e29a7b7158bccbf8633f49e3abdcae6a402f`). It follows the
[frozen generator](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/codegen.rs#L1442-L1624).
It has no dependency on the checker, other optimizers or driver.

## Emitter integration

1. Create one `rdc_json_codegen_new(program.items)` registry per checked
   program. Retain the immutable AST, tokens and source until
   `rdc_json_codegen_free`. Creation can return `NULL`.
2. For each resolved `json.parse` call in emission order, request
   `rdc_json_codegen_request(g, call->as.sequence.types, &parser)`.
   On `RDC_JSON_OK`, emit a call to `parser.name` with the boxed input
   string. Its boxed result uses the normal runtime Result ABI.
   The name and descriptor remain valid until registry destruction.
3. After all requests, place `rdc_json_prototypes(g)` after the runtime
   header and before function bodies. Place `rdc_json_definitions(g)`
   after those bodies. Both are borrowed byte ranges until the next
   request or free. Either can be empty.
4. On failure, report the status to the caller. The output parser is
   empty. Existing helpers and the next available ID are unchanged.
   Release the registry on every exit path.

IDs follow first request order, including nested requests. Child definitions
precede parents. Nested scalars call the runtime directly. Descriptors omit
Result wrappers, normalize map keys to `str` and expand named records in
field order. Unrecognized names keep the runtime descriptor fallback.
The registry supplies field types for `Error`, `fs.Entry`, `proc.Output`
and `http.Response`. Generated parsers rely on `RdJson` for paths, key
decoding, skipping unknown fields and constructing errors.

Descriptor expansion rejects cyclic schemas with `RDC_JSON_RECURSIVE_TYPE`.
The reference recurses without a stopping condition on those inputs. A path
over 256 type nodes or a descriptor over 8 MiB returns `RDC_JSON_LIMIT`.
The byte limit also bounds expansion of compact graphs with shared children.
Malformed type nodes return `RDC_JSON_INVALID_TYPE` and allocation failure
returns `RDC_JSON_NO_MEMORY`. These limits apply during generation only.

## Tests from the repository root

```sh
mkdir -p target/c11
flags="-std=c11 -Wall -Wextra -Werror -Wpedantic -Wconversion -Wshadow -Wmissing-prototypes -Wstrict-prototypes -UNDEBUG"
ast="compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c"
cc $flags -O2 $ast compiler/json_codegen.c compiler/tests/json_codegen.c -o target/c11/json-test
target/c11/json-test
```

The suite covers ID order, descriptor equivalence, builtins, fallback names,
invalid and cyclic inputs, nesting, repeated fields and expansion limits.
For ASan and UBSan, redirect just the generator's allocations in a separate
object. Every failed request must preserve the previous output and a retry
must produce identical bytes to a fresh run.

```sh
san="-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all"
cc $flags $san -Dmalloc=test_malloc -Drealloc=test_realloc -c compiler/json_codegen.c -o target/c11/json-alloc.o
cc $flags $san -DRDC_JSON_ALLOC_TEST $ast compiler/tests/json_codegen.c target/c11/json-alloc.o -o target/c11/json-alloc
ASAN_OPTIONS=detect_leaks=1 target/c11/json-alloc
```

For the optional Unix differential test, set `RODEO_REFERENCE` to a trusted
CLI built from the linked revision. The test parses the same Rodeo source
in both compilers. It captures the reference's generated C using a temporary
`CC` wrapper and cache, compares helper IDs and both output sections byte
for byte, then independently compiles the new helpers against `rodeo_rt.c`.
It compares exit status, stdout and stderr for valid and malformed JSON,
including repository fixtures and a 50,000-record list. The test harness
references every wrapper to keep unused-function warnings enabled.

```sh
cc $flags -O2 $ast compiler/json_codegen.c compiler/tests/json_codegen_probe.c -o target/c11/json-probe
python3 compiler/tests/json_codegen_parity.py target/c11/json-probe "$RODEO_REFERENCE"
```

`SANITIZE=1` instruments the generated runner and runtime. On Linux the
shared runtime leaks its `json_set_err` allocation on malformed inputs.
The following optional run suppresses only that known runtime leak.
The standalone generator tests above need no suppression.

```sh
cc $flags $san $ast compiler/json_codegen.c compiler/tests/json_codegen_probe.c -o target/c11/json-probe-san
printf '%s\n' 'leak:json_set_err' > target/c11/json-runtime.lsan
LSAN_OPTIONS="suppressions=$PWD/target/c11/json-runtime.lsan:print_suppressions=0" \
  SANITIZE=1 python3 compiler/tests/json_codegen_parity.py target/c11/json-probe-san "$RODEO_REFERENCE"
```
