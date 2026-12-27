# C11 REPL input parsing

[repl_parse.h](repl_parse.h) exposes two independent operations matching
the [Rust parser](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/parser.rs#L52-L132).
They do not run code or implement the interactive session.

* `rdc_repl_needs_more` inspects a UTF-8 buffer and byte length without
  allocation. Each delimiter kind has its own balance. Strings, escapes
  and `//` comments hide delimiters. The suffix check looks at the original
  text after trimming Unicode whitespace. For example, `// note +` requests
  another line while an unfinished quote alone does not.
* `rdc_parse_repl` consumes one entry from an EOF-terminated lexer result.
  It skips surrounding newlines. `struct`, `enum` and `fn` select an item.
  Other inputs select a statement, including `RDC_STMT_EXPR` for a bare
  expression. Blank or failed entries yield `RDC_REPL_EMPTY`. Extra input
  produces `E0167` even when the first entry already has diagnostics.

Check `lexed.error_count` and `parsed.errors` before using an entry.
`RDC_PARSE_OK` can include syntax errors. Keep the input and token buffer
alive through `rdc_repl_free`, then release the tokens with `rdc_lex_free`.
A session retaining definitions would need to retain their backing storage.

## Run from the repository root

```sh
mkdir -p target/c11
flags="-std=c11 -O2 -Wall -Wextra -Wpedantic -Werror"
sources="compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c compiler/repl_parse.c"
cc $flags $sources compiler/tests/repl_parse.c -o target/c11/repl-test
target/c11/repl-test
cc $flags $sources compiler/tests/repl_dump.c -o target/c11/repl-dump
printf '1 +\n2\n' | target/c11/repl-dump
```

The probe reads a single UTF-8 buffer from stdin. Its first record gives
the continuation flag, lexer error count and entry kind. Tree and parser
diagnostic records follow. Exit 0 means clean syntax, 1 means lexer or
parser diagnostics, and 2 means invalid UTF-8, I/O or resource failure,
or excessive test printer depth. `cargo test --locked -p rodeo --test c_expr`
compares these records directly with the Rust parser.

## Allocation failure checks

Build the parser objects separately to redirect only their allocations
to the test function. The lexer and the test itself use the normal allocator.

```sh
mkdir -p target/c11
flags="-std=c11 -Wall -Wextra -Wpedantic -Werror -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all"
objects=""
for part in expr block program repl_parse; do
    obj="target/c11/$part-inject.o"
    cc $flags -Dmalloc=rdc_test_malloc -c "compiler/$part.c" -o "$obj"
    objects="$objects $obj"
done
cc $flags compiler/lexer.c compiler/tests/repl_alloc.c $objects -o target/c11/repl-alloc
target/c11/repl-alloc
```

The test forces each allocation to fail in turn for successful, malformed
and recovered entries. It checks for `RDC_PARSE_NO_MEMORY` and a cleared,
releasable result.
