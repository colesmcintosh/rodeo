# C11 block and statement parsing

`rdc_parse_block` in [block.h](block.h) reads a single brace-delimited
function or control-flow body. It shares expression and type parsing with
[expr.c](expr.c). It accepts typed `let` and `var`, assignment, expression
statements, `return`, `break`, `continue`, `if` chains, `while`, `for` over an
expression or range with an optional `where`, and `match`. Arms support
wildcards, booleans and variants with typed payload bindings. An arm has
either a block or one statement. A bare expression arm uses `RDC_STMT_EXPR`.

## Run from the repository root

```sh
mkdir -p target/c11
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror compiler/lexer.c compiler/expr.c compiler/block.c compiler/tests/block.c -o target/c11/block-test
target/c11/block-test
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror compiler/lexer.c compiler/expr.c compiler/block.c compiler/tests/block_dump.c -o target/c11/block-dump
target/c11/block-dump '{for i: i64 in 0..items.len() where i > 0 { print(items[i]) }}'
```

The probe prints preorder records followed by ordered syntax diagnostics.
It returns 0 for a clean parse, 1 for syntax diagnostics and 2 for bad
probe input, lexer errors, allocation failure or excessive tree depth in
the test printer. For sanitizer builds, replace `-O2` with
`-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all`.

`cargo test --locked -p rodeo --test c_expr` runs both standalone tests and
compares the probes against the [reference parser](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/parser.rs#L429-L774).
The block tests compare statement trees, expression and type structure,
names, scalar spans, diagnostic order, messages and fixes. Fixtures include
function bodies from examples, cookbook and benchmark files, malformed
statements and the shared 256-entry nesting budget.

## Ownership and recovery

Pass the token sequence beginning at `{`, including the final EOF.
`next` points to the first unconsumed token. A missing opening brace leaves
the cursor unchanged. Keep both the original input and lexer result alive
until `rdc_block_free`. Text uses explicit lengths. The result owns the
statement and expression pages and the list of diagnostics. Allocation
failure frees partial storage and returns `RDC_PARSE_NO_MEMORY`.

`RDC_PARSE_OK` includes recovered syntax errors. Check the separate lexer
errors and `errors` before using `root`, which can be null. Recovery skips
to a newline, a closing brace or EOF. A `match` used as an expression
produces a diagnostic and, if the statement parses, an `RDC_EXPR_RECOVERED`
node spanning that statement. The test printer maps this marker to the
reference parser's integer placeholder. Recovered trees must never enter
code generation.

Top-level declarations, whole-file and REPL parsing, checking, formatting
and CLI integration remain separate milestones. The production compiler
is unchanged.
