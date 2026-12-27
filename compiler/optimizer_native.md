# Native ABI classification

[optimizer_native.h](optimizer_native.h) uses the #118 parser AST. It has
no dependency on other optimizers. The caller provides checked declarations
and expression nodes. The module neither resolves names nor emits code.

## Function signatures

Call `rdc_native_signature` once per function and keep the result with its
signature. The parameter array stores scalar kinds in declaration order and
belongs to the summary. Release it with `rdc_native_sig_free`. Failure leaves
an empty summary. The return flags and array contain no borrowed pointers.

The [frozen emitter](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/codegen.rs#L290-L307)
classifies types by their exact syntax names. Only `i64`, `f64` and `bool`
are scalars. A non-`main` function gets a native implementation and a boxed
trampoline when every parameter is scalar and its return is a plain scalar
or `void`. All other functions use a boxed implementation. The public entry
point always takes and returns boxed values.

* Gate native calls and returns on `native_abi`. A boxed implementation can
  still have a scalar `ret_native` or extract scalar parameter fields.
* `ret_void` describes the implicit fallthrough rule, including `!void`.
  `ret_result` requires a boxed value even when `ret_void` is true. Preserve
  Ok and Err tags for all Result parameters, returns, locals and list items.
* `rdc_native_impl_type` gives the chosen implementation return type.
  `rdc_native_c_type` and `rdc_native_field` apply only to scalar kinds.

## Local storage and lookups

Set `RdcNativeContext.unbox` to false when a snapshot epilogue is present.
Use `rdc_native_local` for ordinary local scalar storage. The snapshot setting
does not change the function ABI or erase existing native parameter bindings.
The emitter maintains both lookup tables and their lifetimes. The `native`
callback returns the currently stored scalar kind, and `local_type` returns
a borrowed declared type or NULL.

`rdc_native_peek` only recognizes numeric and Boolean literals, known native
identifiers and groups. Even unary negation falls outside this test.
`rdc_native_i64_items` checks whether every element of a nonempty list
literal passes the integer peek. An explicitly typed empty `[i64]` binding
uses `rdc_is_i64_list` separately. `rdc_expr_is_i64_list` recognizes only
grouped or bare names using the declared type lookup.

## Run from the repository root

```sh
mkdir -p target/c11
flags="-std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -Wshadow -Wconversion -UNDEBUG"
parser="compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c"
test_src=compiler/tests/optimizer_native.c
cc $flags $parser compiler/optimizer_native.c "$test_src" -o target/c11/native-test
target/c11/native-test
cc $flags -Dmalloc=native_test_malloc -c compiler/optimizer_native.c -o target/c11/native-alloc.o
cc $flags -DRDC_NATIVE_ALLOC_TEST $parser "$test_src" target/c11/native-alloc.o -o target/c11/native-alloc
target/c11/native-alloc
```

For ASan and UBSan replace `-O2` with
`-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all`.
For Unix parity set `RODEO_REFERENCE` to a trusted executable from the linked
revision. This test reads the existing Result fixtures, captures generated C
via a temporary `CC` wrapper and private cache, and compares function headers,
scalar fields, trampoline bodies, executable results and a REPL snapshot.

```sh
cc $flags $parser compiler/optimizer_native.c compiler/tests/native_probe.c -o target/c11/native-probe
python3 compiler/tests/native_parity.py target/c11/native-probe "$RODEO_REFERENCE"
```
