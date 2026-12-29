<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/rodeo-mark-dark.webp">
    <source media="(prefers-color-scheme: light)" srcset="docs/rodeo-mark.webp">
    <img src="docs/rodeo-mark.webp" alt="Rodeo bucking bronco" width="168">
  </picture>
</p>

<h1 align="center">Rodeo</h1>

<p align="center">
  <strong>Native code. Explicit types. Built for agents.</strong><br>
  A lightweight programming language for fast automations.
</p>

<p align="center">
  <a href="https://colesmcintosh.github.io/rodeo/">Website</a> &middot;
  <a href="#quickstart">Quickstart</a> &middot;
  <a href="llms.txt">Agent reference</a> &middot;
  <a href="cookbook/">Cookbook</a> &middot;
  <a href="SPEC.md">Language spec</a> &middot;
  <a href="#benchmarks">Benchmarks</a>
</p>

<p align="center">
  <img alt="Status: v0" src="https://img.shields.io/badge/status-v0-8a5634?style=flat-square">
  <img alt="Target: native code" src="https://img.shields.io/badge/target-native%20code-6b503a?style=flat-square">
  <img alt="License: MIT" src="https://img.shields.io/badge/license-MIT-58614c?style=flat-square">
</p>

---

Rodeo is a general-purpose language designed around the way AI agents write software: generate code, check it, fix it, and run it.

Types are explicit by design. The grammar is deliberately small. Compiler errors can be read as structured JSON, and programs compile ahead of time to native machine code. Common automation tools come with the language, so there is no need to install a package for reading files, calling an API, parsing JSON, or running a subprocess.

The goal: make fast, reliable automation the obvious thing to write.

## A taste of Rodeo

Read a GitHub-shaped JSON fixture into typed structs and filter the results. No imports, extra packages, or network requests.

```rust
struct Repo { name: str, stargazers_count: i64 }

fn main() -> !void {
    let raw: str = fs.read("cookbook/01-github-repos/repos.json")?
    let repos: [Repo] = json.parse<[Repo]>(raw)?

    for repo: Repo in repos where repo.stargazers_count >= 10 {
        print("{repo.name}: {repo.stargazers_count}")
    }
}
```

Save as `taste.rodeo` in the repository root and run it against the bundled [sample data](cookbook/01-github-repos/repos.json):

```sh
rodeo ride taste.rodeo
# rodeo: 42
# agent-protocol: 17
```

- `let` fixes a binding; `var` allows reassignment.
- `!T` returns a value of type `T` or an error. `?` propagates the error.
- Types are required on bindings, function parameters and returns, loop variables, and match payloads.
- `where` filters a loop; `{expr}` interpolates into a string. No semicolons.

## Why Rodeo?

| Principle | What it means in practice |
| --- | --- |
| **Less room for guessing** | Explicit types and a small, regular grammar keep the important information in the source. |
| **Native execution** | Ahead-of-time compilation through C to machine code. A content-hashed cache reuses compiled scripts. |
| **Lean memory** | Region (arena) allocation, with no garbage collector or borrow checker. |
| **Actionable errors** | Structured diagnostics report what went wrong, where, and how to fix it when a repair is known. |
| **Automation out of the box** | The standard library covers HTTP, JSON, filesystem, subprocesses, environment, time, and concurrency. |

