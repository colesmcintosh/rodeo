# Interpolation append analysis

This patch follows the #118 program parser at
`80b0e29a7b7158bccbf8633f49e3abdcae6a402f` and the stream analysis at
`8c0c0fa6ac26db928c7d8a7fd3d06ebc5d823da4`. Apply them in that order.
The sort analysis is independent. Link `optimizer_uses.c` once alongside
`optimizer_interp.c`, `optimizer_stream.c` or both. The [stream tests](optimizer_stream.md)
now link that shared traversal too.

## Emitter integration

The [reference](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/codegen.rs#L2072-L2180)
collects candidates and value uses by spelling across an entire function.
Both optimizers share those passes. Interpolation counts bare loop iterators.
Ordinary and indexed uses both prevent deferral. Escaped braces in a string
already carry lexer markers and do not begin interpolations.

1. Call `rdc_interp_uses` on a checked function. Keep the source, lexer result
   and tree alive. Release the summary with `rdc_interp_uses_free`.
2. At each `let` or `var`, `rdc_interp_binding` returns the decoded template
   to remember by name, or empty text for normal initialization. Pass
   `retained = true` for a binding needed by the REPL snapshot epilogue.
3. After handling native assignments, call `rdc_self_append`. A nonempty
   result represents `out = out + ...` with groups and addition chains
   flattened. It borrows each remaining expression in evaluation order.
   Try `rdc_interp_text` for direct literals and look up bare names in the
   emitter's previously deferred bindings. Append other expressions normally.
   Call `rdc_append_free` when done. Both builders report allocation failure
   separately and release any partial storage.

The frozen analysis ignores a name used only inside another string and
can drop a binding referenced by the snapshot epilogue. Both can produce
`E0402` from an undeclared C variable. This module preserves the raw
classification and provides the explicit retention guard. Deferring an
effectful interpolation can also repeat the effect on each append. The
comparison tests record these behaviors for migration review. The module
does not emit code or decide the type of any interpolated expression.

## Tests

```sh
mkdir -p target/c11
flags="-std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -Wshadow -Wconversion -UNDEBUG"
parser="compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c"
test_src=compiler/tests/optimizer_interp.c
cc $flags $parser compiler/optimizer_uses.c compiler/optimizer_interp.c "$test_src" -o target/c11/interp-test
target/c11/interp-test
for unit in optimizer_uses optimizer_interp; do
    cc $flags -Dmalloc=test_malloc -Drealloc=test_realloc -c "compiler/$unit.c" -o "target/c11/$unit-injected.o"
done
cc $flags -DRDC_INTERP_ALLOC_TEST $parser "$test_src" target/c11/optimizer_uses-injected.o target/c11/optimizer_interp-injected.o -o target/c11/interp-alloc
target/c11/interp-alloc
```

For sanitizers replace `-O2` with
`-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all`.
For optional Unix parity set `RODEO_REFERENCE` to a trusted executable built
from the linked reference revision. A test-only `CC` wrapper captures generated
C in a private temporary directory. The script compares local declarations,
ordered template prefixes, executable output and failures.

```sh
python3 compiler/tests/interp_parity.py target/c11/interp-test "$RODEO_REFERENCE"
```
