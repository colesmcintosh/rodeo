# C11 compiler migration

The standalone lexer is the first component. It accepts a byte buffer and
returns tokens and recoverable errors. The [whole-file parser](programs.md)
builds a syntax tree from those tokens. The production `rodeo` command still
uses the Rust compiler for parsing, type checking and code generation.
Keep the existing C emitter's output and runtime ABI as the
target. A different frontend language alone won't speed up native programs.

## Native C checks

Run `make -C compiler test` from the repository root with GNU Make and a C11
compiler. No Rust or Cargo is required. Set `CC` to override `cc` or `CFLAGS`
to replace `-O2`. Use `make -C compiler all` to build without running.

The suite runs the component tests, experimental dispatch callbacks and
embedded runtime checks. It parses a complete example, compiles and runs
emitted C, and checks snapshots against the decoder. `test-snapshot-lists`
compares the bytes written for boxed and specialized lists using a temporary
file. Build outputs stay under `target/c11`. Diagnostics and decoded
snapshots use `sha256sum` or `shasum`. Builtin and generated program output
use `cmp`. The Rust differential tests remain separate.

Register a new suite in its own `compiler/components/NAME.mk`. GNU Make
includes these files in sorted order. Each file is build code and must
explicitly append its suite to `components`. For example, a suite that
uses the whole-file parser would declare

```make
components += NAME
$(out)/test-NAME: $(block_parser) program.c
```

The shared rules require `NAME.c`, `NAME.h` and `tests/NAME.c`. For extra
probes, append their filenames to `helpers` (relative to `compiler/tests/`)
and add explicit build and run rules in the same file. Attach extra checks
to `test` with a unique phony prerequisite. Unregistered component and test
files still fail the build.

## Run the lexer

```sh
make -C compiler lex
target/c11/lex < examples/hello.rodeo
```

The probe reads stdin, then prints tokens through EOF followed by diagnostics.
Each record starts with start/end scalar offsets, start line/column and end
line/column. Text fields are hex bytes, floats are hex f64 bits, durations
retain their units. Exit statuses are 0 for success, 1 for diagnostics
(invalid UTF-8 gives only `E0403`) and 2 for probe failures. This is a test
format, separate from the public CLI.

`rdc_lex` borrows identifiers from the original input. Keep that input alive
and immutable through `rdc_lex_free`. Decoded strings are length-delimited,
including escaped brace markers and embedded NULs. The compiler must keep
the default C numeric locale for `strtod`. The lexer never calls `setlocale`.

While the Rust reference is available, run `cargo test --locked -p rodeo --test c_lexer`.
The regular workspace suite includes this test. It builds both C programs,
checks every token, span, literal, diagnostic and fix against `lexer::lex`,
and exercises the examples, cookbook, benchmark sources and malformed inputs.
For memory checks, repeat the builds above replacing `-O2` with
`-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all`.
Keep deliberate crash tests separate from ordinary sanitizer runs.

## Stages and exit criteria

