# Restoring snapshot literals in C11

[`rdc_literal_of`](literal.h) implements
[`snap::literal_of` at e7d8630](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/snap.rs).
Call it once per binding after [decoding](snapshots.md). Provide the
binding's semantic `RdcTy` and the session's declaration list. The list
can be null. The decoded snapshot, types, AST, lexer and source must remain
live and unchanged during the call. Use the [formatter's numeric
assumptions](formatting.md).

`RDC_LITERAL_OK` returns the literal. `RDC_LITERAL_REJECTED` returns the
exact reference error message for the caller to report. Both results own
their bytes. Read `out.len` even for strings containing NUL, then call
`rdc_formatted_free`. Allocation, numeric, depth and invalid argument
failures leave the output empty. A nested error discards any partial literal.

## Reference behavior

- Struct names come from the expected type. Fields follow snapshot order.
  Declared field types take precedence over built-in fields of `Error`,
  `fs.Entry`, `proc.Output` and `http.Response`. Undeclared fields resolve
  to `unknown`.
- Enum payloads follow declaration order. A sole field named `payload`
  takes the declared parameter name. Unknown variants and variants with
  empty payloads print just their names.
- A struct in a result binding restores as `Err(error: Error { ... })`.
  Handles cannot persist. A map key mismatch is reported before restoring
  that entry's value.
- Snapshot strings escape braces directly. Lexer tokens instead use bytes
  1 and 2 for escaped braces. The formatter shares the output buffer,
  decimal conversion and escaping logic while keeping those inputs distinct.
- For `i64` values and map keys, restore the minimum as
  `(-9223372036854775807 - 1)`. The reference writes `-9223372036854775808`.
  Its positive magnitude exceeds the lexer's range before unary negation.
  The frozen REPL can silently restore zero or reject an enclosing list
  with `E0301`. The grouped subtraction is a single expression of type
  `i64` in every enclosing context. Binary snapshot bytes are unchanged.
- The frozen REPL can accept `f64.parse("inf")?` and `f64.parse("nan")?`,
  then fail with `E0301` on the next input because `inf.0` and `NaN.0`
  cannot be reparsed. Restore nonfinite values with the existing
  `f64.parse(...)?` expression in the REPL's synthetic `!void` main.
  The local runtime uses `strtod`. Check its result byte for byte before
  returning an expression, including the sign and NaN payload. Only use
  a tagged NaN spelling when this host reproduces the original bits.
  Signaling NaNs and unsupported encodings return `RDC_LITERAL_REJECTED`.
  Treat that message as a restoration error. The driver must collect all
  successful replacements before committing any binding or session change.
- The decoder's 256-tag safety limit also bounds literal recursion. The
  implicit error struct adds no wire tag. Type traversal is separately
  limited to 256 nodes on a path.

## Verification from the repository root

```sh
set -eu
out=target/c11/literal-tests
mkdir -p "$out"
flags="-std=c11 -Wall -Wextra -Werror -Wpedantic -Wshadow -Wconversion -O2 -UNDEBUG"
base="compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c compiler/types.c compiler/snap.c"
sources="$base compiler/fmt.c compiler/literal.c"
cc $flags $sources compiler/tests/literal.c -o "$out/tests"
"$out/tests"
cc $flags $sources compiler/tests/literal_probe.c -o "$out/probe"
cc -std=c11 compiler/tests/snap_writer.c crates/rodeo/runtime/rodeo_rt.c -pthread -lm -o "$out/writer"
"$out/writer" "$out/snap.bin"
"$out/probe" 'struct Fixture { value: !E } enum E { Some(n: f64) }' result < "$out/snap.bin"
```

The probe expects a declaration string and a binding name. It wraps the
binding as `Fixture.value` so that the C and Rust tests use the same field
type resolver inputs. It accepts up to 64 KiB on stdin. The example prints
`Fixture { value: Ok(value: Some(n: 1.5)) }`.
`cargo test --locked -p rodeo --test c_literal` compares the shared cases
with Rust, including mismatches and malformed snapshot errors. For the
nonfinite correction, set `RODEO_REFERENCE` to a trusted build of the
frozen CLI and run
`python3 compiler/tests/literal_nonfinite.py "$out/probe" "$RODEO_REFERENCE"`.
This Unix test uses single-input REPL snapshots to verify binary identity,
then compiles a continuation with the restored expressions.

Use the same shell variables for fault injection. Redirect allocations
only in the literal and formatter implementations. To run under ASan and
UBSan, append `-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
-fno-sanitize-recover=all` to `flags` before building.

```sh
for unit in fmt literal; do
    cc $flags -Dmalloc=test_malloc -Drealloc=test_realloc -c "compiler/$unit.c" -o "$out/$unit.o"
done
cc $flags -DTEST_ALLOC $base "$out/fmt.o" "$out/literal.o" compiler/tests/literal.c -o "$out/alloc"
"$out/alloc"
```

## REPL integration boundaries

The unmodified frozen REPL can restore scalars, boxed lists, maps, results,
structs and enums. For specialized integer and string lists, use the writer
fix in [#121](https://github.com/colesmcintosh/rodeo/pull/121) to generate
snapshots. The frozen writer reads an absent boxed buffer for these layouts.
The resulting valid bytes have the same format as boxed lists.

The frozen emitter can omit the local for a direct binding such as
`let words: [str] = "a,b".split(",")` while still naming it in the
snapshot epilogue. That input fails C compilation before snapshot writing.
A C emitter must count epilogue references as uses and materialize retained
bindings. Calling a function returning the split list exercises the writer
and restoration paths independently.
