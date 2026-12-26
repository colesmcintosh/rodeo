# C11 syntax pipeline and file formatting

[syntax.h](syntax.h) exposes `rdc_parse_syntax(file, source, &syntax)`.
Pass a UTF-8 filename and a byte span for the source. Keep both alive
until `rdc_syntax_free(&syntax)`. On `RDC_SYNTAX_OK`, the result owns the
tokens, program and diagnostic array. A nonzero `diagnostics.count` means
the program was recovered after errors. Only pass clean programs to the
formatter or future semantic checker. The pipeline performs no type checking.

Parsing continues after recoverable lexer errors. Raw diagnostics retain
all lexer errors followed by all parser errors. Pass `diagnostics.items`
and `diagnostics.count` directly to the human or JSON renderer for
deduplication. Invalid UTF-8 source returns `RDC_SYNTAX_INVALID_UTF8`
before parsing. Allocation and size failures return `RDC_SYNTAX_NO_MEMORY`.

[fmt_file.h](fmt_file.h) exposes `rdc_fmt_file(path, stderr)` for a
`wrangle` or `fmt` request after argument selection. The backend follows
[the reference command](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/cli.rs#L334-L370).
It reads in binary mode, builds the syntax result once and sends errors to
the supplied stream. It returns 0 on silent success and 1 on failure.
It uses the [formatter's numeric assumptions](formatting.md) and the
host's OS error strings in the default C locale.

Read, syntax and formatting failures occur before opening the file for
writing. Even identical output is written in place, preserving existing
links. As in the reference, a write failure after truncation can leave a
partial file. The backend checks both writes and close for errors.
Allocation failures produce a local out-of-memory diagnostic.

## Run from the repository root

```sh
set -eu
out=target/c11/syntax-tests
mkdir -p "$out"
flags="-std=c11 -O2 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror -UNDEBUG"
syntax="compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c compiler/diagnostic.c compiler/syntax.c"
sources="$syntax compiler/fmt.c compiler/fmt_file.c"
cc $flags $syntax compiler/tests/syntax.c -o "$out/syntax"
"$out/syntax"
cc $flags $sources compiler/tests/fmt_file_probe.c -o "$out/fmt-file"
```

The probe takes a single path and overwrites it on success. The Unix
comparison script runs only on disposable copies. Point `RODEO_REFERENCE`
at a local build of the reference commit `e7d8630`. The script checks
status, stdout, stderr, file bytes, repeat formatting, links, permissions
and real write failures using a child file-size limit. Permission tests
are skipped for root.

```sh
python3 compiler/tests/fmt_file.py "$out/fmt-file" "$RODEO_REFERENCE"
```

For allocation tests, reuse the shell variables above. Redirect allocations
in the compiler objects only. Each fault must return an error and preserve
the input. To check cleanup with GCC or Clang, add `-O1 -g
-fsanitize=address,undefined -fno-omit-frame-pointer` to `flags` before
running both builds.

```sh
objects=""
for src in $sources; do
    obj="$out/$(basename "$src" .c).o"
    cc $flags -Dmalloc=rdc_test_malloc -Drealloc=rdc_test_realloc -c "$src" -o "$obj"
    objects="$objects $obj"
done
cc $flags $objects compiler/tests/fmt_file_alloc.c -o "$out/alloc"
(cd "$out" && ./alloc)
```
