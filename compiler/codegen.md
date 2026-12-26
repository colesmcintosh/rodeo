# Boxed C expression emission

[codegen.h](codegen.h) starts the port of the
[reference emitter](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/codegen.rs#L922-L1096).
It implements the boxed fallback for groups, literals, local identifiers,
unary operators, binary operators and positional calls. The production
compiler and its native scalar and specialized paths are unchanged.
Selecting those paths, resolving names, and generating functions and
complete programs remain separate steps.

## Contract

Zero-initialize an `RdcEmitter` per compilation and an `RdcCode` for the
value. Pass a diagnostic-free expression with live lexer and parser storage
to `rdc_emit_boxed`. Identifiers used as values must refer to boxed locals.
Keep the C numeric locale and default floating-point rounding.

Place the newly appended `emitter.statements` before consuming the value
as an `RdVal` expression. For `&&` and `||` the value names a temporary.
The guard encloses the entire right operand, including any statements it
generates. Keep the temporary counter across calls. Ordinary operations
use the shared runtime functions, including checked integer arithmetic.

`RDC_EMIT_UNSUPPORTED` covers interpolation, nonfinite floats, standalone
field access, indexing, postfix `?`, collection literals, structs and
recovery nodes. On failure both output lengths, contents and the temporary
counter are restored. Storage may move. Free both buffers with
`rdc_code_free`, even after an error. The output owns its bytes
independently of the input.

`rdc_emit_identifier` replaces dots with underscores. `rdc_escape_c`
matches the reference's unquoted escaping, including brace markers and
raw embedded NULs. Use explicit byte lengths for emission and comparison.
A NUL-terminated driver will need a length-aware handoff for that edge
case. A string literal uses `rd_str_static` with its decoded UTF-8 byte
count. Finite binary64 values use the reference's shortest decimal spelling.

## Positional calls

Pass checked calls. The emitter checks argument count and shape but relies
on the caller for types. Set `is_boxed_fn(context, name, arity)` to confirm
ordinary functions that use the boxed ABI. A true result selects
`rd_fn_<name>(...)`. The predicate borrows the identifier and should have
no side effects. Leave the callback null to reject all user-defined calls.

The [reference dispatch](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/codegen.rs#L1150-L1307)
maps `print`, `str`, primitive conversions and the ordinary `fs`, `env`,
`proc`, `time` and `http` functions directly to runtime symbols. Qualified
builtins such as `env.get_or` take precedence over methods. Helpers such
as `rd_list_len` dispatch on the receiver tag at runtime. Calls returning
a Result, including `i64.parse`, keep the boxed tag and payload intact.

Argument prerequisites appear in source order, followed by the receiver's
prerequisites. The receiver becomes the first C argument. Inline arguments
retain C's unspecified evaluation order. Nested calls use byte offsets in
a scratch buffer that is released on every exit.

Native ABI calls, unknown functions, indirect calls, named arguments, type
arguments, Result and enum constructors, propagation, JSON, tasks and sorting
remain unsupported. To preserve the map update specialization, this slice
also declines `m.set(k, call(...) op rhs)` until the emitter can check the
bindings and select the fused helper. These cases remain separate parity work.

## Tests from the repository root

```sh
mkdir -p target/c11
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror compiler/lexer.c compiler/expr.c compiler/tests/codegen.c -o target/c11/codegen-test
target/c11/codegen-test
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror compiler/lexer.c compiler/expr.c compiler/codegen.c compiler/tests/codegen_dump.c -o target/c11/codegen-dump
target/c11/codegen-dump 'x + y * 3' 'false && x / z == y' > target/c11/generated.c
cc -std=c11 -O3 -pthread -Icrates/rodeo/runtime target/c11/generated.c crates/rodeo/runtime/rodeo_rt.c -o target/c11/generated
target/c11/generated
target/c11/codegen-dump --calls 'print(pair(hello(), str(x)))'
```

The unit test includes the emitter with an allocation failure hook. It
also checks 20,000 operators, chained methods and positional arguments.
For sanitizers replace `-O2` with
`-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all`.
The probe wraps each argument in `print(str(...))` with boxed locals
`x = 7`, `y = 2`, `z = 0`. The example prints `13` and `false` on separate
lines. With `--calls`, the probe emits only expression statements for the
integration test's boxed function fixtures. Exit 1 means unsupported, and
exit 2 covers bad input or a probe failure. Discard output on either error.

`cargo test --locked -p rodeo --test c_codegen` runs the unit tests,
checks generated C byte for byte where the Rust emitter uses boxed values,
then compiles and runs both programs against the shared runtime. It checks
stdout, stderr and exit codes, including division by zero, overflow and
skipped operands. For constant arithmetic where Rust emits native scalar
operations, it compares runtime behavior only.
