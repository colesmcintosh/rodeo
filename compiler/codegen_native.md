# Native scalar expression emission

[codegen_native.h](codegen_native.h) ports the scalar part of
[Gen::emit_native](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/codegen.rs#L1629-L1749).
The patch applies to refreshed #118 (`faa44e2b79c42eb3579551916c7c570ccb6f2ae3`,
including #117) plus [optimizer_native](optimizer_native.md)
(`6818f8030cecd9fcbf76ca20a48291df273f90b7`). It leaves production dispatch
and the existing boxed path unchanged.

## Integration

Pass the existing `RdcEmitter`, a checked expression, and a distinct
`RdcCode` for the value. In the main emitter the context can be initialized
as `RdcScalarContext ctx = {.scope = &scope, .floating = floating}`.
This reuses the finite binary64 printer in `codegen.c`. Use the C numeric
locale and default floating-point rounding.

- On `RDC_EMIT_OK`, emit the appended statements in the current control
  flow before consuming the appended expression. The returned kind is
  `RDC_NATIVE_I64`, `RDC_NATIVE_F64` or `RDC_NATIVE_BOOL`. Keep `g->tmp`
  across calls. Release both buffers with `rdc_code_free`.
- On any failure the two prefixes and counter survive and the kind is
  `RDC_NATIVE_NONE`. Pointers may move. A failed attempt leaves no unused
  child statements behind, even if a later operand requests fallback.
- Only `RDC_EMIT_UNSUPPORTED` should try another path. This includes
  calls, fields, non-native locals, collections, indexing, propagation,
  nonfinite floats, float remainder and mismatched operands. Delegate
  `&&` and `||` before visiting either child. The boxed emitter must keep
  the entire right side under its guard, including any temporaries.
- The caller manages lexical scope. Return the nearest binding from
  `scope.native`, including `RDC_NATIVE_NONE` for a boxed shadow. Pop
  bindings at each block exit. The frozen emitter can otherwise refer to
  a stale `_nv_v` when sibling branches reuse `v` as a Boolean and a list.
  For REPL snapshots set `scope.unbox` to false when using
  `rdc_native_local` to register bindings. Native parameters remain visible.

The C11 generator uses a heap stack and output offsets for long infix
chains. Its generated C uses the same GCC/Clang overflow builtins as the
runtime. Integer addition, subtraction and multiplication abort on overflow.
Integer division and remainder check for zero. Native floating division
uses C division directly. Groups around comparisons are elided as in the
reference.

**Checked integer boundaries.** The native path intentionally adds guards
where the frozen C has undefined behavior. In keeping with
[the runtime error rule](../SPEC.md#10-errors), negating `INT64_MIN` or
dividing it by `-1` reports `error: integer overflow` and exits with status 1.
Remainder with that same pair also reports overflow because C11 §6.5.5
requires a representable quotient for both operations. A zero divisor still
takes priority. Guards read only literals, locals or existing temporaries.
Any future effectful operand must first be evaluated once into a temporary.

These checks cover the native scalar emitter only. The boxed runtime
operations still need equivalent checks before production cutover.

## Tests from the repository root

The two test callers include `codegen.c` to pass its internal `floating`
function. Compile the new scalar emitter as a separate translation unit.
The allocation test redirects only the emitter allocations and checks
rollback and retry. The suite includes 20,000-operator chains and scope
changes in parsed sibling blocks.

```sh
mkdir -p target/c11
flags="-std=c11 -Wall -Wextra -Werror -Wpedantic -Wconversion -Wshadow -Wmissing-prototypes -Wstrict-prototypes -UNDEBUG"
src="compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c compiler/optimizer_native.c"
cc $flags -O2 $src compiler/codegen_native.c compiler/tests/codegen_native.c -o target/c11/scalar-test
target/c11/scalar-test
san="-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all"
cc $flags $san -Drealloc=test_realloc -c compiler/codegen_native.c -o target/c11/scalar-alloc.o
cc $flags $san -DRDC_SCALAR_ALLOC_TEST $src target/c11/scalar-alloc.o compiler/tests/codegen_native.c -o target/c11/scalar-alloc
target/c11/scalar-alloc
```

For Unix parity, set `RODEO_REFERENCE` to a trusted CLI built from the
linked revision. The script captures generated C in a temporary cache,
compares scalar fragments byte for byte after inserting only the expected
guards into the reference text and checks fallback choices. It compiles an
independent runner against `rodeo_rt.c` and checks stdout, stderr and status
against the CLI-built binary and explicit expectations. Only the new runner
receives the three overflow cases above. It uses volatile operands to exercise
the checks at runtime. The fallback fixtures use literal operands so the
boxed emitter needs no native binding lookup.

```sh
cc $flags -O2 $src compiler/codegen_native.c compiler/tests/codegen_native_probe.c -o target/c11/scalar-probe
python3 compiler/tests/codegen_native_parity.py target/c11/scalar-probe "$RODEO_REFERENCE"
cc $flags $san $src compiler/codegen_native.c compiler/tests/codegen_native_probe.c -o target/c11/scalar-probe-san
SANITIZE=1 python3 compiler/tests/codegen_native_parity.py target/c11/scalar-probe-san "$RODEO_REFERENCE"
```