At the [reference commit](https://github.com/colesmcintosh/rodeo/commit/e7d86308cdbdfdaebd032302244830ae95ac5271),
`crates/rodeo/src` has 16 Rust files (10,478 lines including
unit tests). `rustyline` 14 is the sole direct dependency, used only for
interactive input. The lockfile pins 33 external packages including
platform-specific entries. The existing C runtime (`rodeo_rt.c` and
`rodeo_rt.h`, 2,760 lines) stays shared. Keep one working Rust reference and
one C candidate until the following comparisons pass.

| Stage | Reference files in `src/` | Required evidence |
| --- | --- | --- |
| 1. Lexing | `lexer.rs`, `span.rs` | Zero differences in the probe, including UTF-8 scalar positions, overflow, malformed escapes, comments, newline recovery and EOF. |
| 2. Parsing and formatting | `ast.rs`, `parser.rs`, `fmt.rs`, `diag.rs` | Add a C parse/format command. Compare ASTs, interpolation, recovery and the 256 nesting guard. Require byte-identical formatted files, a stable second pass and identical human and JSON diagnostics including deduplication. |
| 3. Checking | `types.rs`, `stdlib.rs`, `check.rs` | Run `rope` and `check --json` without a C toolchain on PATH. Match exit status, stdout and stderr including suggestions, scopes, enums, Result propagation, task signatures and REPL expression types. |
| 4. Native programs | `codegen.rs` | Emit C11 against the shared header. Compare generated C and run both outputs with identical flags and inputs. Preserve checked arithmetic, short circuiting, Result tags, boxed/native calls, JSON, streaming loops, literal lifetimes and split storage. Include same-key map updates (#99), indexed writes through aliases (#100) and safe sort-key caching with fallback (#102). |
| 5. CLI and driver | `lib.rs`, `main.rs`, `cli.rs`, `driver.rs` | Exercise every command and alias, `--` forwarding, `-o`, file and compiler failures, signals and cache races. Match cold, runtime-only and warm `ride` (#101). A warm hit must run without `cc`. |
| 6. REPL | `repl.rs`, `snap.rs` | Match piped, JSON and pseudo-terminal transcripts, multiline editing/history, interrupt/EOF, save/load, rollback and no replay of side effects. Round-trip the runtime's little-endian `RDSN` snapshots, including nested Result values. Reject truncation and bound depth and sizes. |
| 7. Distribution | `install.sh`, `scripts/package.py`, release workflow | Build and test the C compiler in a clean environment without Cargo/Rust. Verify both native archives and the public installer before retiring the Rust path. |

Use per-compilation storage with checked sizes and a separate session lifetime.
Do not borrow a released input from a REPL binding. Preserve all 34 unit and
124 integration tests at the baseline plus subsequent additions. Run
`cargo test --workspace --all-targets --locked` on Linux and macOS, port
library assertions to C tests, and replay the CLI cases against both binaries.
The integration targets cover `cli`, `diag`, `robust`, `cache_race`, `repl`,
`fmt_roundtrip`, `examples`, `cookbook`, `run`, `enum_payload`, `implicit_ok`,
`result_values`, `short_circuit`, `stream_loop`, `stdlib_sort`, `http`,
`json_errors`, `json_github`, `json_perf` and `map_perf`. Include malformed
input, allocator failure, concurrent cold builds and multi-worker order tests.

## Portability and release gates

* Keep the frontend in portable C11. Isolate Unix process, filesystem,
  terminal, clock and signal calls. The runtime uses pthreads, atomics,
  compiler TLS, platform stack queries and optional libcurl. Test Linux
  x86-64 and Apple silicon macOS, including loopback GET/POST, timeouts,
  ordered tasks and subprocesses with both output pipes full. Drain pipes
  concurrently. Keep non-HTTP binaries free of curl.
* Embed the runtime sources at build time. Pass `CC` and arguments directly.
  Keep `-O3 -std=c11 -pthread`, HTTP header detection and conditional
  `-DRD_WITH_CURL -lcurl`. Check the User-Agent version explicitly.
  Give the C cache a versioned namespace independent of Rust's `DefaultHasher`.
  Key on source, emitted C, snapshot extras, runtime/header, version, toolchain,
  flags and HTTP mode. Retain private default directories, symlink rejection,
  trusted `RODEO_CACHE` overrides, per-key locking and atomic publication.
* Measure both compilers on the same host. Record stripped bytes, peak RSS,
  `--version`, `rope`, cold/warm `brand`, all three `ride` states and standalone
  executable size and runtime. Use the [benchmark suite](../benchmarks/README.md)
  with identical fixtures, output checks and optimized Rust references.
  Separate compiler latency from program runtime. Require zero output
  differences. Investigate any repeated median time or memory regression over
  5% in two interleaved runs (at least 10 trials, 30 for startup). Target a
  smaller stripped compiler and no sustained regression before cutover.
  Only consider assembly for a measured bottleneck with a portable fallback.
* Replace Cargo's version/build metadata with one version source. Retain
  static Linux musl and ad hoc signed macOS archives, license notices,
  normalized contents, checksums, provenance and no-overwrite installation.
  Run `scripts/test-archive.sh` with a restricted PATH on both platforms.
  Keep the comparison programs and site independent of the compiler build.

Plan for multiple reviewed changes per stage. The largest maintenance costs
are matching diagnostics and evaluation order, preserving storage lifetimes,
and replacing the interactive editor. Budget several engineer-months for
parity and platform testing, revisiting estimates after parsing and checking.
Keep shared fixtures current in both implementations and remove the temporary
test oracle only when the independent C suite covers the same behavior.
