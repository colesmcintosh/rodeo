# REPL session storage

This module implements the state transitions in the
[frozen Session](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/repl.rs).
It depends on the program AST and semantic types. It has no dependency on
the input loop, terminal editor, snapshot decoder, emitter or Rust tooling.

## Ownership and transitions

1. Start with `RdcSession s = {0}`. Prepare one input with the original
   untrimmed UTF-8 source and one parsed item or statement. Expressions
   use `RDC_STMT_EXPR`. No AST means an empty input.
2. The caller checks the input and supplies the resolved `RdcTy` and initial
   restore literal for a new binding. Use `rdc_session_snapshot_names`
   before execution to include a prospective binding after existing names.
   The optional extra name is borrowed from the caller.
3. On diagnostics or unsuccessful execution, call `rdc_session_discard`.
   Commit an item after checking, and a statement only after successful
   execution. The caller remains responsible for all language checks and
   diagnostics. Storage also rejects duplicate bindings and duplicate items
   of the same kind without replacing the existing entry.
4. Successful commit clears the input and copies its trimmed source.
   For an item or binding supply an owner and a release callback for the
   original source, lexer, parse arenas and complete semantic type graph.
   The session takes over that ownership without changing spans, relinking
   ASTs or reparsing. Use independent owners or reference-counted handles.
   Other inputs release their owners immediately. A failed commit leaves
   both input and session unchanged for retry or discard.
5. Supply reconstructed literals to `rdc_session_update` after commit.
   It copies the entire batch before replacing any literal. Unknown names
   and `__repl_value` are skipped. Repeated names take the final value.
   In the frozen evaluator, snapshot conversion errors occur **after**
   acceptance. A missing snapshot or failed conversion leaves the committed
   input and its placeholder in place. Do not apply a partial batch.
6. For subsequent checks or evaluation, traverse items then bindings in
   insertion order. Each binding retains its name, mutability, type AST,
   resolved type and current literal. Previous statements must never run
   again as part of this restoration. Only `rdc_session_save` includes
   original body source, in order, including accepted expressions.
   `rdc_session_reset` releases owners newest first and empties the session.

`rdc_session_defs` returns the text value for JSON. For human display add
a newline if nonempty. File I/O, type resolution, placeholder generation,
literal reconstruction, checking, code generation and execution belong to
their respective callers.

## Verification

From the repository root, build the standalone C11 tests.

```sh
mkdir -p target/c11
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -UNDEBUG \
    compiler/lexer.c compiler/expr.c compiler/block.c compiler/program.c \
    compiler/types.c compiler/session/session.c compiler/session/test.c \
    -o target/c11/test-session
target/c11/test-session
```

Tests use the real parser. For statements only, a test adapter adds brace
tokens around the original token sequence for the block entry point,
leaving the original spans intact. The fixture supplies checked types and
literal updates explicitly. For sanitizer runs replace `-O2` with
`-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all`.

The optional comparison uses Python 3, a local C compiler and a trusted
frozen CLI at `RODEO_REF`. It compares definitions, unchanged saves after
failures, reset and the value restored by the reference from C-saved source.

```sh
python3 compiler/session/reference.py target/c11/test-session "$RODEO_REF"
```

The frozen runtime reads the wrong storage for specialized integer and
string lists when writing snapshots. [#121](https://github.com/colesmcintosh/rodeo/pull/121)
uses the representation-aware getter. Separately, the old emitter can
omit the declaration for a direct split binding that is still referenced
in the snapshot epilogue. The emitter must treat retained snapshot names
as live uses. Neither failure can be repaired by changing session storage.
