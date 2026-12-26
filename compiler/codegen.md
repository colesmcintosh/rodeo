# Boxed C expression emission

[codegen.h](codegen.h) starts the port of the
[reference emitter](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/codegen.rs#L922-L1096).
It implements the boxed fallback for groups, literals, local identifiers,
unary operators and all binary operators. The production compiler and its
native scalar and specialized paths are unchanged. Selecting those paths,
resolving names, and generating functions and complete programs remain
separate steps.

## Contract

Zero-initialize an `RdcEmitter` per compilation and an `RdcCode` for the
value. Pass a diagnostic-free expression with live lexer and parser storage
to `rdc_emit_boxed`. The caller must know that identifiers refer to boxed
locals. Keep the C numeric locale and default floating-point rounding.

Place the newly appended `emitter.statements` before consuming the value
as an `RdVal` expression. For `&&` and `||` the value names a temporary.
The guard encloses the entire right operand, including any statements it
generates. Keep the temporary counter across calls. Ordinary operations
use the shared runtime functions, including checked integer arithmetic.

`RDC_EMIT_UNSUPPORTED` covers interpolation, nonfinite floats, calls,
fields, indexing, postfix `?`, collections, structs and recovery nodes.
On failure both output lengths, contents and the temporary counter are
restored. Storage may move. Free both buffers with `rdc_code_free`, even
after an error. The output owns its bytes independently of the input.

`rdc_emit_identifier` replaces dots with underscores. `rdc_escape_c`
matches the reference's unquoted escaping, including brace markers and
raw embedded NULs. Use explicit byte lengths for emission and comparison.
A NUL-terminated driver will need a length-aware handoff for that edge
case. A string literal uses `rd_str_static` with its decoded UTF-8 byte
count. Finite binary64 values use the reference's shortest decimal spelling.

## Tests from the repository root

```sh
mkdir -p target/c11
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror compiler/lexer.c compiler/expr.c compiler/tests/codegen.c -o target/c11/codegen-test
target/c11/codegen-test
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror compiler/lexer.c compiler/expr.c compiler/codegen.c compiler/tests/codegen_dump.c -o target/c11/codegen-dump
target/c11/codegen-dump 'x + y * 3' 'false && x / z == y' > target/c11/generated.c
cc -std=c11 -O3 -pthread -Icrates/rodeo/runtime target/c11/generated.c crates/rodeo/runtime/rodeo_rt.c -o target/c11/generated
target/c11/generated
```

The unit test includes the emitter with an allocation failure hook. It
also checks a 20,000-operator chain. For sanitizers replace `-O2` with
`-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all`.
The probe wraps each argument in `print(str(...))` with boxed locals
`x = 7`, `y = 2`, `z = 0`. The example prints `13` and `false` on separate
lines. Discard probe output on a nonzero exit.

`cargo test --locked -p rodeo --test c_codegen` runs the unit tests,
checks generated C byte for byte where the Rust emitter uses boxed values,
then compiles and runs both programs against the shared runtime. It checks
stdout, stderr and exit codes, including division by zero, overflow and
skipped operands. For constant arithmetic where Rust emits native scalar
operations, it compares runtime behavior only.
