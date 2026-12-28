# Rodeo comparative benchmarks

This is a Linux benchmark suite for automation tasks, not a language ranking. Each implementation performs the same defined workload and emits the same byte-for-byte verified observable result. The benchmark input files are generated locally, not committed or downloaded. Every measurement includes process launch and execution, but excludes build time unless explicitly labeled build/`ride`. Results are specific to the commit, machine, flags and runtime versions recorded in the JSON.

## Measure a prebuilt Rodeo compiler

From the repository root, use Python 3.9+ and an existing Rodeo executable. Fresh v0.1.0 builds still need a C toolchain (`CC` or `cc`, headers, assembler and linker). This mode skips Cargo, Rust, Go and Git.

```sh
python3 benchmarks/compile.py --rodeo-bin /path/to/rodeo --rodeo-source v0.1.0 \
  --workdir /tmp/rodeo-cache-bench --output /tmp/rodeo-cache.json \
  --trials 7 --ride-trials 30
```

Each `--trials` round times two `ride hello` runs in shuffled order, one with an empty cache and one seeded with only the matching `rt-*/rodeo_rt.o`. An untimed primer supplies the object and the populated executable cache for `--ride-trials` warm runs. Object copying is outside the timer. The script overrides `RODEO_CACHE` in a fresh temporary directory, checks exit status and exact `hello\n` stdout on every run, and removes the temporary caches afterward.

The JSON contains raw milliseconds, cache sizes, tool versions and separate SHA-256 hashes for the executable and hello fixture. `--rodeo-source` is an optional user-supplied origin label (null if omitted). The checkout revision is never attributed to a supplied compiler.

Both the timed run and `--preflight-only` compare the prebuilt compiler and
hello fixture hashes before the version probe and after the last run.
The harness discards the result if either hash differs. Keep both files fixed
throughout a run. The endpoint checks cannot detect a temporary replacement
that is restored before the final check.

## Reproduce the comparative benchmarks

Install `rustc`/`cargo` (tested 1.101.0), Go (tested 1.27.3), Python 3 (standard library only; tested 3.12.16), Node.js (tested 24.24.0), a C compiler, `strip` (binutils), and libcurl development headers. Linux x86-64 is the measured platform; other Linux architectures may work. No benchmark setup changes the user's package manager or global environment. The Rust comparison uses `serde_json` with its independent lockfile; the Go, Python and Node references use standard libraries. Build and fixture generation may require several GB of scratch disk and several minutes. Use a quiet machine and a dedicated temporary directory, never point this at a directory with existing user data.

```sh
python3 benchmarks/run.py --workdir /tmp/rodeo-bench --output /tmp/rodeo-results.json
python3 benchmarks/compile.py --workdir /tmp/rodeo-compile-bench --output /tmp/rodeo-compile-results.json
```

For a smoke test, pass `--trials 1 --startup-trials 1 --warmups 0` to `run.py`. `--modes` selects workloads. Full runs default to 10 timed runs per language and task, 20 for hello-world startup and one discarded warmup; language order is randomized with a deterministic seed, interleaved within each task. A tiny C process wrapper uses `posix_spawnp`, `CLOCK_MONOTONIC` and Linux `wait4` to record elapsed milliseconds and peak RSS in KiB. The launcher verifies exit status and stdout independently against deterministic expected output on **every** warmup and timed run. The expected output and fixture SHA-256s are recorded. Peak RSS is the operating system's reported maximum for the process and waited-for child usage, not aggregate simultaneous worker memory (notably Python multiprocessing). HTTP uses a local Go server that returns a small deterministic body; no external network requests or API costs are incurred. All runs include file reads and process startup with a warm filesystem cache, not disk-cold I/O.

### Workloads

| Workload | Work performed |
| --- | --- |
| Startup | Standalone `hello` program, including process launch |
| JSON small / large | Decode 500 / 505,000 records into an array; sum ids, quantities and category lengths |
| CSV | 1,000,000 unquoted ASCII rows; parse two integers, count rows, sum values and category lengths |
| Word frequency | ~100 MB deterministic ASCII words; count frequencies and print descending top 20 with lexical tie-break |
| Directory walk | 100,000 deterministic small files, recursive count and byte total |
| String build | 500,000 appended lines; length and edge substrings |
| Map operations | 1,000,000 string-key inserts and 1,000,000 lookups; sum values |
| Subprocess | 200 direct `/bin/echo` invocations and sum decoded results |
| HTTP | 500 loopback GETs, 8 workers, keep-alive, sum bodies |
| CPU parallel | Eight independent prime counts via trial division, eight workers, sum totals |

Idiomatic implementation choices are intentionally visible in the source. For example CSV and word frequency use streaming Go/Python while Rodeo and Rust can read the complete file, and JS may process a whole buffer; allocation behavior is part of the comparison. The HTTP reference in Rust uses an explicit loopback HTTP/1.1 connection with Content-Length, while the others use their standard clients or Rodeo's HTTP runtime. They test the same requests/results, not a general Internet HTTP client comparison. Python uses a process pool for CPU work; Node uses workers; the OS memory metric is not total parallel memory. Binary footprint is shown both as-built and stripped consistently with `strip --strip-all`. The standalone hello binaries are comparable; the multi-workload native binaries differ in what they include (Rodeo HTTP is separate to avoid penalizing programs that never use it). Do not interpret Python or Node script byte lengths as standalone runtime sizes.

`compile.py` separately times standalone hello compilation using fresh isolated tool caches or primed caches, verifies every binary's output, and measures `rodeo ride` cold and warm. Compilation is not included in runtime tables. It does not compare interpreter startup as compilation.

This is a new reproducible baseline. Different inputs, toolchains and machines are not directly comparable; do not infer longitudinal changes from measurements of a different fixture or environment.

## First published results

- [Complete scoreboard and build times](results/summary-d520074.md)
- [Raw runtime/peak-RSS trials and fixture hashes](results/linux-x86_64-d520074.json)
- [Raw build and ride trials](results/compile-linux-x86_64-d520074.json)

Regenerate the scoreboard directly from the raw JSON:

```sh
python3 benchmarks/report.py benchmarks/results/linux-x86_64-d520074.json benchmarks/results/compile-linux-x86_64-d520074.json
```
