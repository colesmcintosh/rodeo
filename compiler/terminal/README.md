# Experimental saddle terminal adapter

`rdc_repl_stdio` wraps the C input loop for the single-threaded CLI. Call it
before reading from stdin. Session state, evaluation and file operations stay
with the caller's request handler. No installed command uses this adapter.

The adapter checks that standard input and output refer to the same
foreground terminal. It never opens another terminal. JSON and redirected
streams use the ordinary input loop. Dumb terminals and systems without a
known UTF-8 locale use cooked prompts. Once editing starts, failures return
a status to the caller. Replaying a partial command through the stream
reader could execute unintended input.

Each edit uses a thread-local UTF-8 character locale and temporary termios
settings. The editor restores both before dispatch. It defers common
termination and job-control signals during cleanup and re-delivers them
with the previous dispositions. External SIGINT follows the caller's
disposition. The Ctrl-C key cancels both the edited line and pending input.
Ctrl-D deletes at the cursor or exits on an empty line.

## Editing

* Arrows, Home/End, Backspace, Delete, Ctrl-A/B/E/F, Ctrl-U/K/W and Ctrl-P/N
  support cursor movement, deletion and recall. History holds the last 100
  nonempty physical lines in memory, skipping consecutive duplicates.
  Up then Down restores a draft and its cursor. History ends with the REPL.
* Ctrl-T swaps the characters on either side of the cursor and places it
  after the pair. At the end of a line it swaps the last two characters.
  It does nothing at the start or when fewer than two characters exist.
* UTF-8 movement groups zero-width marks with the preceding character and
  uses the system's `wcwidth`. The display scrolls horizontally on long
  lines. Single-line printable bracketed paste inserts without submission.
* Unsupported keys and unsupported pastes ring the bell. Multiline paste,
  advanced key bindings, search, undo, full Unicode grapheme handling,
  wrapped-line redraw and live resize remain incomplete. The adapter
  expects an ANSI-compatible terminal and a usable width for the prompt.
* Terminal recovery requires a live device and a catchable signal. Cleanup
  cannot be guaranteed after SIGKILL, SIGSTOP, fatal faults or disconnect.
  Disabling bracketed paste is best effort if the output queue fails.
  Resuming after a job-control stop can return an I/O error.

## Standalone verification

Run from the repository root. Set `RODEO_REF` to the trusted executable
built from `e7d86308cdbdfdaebd032302244830ae95ac5271`. The test probe
has no evaluator. Only the tests require Python 3 and its standard library.

```sh
mkdir -p target/c11
cc -std=c11 -Wall -Wextra -Wpedantic -Werror -O2 -UNDEBUG \
    compiler/repl.c compiler/terminal/terminal.c compiler/terminal/test.c \
    -o target/c11/test-terminal
python3 compiler/terminal/pty_test.py target/c11/test-terminal "$RODEO_REF"
```

For memory checks replace `-O2` with `-O1 -g -fno-omit-frame-pointer
-fsanitize=address,undefined -fno-sanitize-recover=all`. The tests create
private pseudo-terminals, compare raw transcripts with the frozen CLI and
check the saved attributes after exits, cancellation, failures and signals.
