# REPL input syntax

[`rdc_repl_input`](repl_input.h) handles the syntax and entry restrictions
of [`Session::check_input`](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/repl.rs#L78-L118).
Pass one complete source buffer after the caller handles commands and
continuation. No session, evaluation or semantic check is involved.

The result owns its source copy, lexical storage, parser tree and diagnostic
array. It can outlive the caller's input buffer. Keep it unchanged while
using any borrowed node or diagnostic. Release it with `rdc_repl_input_free`.

1. Check the return status. Invalid arguments, invalid UTF-8 or allocation
   failure leave the output empty.
2. On `RDC_INPUT_OK`, check `diagnostics.count`. Lexer errors skip parsing.
   Parser errors skip entry restrictions. Either kind of error yields
   `RDC_INPUT_STMT` even when the parser recovered an item. The diagnostics
   retain their original order and reference `<saddle>`. Deduplication
   happens only when rendering.
3. Skip empty or comment-only entries. The whitespace test uses Unicode
   White_Space. Nonblank inputs retain their original byte and scalar positions.
4. Pass a clean item via `parsed.as.item` or a clean statement via
   `parsed.as.stmt` to the future checker. For `RDC_INPUT_EXPR` the expression
   is `parsed.as.stmt->as.expr`. A function called `main` yields E0501 with
   kind Item. Direct `return`, `break` and `continue` yield E0502 with kind
   Stmt. Nested control flow remains the checker's responsibility.

## Tests from the repository root

```sh
set -eu
out=target/c11/repl-input
mkdir -p "$out"
flags="-std=c11 -Wall -Wextra -Wpedantic -Werror -Wconversion -Wshadow -O2 -UNDEBUG"
sources="compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c compiler/repl_parse.c compiler/repl_input.c compiler/diagnostic.c"
cc $flags $sources compiler/tests/repl_input.c -o "$out/tests"
"$out/tests"
cc $flags $sources compiler/tests/repl_input_probe.c -o "$out/probe"
printf '1 + 2\n' | "$out/probe"
```

The comparison probe accepts up to 64 KiB on stdin and prints the kind
followed by the full JSON diagnostic report. It exits with 0 for clean
syntax, 1 for diagnostics and 2 for input or resource failure.
`cargo test --locked -p rodeo --test c_expr c_repl_input_matches_session_syntax`
compares against the reference session, including spans and fixes. Its
valid fixtures also pass semantic checking in an empty session.

Reuse the shell variables above for forced allocation failures. To run
under ASan and UBSan, append `-O1 -g -fsanitize=address,undefined
-fno-sanitize-recover=all -fno-omit-frame-pointer` to `flags` before building.

```sh
objects=""
for src in $sources; do
    obj="$out/$(basename "$src" .c).o"
    cc $flags -Dmalloc=test_malloc -Drealloc=test_realloc -c "$src" -o "$obj"
    objects="$objects $obj"
done
cc $flags -DTEST_ALLOC $objects compiler/tests/repl_input.c -o "$out/alloc"
"$out/alloc"
```
