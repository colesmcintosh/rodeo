# Split and lines analysis

[optimizer_stream.h](optimizer_stream.h) analyzes one parsed function for the
[reference emitter](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/codegen.rs#L2197-L2384).
This component selects storage. The emitter still owns local bindings, loop
generation and the order of evaluation.

1. After checking a function, call `rdc_stream_uses(body, &uses)`. On allocation
   failure it returns false with an empty result. The summary owns a sorted
   table of candidate names. Keep the AST, tokens and source alive.
2. For each `let` or `var`, call `rdc_stream_binding(&uses, stmt, context)`.
   Mirror the emitter's `unbox` setting. Set `disallow_stream` for every binding
   read by the REPL snapshot epilogue. The epilogue is absent from the AST,
   so an unused `let words: [str] = "a,b".split(",")` would otherwise be
   elided even in boxed mode.
3. `RDC_STREAM_ITERATE` lets the emitter remember the borrowed source under
   the binding name. Resolve loop sources first with `rdc_stream_src(iter)`
   for direct calls, then by looking up bare identifiers among previously
   remembered bindings. `RDC_STREAM_INDEXED` permits a block-local split.
   `RDC_STREAM_MATERIALIZE` requires normal evaluation and storage.
4. Call `rdc_stream_uses_free(&uses)` before releasing the parse result.

The first pass collects candidate names throughout the function. The second
counts uses by spelling, including uses in shadowed scopes. Bare iteration
is exempt. Reading a direct identifier through an index allows local storage
only for `split` in unboxed mode. Writes, aliases and other value uses require
normal storage. The reference checks interpolation words only after finding
an indexed read. `rdc_stream_use` exposes that raw name classification for
testing. Always use the binding plan for emission.

## Tests

Run from the repository root. The C suite includes syntax-only examples of
all use forms, the retained-binding guard, long chains and nested blocks.

```sh
mkdir -p target/c11
flags="-std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -Wshadow -Wconversion -UNDEBUG"
parser="compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c"
test_src=compiler/tests/optimizer_stream.c
cc $flags $parser compiler/optimizer_uses.c compiler/optimizer_stream.c "$test_src" -o target/c11/stream-test
target/c11/stream-test
cc $flags -Drealloc=rdc_test_realloc -c compiler/optimizer_uses.c -o target/c11/stream-alloc.o
cc $flags -DRDC_STREAM_ALLOC_TEST $parser compiler/optimizer_stream.c "$test_src" target/c11/stream-alloc.o -o target/c11/stream-alloc
target/c11/stream-alloc
```

For ASan and UBSan replace `-O2` with
`-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all`.
For the optional Unix comparison, set `RODEO_REFERENCE` to a trusted executable
built from the linked revision and run

```sh
python3 compiler/tests/stream_parity.py target/c11/stream-test "$RODEO_REFERENCE"
```

The comparison builds each checked program with `brand` in a private temporary
cache. A test-only `CC` wrapper copies the generated C and invokes the real
compiler. It checks runtime helper calls and borrowed-view counts against
the C analysis, then compares executable status and both output streams
with the fixtures. It does not exercise a replacement emitter.
