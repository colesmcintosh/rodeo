# Standalone REPL input loop

`rdc_repl_run` consumes one session from caller-owned streams. Its only
compiler dependency is the public `RdcText` type in `lexer.h`. The production
CLI still uses the Rust REPL.

* `RDC_REPL_LINES` handles pipes and scripts. LF and CRLF delimit physical
  lines. Continuation follows `parser::repl_needs_more`, including trailing
  operators and unmatched delimiters outside strings and line comments.
  EOF discards unfinished input. An invalid UTF-8 line ends the session.
* `RDC_REPL_PROMPTS` adds the primary and continuation prompts and offers
  each physical line to the editor's history hook. The future terminal
  adapter must check both streams for a TTY, handle editing, history recall,
  Ctrl-C cancellation of pending input, Ctrl-D and fallback on editor errors.
  The loop installs no signal handlers and changes no terminal settings.
* `RDC_REPL_JSON` processes each nonblank physical line separately. The
  permissive `input` string extraction and escapes match the frozen REPL.
  Bare `:quit` exits silently. `:exit` and `:quit` with arguments acknowledge
  the request first.

The callback receives the original expression bytes or a trimmed command
argument, which may contain NUL. Copy any bytes retained in session state.
The callback handles evaluation, type checking, definitions, reset, load
and save. Reset clears session state independently of editor history. A
missing callback stops with `RDC_REPL_UNAVAILABLE`. Allocation and stream
failures have distinct statuses. The caller decides how to translate these
to process exits. The Rust lines loop silently stops on read errors and
ignores some output errors.

## Verify from the repository root

```sh
mkdir -p target/c11
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -UNDEBUG \
    compiler/repl.c compiler/tests/repl.c -o target/c11/test-repl
target/c11/test-repl
```

The test binary also accepts `--pipe`, `--prompts` or `--json` to probe
loop-owned commands without a session backend. Compare with a trusted
`RODEO_REF` executable from `e7d86308cdbdfdaebd032302244830ae95ac5271`.

```sh
set -e
cd target/c11
printf ':help (\n)\n:history\n:load\n:exit\n' > repl.in
./test-repl --pipe < repl.in > c.out 2> c.err
"$RODEO_REF" saddle < repl.in > ref.out 2> ref.err
cmp c.out ref.out
cmp c.err ref.err
printf '{"input":":help"}\n{}\n:exit\n' > repl.in
./test-repl --json < repl.in > c.out 2> c.err
"$RODEO_REF" saddle --json < repl.in > ref.out 2> ref.err
cmp c.out ref.out
cmp c.err ref.err
```
