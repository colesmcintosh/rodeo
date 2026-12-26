# Standalone expression parsing

`rdc_parse_expression` in [expr.h](expr.h) follows the
[reference expression entry point](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/parser.rs#L16-L38)
used for string interpolation. It accepts the lexer's EOF-terminated tokens.
It handles literals, grouping, unary operators, all six infix precedence
levels, call chains, named arguments, type arguments, fields, indexing,
postfix `?`, lists, maps and struct literals. Type nodes describe syntax.
The parser makes no type or name resolution decisions.

## Run from the repository root

```sh
mkdir -p target/c11
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror compiler/lexer.c compiler/expr.c compiler/tests/expr.c -o target/c11/expr-test
target/c11/expr-test
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror compiler/lexer.c compiler/expr.c compiler/tests/expr_dump.c -o target/c11/expr-dump
target/c11/expr-dump 'json.parse<[Row]>(s)?[0].name'
```

The probe takes one expression argument and writes preorder records with
scalar offsets, line/column spans and node kinds. Exit 1 indicates a syntax
diagnostic. Exit 2 covers invalid probe input, lexical errors, resource errors
or exceeding the test printer's 512-level traversal limit. The parser uses
the reference's 256 nesting budget for expression, unary and type entries.
Flat left-associative and postfix chains do not consume that budget.

For the Rust comparison, run `cargo test --locked -p rodeo --test c_expr`.
This checks tree structure, operator pairs, source spans, names, type arguments,
syntax diagnostics and both sides of the nesting limit. The lexer test covers
the decoded values borrowed by atom nodes.

## Ownership and scope

Keep the input and `RdcLexed` alive throughout the AST's lifetime. The parser
owns its blocks, including partial results. Call `rdc_expr_free` before
`rdc_lex_free`. Check both the lexer errors and `parsed.error.code.data` before
using a result. A trailing token can produce a diagnostic alongside a tree.
A newline after a complete expression ends this entry point.

This component does not parse files, declarations, statements, patterns,
control-flow conditions with struct literals disabled, or the REPL grammar.
It reports the first diagnostic for `match` in expression position and stops.
Consuming the rejected statement and building a recovery placeholder requires
the statement parser. Interpolation extraction, rendering and formatting
are separate stages. The production CLI is unchanged.
