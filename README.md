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
  <a href="SPEC.md">Language spec</a>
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

Install from source. You'll need Git, Rust 1.85 or later (`cargo` and `rustc`), and a C compiler (`cc`, such as Clang or GCC).

```sh
git clone https://github.com/colesmcintosh/rodeo.git
cd rodeo
./install.sh
export PATH="$HOME/.cargo/bin:$PATH"

rodeo ride examples/hello.rodeo
# hello
```

HTTP programs additionally require libcurl development headers (`libcurl4-openssl-dev` on Debian/Ubuntu; the macOS SDK provides them). Only programs using HTTP link against libcurl.

### The CLI

| Command | Standard alias | What it does |
| --- | --- | --- |
| `ride` | `run` | Compile and run a program |
| `brand` | `build` | Build a native executable |
| `rope` | `check` | Type-check source; supports JSON diagnostics |
| `wrangle` | `fmt` | Format source |
| `saddle` | `repl` | Start an interactive session |
| `corral` | `pkg` | Package manager (stub in v0) |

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

Give your agent [**`llms.txt`**](llms.txt) ([raw text](https://raw.githubusercontent.com/colesmcintosh/rodeo/main/llms.txt)). Everything it needs to get started is in one compact reference.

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

## Roadmap

Rodeo is v0. The language compiles to native binaries, and its principal CLI tools and REPL work today. Package management is not implemented yet; v0 programs use the built-in standard library.

- [x] Language specification, lexer, parser, and AST
- [x] Type checker with structured JSON diagnostics
- [x] Native backend and compiled-script cache
- [x] Automation standard library
- [x] CLI, formatter, and REPL
- [ ] Comparative benchmarks and targeted performance improvements

## License

Rodeo is open source under the [MIT license](LICENSE).
