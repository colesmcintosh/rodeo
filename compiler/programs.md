# Whole-file C11 parser

`rdc_parse_program` in [program.h](program.h) reads an EOF-terminated lexer
result and returns `struct`, `enum` and `fn` items in source order. It uses
the [block parser](blocks.md) for function bodies and the same type parser
for fields, payloads, parameters and return types. An empty file is valid.

## Run from the repository root

```sh
mkdir -p target/c11
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c compiler/tests/program.c -o target/c11/program-test
target/c11/program-test
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c compiler/tests/program_dump.c -o target/c11/program-dump
target/c11/program-dump < examples/json_repo.rodeo
```

The test probe takes UTF-8 on stdin and prints preorder records followed
by syntax diagnostics. Exit 0 means clean syntax, 1 means syntax errors and
2 covers lexer errors, I/O failures, allocation failure or exceeding the
expression printer's traversal limit. For sanitizer builds replace `-O2`
with `-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all`.

Run `cargo test --locked -p rodeo --test c_expr` for direct comparisons
with the [reference parser](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/parser.rs#L145-L159).
The whole-file test checks all example, cookbook and benchmark sources in
the fixture list, plus valid and malformed declarations, recovery and the
nesting limit. It compares tree structure, names, Unicode scalar spans and
ordered diagnostic codes, messages and fixes. The lexer tests compare the
decoded literal values.

## Ownership and recovery

Keep the original input and `RdcLexed` alive until `rdc_program_free`.
An item spans its keyword through its closing brace. Field, variant and
parameter spans cover the name token. Struct fields and enum variants
accept optional commas. Parameter and payload lists require commas between
entries. All allow trailing commas.

`RDC_PARSE_OK` includes recoverable syntax errors. Check both
`lexed.error_count` and `parsed.errors` before using the tree. The parser
skips a failed declaration up to the next declaration keyword, even on the
same line. Functions with recovered statements can still appear in the
result. One cursor, error list and nesting budget cover the entire file.
Allocation failure frees partial results and returns `RDC_PARSE_NO_MEMORY`.

For a single definition, statement or bare expression, use the
[REPL parser](repl_parse.md). Interpolation extraction, type checking,
formatting and CLI integration are separate work.
