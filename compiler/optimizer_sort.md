# Sort key eligibility

[optimizer_sort.h](optimizer_sort.h) implements the frozen
[callback test](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/codegen.rs#L140-L207)
and the caller's helper-name guard. It generates no code.

## Emitter integration

* Run `rdc_sort_key` once per function in a checked program and save the
  summary with its signature. Keep the parsed source alive. Failure means
  interpolation ran out of memory. On success the summary borrows the
  function name and owns no allocations.
* Start each caller with `rdc_sort_begin(caller)`. It checks all parameters.
  Call `rdc_sort_bind` on each `let`, `var` and loop variable before emitting
  its initializer or iterator. Call `rdc_sort_bind_payloads` on each variant's
  bindings before its arm body. Pass the same context through nested scopes.
  A binding spelled `rd_list_sort_by_cached` disables the cached helper from
  that point to the end of this function, even after leaving its scope.
* For a checked `sort_by` method call, resolve its first argument by name
  in the function table. Pass the argument expression, the corresponding
  summary and the current context to `rdc_sort_use_cached`. True selects
  `rd_list_sort_by_cached`. False selects `rd_list_sort_by`. The emitter is
  responsible for lookup, emission order and reporting all binding events.

Only a single read-only return with one parameter and a named `i64`, `bool`,
`Duration` or `str` result qualifies. The analysis rejects calls, mutation,
indexing, unknown names and floating-point results. A top-level string
literal gets a separate check. Each interpolation is lexed and parsed through
the first closing brace. Appending to an initial identifier, field or group
can touch borrowed storage, so those cases fall back. The reference also
rejects a grouped string literal as the return expression.

## Run from the repository root

```sh
mkdir -p target/c11
flags="-std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -Wshadow -Wconversion -UNDEBUG"
sources="compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c compiler/optimizer_sort.c"
cc $flags $sources compiler/tests/optimizer_sort.c -o target/c11/sort-test
target/c11/sort-test
objects=""
for src in $sources; do
    obj="target/c11/sort-$(basename "$src" .c).o"
    cc $flags -Dmalloc=sort_test_malloc -Drealloc=sort_test_realloc -c "$src" -o "$obj"
    objects="$objects $obj"
done
cc $flags -DRDC_SORT_ALLOC_TEST $objects compiler/tests/optimizer_sort.c -o target/c11/sort-alloc
target/c11/sort-alloc
```

For ASan and UBSan replace `-O2` with
`-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all`.

For the optional Unix comparison set `RODEO_REFERENCE` to a trusted build
of the linked revision. The script uses the existing Rust test fixtures as
source text and adds cases for aliases, ties and shadowing. It runs `brand`
with a temporary compiler wrapper and private cache, compares the ordered
helper calls in generated C with the probe and checks each resulting
executable's status, stdout and stderr.

```sh
cc $flags $sources compiler/tests/sort_probe.c -o target/c11/sort-probe
python3 compiler/tests/sort_parity.py target/c11/sort-probe "$RODEO_REFERENCE"
```
