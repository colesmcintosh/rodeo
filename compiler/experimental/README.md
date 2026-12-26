# Experimental C CLI

This standalone program exercises the argument parser and dispatch interface.
It leaves the installed command unchanged. Build it from the repository root.

```sh
mkdir -p target/c11
version=$(sed -n 's/^version = "\(.*\)"$/\1/p' Cargo.toml)
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror "-DRDC_VERSION=\"$version\"" \
    compiler/cli.c compiler/experimental/dispatch.c compiler/experimental/main.c \
    -o target/c11/rodeo-experimental
target/c11/rodeo-experimental help
```

Help, version and the `corral`/`pkg` stub write to stdout. Usage errors
(including `pack`) return 2 even if stderr fails. A failed stdout write
returns 101 with a short diagnostic in place of the reference's Rust panic.
The executable ignores SIGPIPE to detect broken pipes. Future child process
launchers should restore the default disposition before exec.

`main.c` starts with an empty callback table. Valid requests to run, build,
format, check or start a REPL return 69 with an explicit stderr diagnostic
until their respective callbacks are wired in. No file is opened for these
requests. Backends own command-specific output and return a status in
0..255. The dispatcher frees parsed arguments after the callback, flushes
both streams, and returns 1 for invalid statuses, parser allocation failure
or a stderr error on an otherwise successful command.

## Test

Supply a trusted local executable built from the frozen Rust commit
`e7d86308cdbdfdaebd032302244830ae95ac5271`. The script builds both tests
and the experimental executable in a temporary directory. It compares exit
codes and both output streams for terminal commands. Backend tests use only
the C callback table and the unwired C executable.

```sh
sh compiler/experimental/test.sh /absolute/path/to/frozen-rodeo
CFLAGS='-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all' \
    sh compiler/experimental/test.sh /absolute/path/to/frozen-rodeo
```
