# Synthetic REPL programs

Build against the [session storage](README.md) and whole-file parser.
The installed CLI is unchanged. These APIs construct ASTs and C epilogues.
The caller still checks inputs, runs programs, reconstructs literals and
decides when to commit.

## Integration

* `rdc_session_program` builds the checker view. It copies the top-level
  declaration list, appends an optional candidate and adds a parameterless
  `fn main() -> !void`. Its body restores accepted bindings in order and
  appends the supplied statement list. Past body sources are never replayed.
* `rdc_session_eval_program` takes one checked statement. For an expression
  with a supplied non-void type, it retains the expression and its span
  in `let __repl_value: T = ...`. The synthetic type follows the frozen
  `ty_ast`, including the i64 fallback for function and unknown types.
  A void expression stays a statement. A newly declared variable joins
  the snapshot list after all prior names. Capture is separate from it.
* `rdc_session_epilogue` supplies the fragment to insert on every exit from
  the synthetic main. Pass distinct private snapshot and display paths
  when capturing a result. Free the returned string. Paths use reference
  escaping for quotes and backslashes, with fixed-width octal for control
  bytes and adjacent question marks that can start a C11 trigraph.

The AST owns its list nodes, synthetic tokens, type storage and parsed
literal buffers. It borrows original declaration children, binding type
children, candidate and extra AST payloads, and semantic type names. Keep
these and their input owners alive and immutable until
`rdc_session_program_free`. Session literal updates are safe after synthesis.
The token ranges of synthetic parents denote dummy spans, not a continuous
source file. Child expressions parsed from literals have their own offsets.
Retained user types and extra statements preserve their original ranges.

The parser must consume a single clean expression for each restore literal.
Malformed literals fail explicitly instead of silently substituting zero or
accepting a recovered expression. An extra duplicate binding or result-name
collision returns `RDC_SESSION_DUPLICATE` during evaluation. The ordinary
checker view still exposes the original statement for diagnostics. Emission
rejects unsafe identifier bytes, C keywords and helper collisions such as
`__repl_vals` before invoking a compiler. The caller must use the same
unmangled local names and prevent any other generated-symbol collisions.

## Emitter contract

Every entry in `snapshot_names` and the optional `result_name` is a live
use at the epilogue. Materialize those values as in-scope boxed `RdVal`
locals even if no later Rodeo statement reads them. The frozen split
optimization can omit the variable for `let words: [str] = "a,b".split(",")`
and leave a dangling C reference. This is separate from the specialized
list snapshot writer fix in [#121](https://github.com/colesmcintosh/rodeo/pull/121).
The synthesis layer retains the name and leaves both mechanisms unchanged.

## Tests

Run from the repository root.

```sh
mkdir -p target/c11
cc -std=c11 -O2 -Wall -Wextra -Werror -Wpedantic -UNDEBUG \
   compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c \
   compiler/types.c compiler/session/session.c compiler/session/synthesis.c \
   compiler/session/synthesis_test.c -o target/c11/test-synthesis
target/c11/test-synthesis
```

For sanitizers replace `-O2` with `-O1 -g -fno-omit-frame-pointer
-fsanitize=address,undefined -fno-sanitize-recover=all`.

The optional Python 3 test takes a trusted CLI built at
`e7d86308cdbdfdaebd032302244830ae95ac5271`. It forwards compiler arguments
through a temporary wrapper, compares five generated epilogues and checks
the final AST shape against a separate fixture formatted by the frozen CLI.
It then recompiles the captured C body with the new epilogue and compares
the actual snapshot and display bytes for escaped paths.

```sh
python3 compiler/session/synthesis_reference.py target/c11/test-synthesis "$RODEO_REF"
```
