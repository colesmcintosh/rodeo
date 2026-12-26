# Standalone C11 formatter

[fmt.h](fmt.h) exposes `rdc_format_source` for UTF-8 source and
`rdc_format_program`, `rdc_format_type` and `rdc_format_expr` for syntax
trees. The production command still uses the
[reference formatter](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/fmt.rs).

## Run from the repository root

```sh
mkdir -p target/c11
flags="-std=c11 -O2 -Wall -Wextra -Wpedantic -Werror"
sources="compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c compiler/fmt.c"
cc $flags $sources compiler/tests/fmt.c -o target/c11/fmt-test
target/c11/fmt-test
cc $flags $sources compiler/tests/fmt_probe.c -o target/c11/fmt
target/c11/fmt < examples/json_repo.rodeo
```

The probe reads stdin and writes a complete formatted program to stdout.
Exit 1 indicates invalid input, 2 indicates a formatter or I/O failure.
`cargo test --locked -p rodeo --test c_fmt` compares exact bytes with Rust
and repeats the parse and format steps. It covers examples, cookbook and
benchmark files, additional fixtures, numeric boundaries and invalid input.

## Use and compatibility

Pass a fresh `RdcFormatted` and check the returned status before using
`data`. The result owns its bytes and includes a trailing NUL. Use `len`
when writing output because strings may contain embedded NULs. All failures
leave an empty result. Call `rdc_formatted_free` after use.

For detailed diagnostics, lex and parse first and retain both results.
Check `lexed.error_count` and `program.errors` before formatting. Tree
entry points borrow the original input, lexer result and unmodified syntax
nodes. The formatter rejects recovered programs, missing required children
and unknown node kinds. It assumes live pointers into the parser's storage.

The formatter preserves the reference's indentation reset for `else if`,
two spaces inside empty struct literals, escaped braces and final newline
even on empty input. It writes decimal floats without exponents. As in the
lexer, use a binary64 host, the C numeric locale and default rounding mode.
The lexer accepts decimal floats that overflow binary64. For those tokens
the C formatter preserves the exact decimal spelling from the lexer's
existing scratch buffer, including any leading or trailing zeros. The
reference formatter writes `inf.0`, which fails to parse again with
`E0151`. Keeping the decimal preserves the checked source and its value.
The reference emitter separately fails to compile such a literal because
it emits an undeclared C identifier `inf`. Formatting does not fix emission.

## Allocation failure checks

Redirect only formatter reallocations to the test function. This exercises
growth of the output buffer and the pending expression stack, including
failures after part of the program has been written to the private buffer.

```sh
mkdir -p target/c11
flags="-std=c11 -Wall -Wextra -Wpedantic -Werror -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all"
cc $flags -Drealloc=rdc_test_realloc -c compiler/fmt.c -o target/c11/fmt-alloc.o
cc $flags compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c target/c11/fmt-alloc.o compiler/tests/fmt_alloc.c -o target/c11/fmt-fail
target/c11/fmt-fail
```