Rodeo's performance target is to beat Rust on speed and memory for automation workloads. That's an engineering goal, not a benchmark claim. See the [roadmap](#roadmap).

## Quickstart

Download [Linux x86-64](https://github.com/colesmcintosh/rodeo/releases/download/v0.1.1/rodeo-x86_64-unknown-linux-musl.tar.gz) or [macOS for Apple silicon](https://github.com/colesmcintosh/rodeo/releases/download/v0.1.1/rodeo-aarch64-apple-darwin.tar.gz). Both archives include the compiler and `hello.rodeo`. No Rust or Cargo required.

The [live installer](https://colesmcintosh.github.io/rodeo/install.sh) tracks the current published release and installs the verified compiler in `~/.local/bin`. The download links above and [installer snapshot](docs/install.sh) can predate a source tag. For a specific version, [verify the tagged release](INSTALL.md#verify-a-tagged-release).

```sh
curl -fsSL https://colesmcintosh.github.io/rodeo/install.sh | sh
export PATH="$HOME/.local/bin:$PATH"
rodeo --version
```

Rodeo compiles through C. New builds need a C toolchain with `cc` and a linker. HTTP programs also need libcurl development files. See [platform setup, checksums, and source installation](INSTALL.md).

```sh
printf 'fn main() -> !void {\n    print("hello")\n}\n' > hello.rodeo
rodeo ride hello.rodeo
# hello
```

### The CLI

| Command | Standard alias | What it does |
| --- | --- | --- |
| `ride` | `run` | Compile and run a program |
| `brand` | `build` | Build a native executable |
| `rope` | `check` | Type-check source; supports JSON diagnostics |
| `wrangle` | `fmt` | Format source |
| `saddle` | `repl` | Start an interactive session |
| `corral` | `pkg` | Package manager (stub in v0) |

From a source checkout, try these commands with the bundled examples.

```sh
rodeo rope --json examples/hello.rodeo
rodeo wrangle examples/hello.rodeo
rodeo brand examples/hello.rodeo -o hello
./hello
```

Pass script arguments after the source file, with an optional `--` separator:

```sh
rodeo ride examples/wordcount.rodeo -- examples/wordcount.txt
```

Compiled scripts are cached in a private user directory (`$XDG_CACHE_HOME/rodeo` or `$HOME/.cache/rodeo`). Cache keys include generated C and the runtime. Set `RODEO_CACHE` only to a trusted location: the compiler executes cached binaries directly.

## For agents

Give your agent [**`llms.txt`**](llms.txt) from the same tag as the compiler. The [development copy](https://raw.githubusercontent.com/colesmcintosh/rodeo/main/llms.txt) follows `main`.

Generate a `.rodeo` file, run `rodeo rope --json`, repair any diagnostics, then run `rodeo ride`. An agent can also maintain an interactive session with a line-delimited JSON interface:

```sh
printf '%s\n' 'let n: i64 = 42' 'n' | rodeo saddle --json
```

For a human-friendly REPL, run `rodeo saddle`. Start learning the syntax with the [primer](primer.md) or read the complete [language specification](SPEC.md).

## Field guide

Seven standard-library modules are always in scope. No imports are needed.

| Module | Built-in capabilities |
| --- | --- |
| `fs` | Read, write, and walk files |
| `json` | Typed parsing and serialization |
| `http` | HTTP requests and timeouts |
| `proc` | Subprocesses with argument lists |
| `env` | Command-line arguments and environment |
| `time` | Durations, timing, and sleep |
| `task` | Spawn, join, and parallel map |

The [cookbook](cookbook/) includes six real automation recipes with source, fixtures, and expected output:

- [GitHub repo rankings](cookbook/01-github-repos/): HTTP, typed JSON, and sorting.
- [CSV reports](cookbook/02-csv-report/): parse sales data, group totals, and write a report.
- [Log scans](cookbook/03-log-scan/): count errors and fail a CI gate when the error rate is too high.
- [Uptime checks](cookbook/04-uptime-check/): parallel requests with timeouts.
- [Duplicate file detection](cookbook/05-dupe-finder/): walk directories and group files by content.
- [Git statistics](cookbook/06-git-stats/): run Git commands and summarize commit history.

## Benchmarks

Five languages, 11 automation workloads. Median elapsed time in milliseconds (lower is better), including native program or interpreter launch but excluding compilation.

| Workload | Rodeo | Rust | Go | Python | Node |
| --- | ---: | ---: | ---: | ---: | ---: |
| Hello startup | **0.90** | 1.11 | 1.45 | 13.38 | 78.61 |
| JSON (50 KB) | 1.25 | **1.18** | 2.28 | 55.63 | 70.00 |
| JSON (51.6 MB) | 257.31 | **134.99** | 308.44 | 605.31 | 381.55 |
| CSV (1M rows) | 523.42 | **60.86** | 133.06 | 510.61 | 532.06 |
| Word frequency (100 MB) | 2351.44 | **353.03** | 809.98 | 1541.79 | 1512.58 |
| Directory walk (100k files) | 272.11 | **119.77** | 217.03 | 348.11 | 417.42 |
| String build (500k appends) | 78.58 | **22.10** | 135.80 | 161.90 | 230.56 |
| Map (1M inserts + lookups) | 1039.11 | 1364.33 | **908.30** | 1137.86 | 1398.18 |
| Subprocess (200) | 163.40 | **142.48** | 162.91 | 206.09 | 359.19 |
| HTTP (500 GETs) | 16.13 | **8.73** | 15.95 | 123.57 | 239.83 |
| Parallel CPU (8 workers) | 20.98 | **18.25** | 22.05 | 407.13 | 181.04 |

Rodeo's stripped hello executable is **86.9 KiB** (Rust: 329.4 KiB; Go: 1,471.9 KiB). Its warm native build of hello took 47.14 ms and cached `rodeo ride` took 1.97 ms. These measurements are workload-specific: Rodeo leads on startup and has a small binary footprint, while Rust leads most heavier workloads. CSV and word frequency are the largest performance gaps.

Measured on Linux x86-64 at Rodeo [`d520074`](https://github.com/colesmcintosh/rodeo/commit/d520074edc930c4bf0d71cc007b5ba2edf5782aa), AMD EPYC 9V74, 9 available CPUs; 600 timed runs, 55 warmups, all outputs verified. Bold marks the lowest observed median; ranges can overlap. [Full results, peak memory, build times, raw data and reproducible harness](benchmarks/README.md).

## Roadmap

Rodeo is v0. The language compiles to native binaries, and its principal CLI tools and REPL work today. Package management is not implemented yet; v0 programs use the built-in standard library.

- [x] Language specification, lexer, parser, and AST
- [x] Type checker with structured JSON diagnostics
- [x] Native backend and compiled-script cache
- [x] Automation standard library
- [x] CLI, formatter, and REPL
- [x] Reproducible comparative benchmark suite
- [ ] Targeted performance improvements

## Contributing

Humans and AI agents are welcome. See [Contributing to Rodeo](CONTRIBUTING.md) to report a bug, run checks or open a pull request.

## License

Rodeo is open source under the [MIT license](LICENSE).
