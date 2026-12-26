<p align="center">
  <img src="assets/banner.png" alt="Rodeo" width="100%">
</p>

<h1 align="center">Rodeo</h1>

<p align="center">
  <strong>A hyper-efficient, natively compiled language built for AI agents, with fast automation as its home turf.</strong><br>
  <em>Wide open performance. Everything typed.</em>
</p>

<p align="center">
  <img alt="Status: v0" src="https://img.shields.io/badge/status-v0-c2703e">
  <img alt="Target: native code" src="https://img.shields.io/badge/target-native%20code-3b5b7a">
  <img alt="Memory: regions, no GC" src="https://img.shields.io/badge/memory-regions%2C%20no%20GC-7d8b6a">
</p>

---

## Why Rodeo

Most languages are designed around what people find pleasant to read and write. Rodeo is designed around its main author: the AI agent. Agents generate code, read compiler output, and fix their own mistakes, so Rodeo optimizes for that loop.

Rodeo is a general-purpose language, and its flagship use case is the code agents write most often: fast automations and scripts. The goal is simple: be the language agents reach for first, because it's the fastest and easiest thing to get right.

- **Explicit by design.** Every binding, parameter, return type, and loop variable carries its type. Nothing important is left for the reader to infer, so an agent always knows exactly what a value is.
- **One obvious way.** A small grammar with curly braces and no semicolons, so there are fewer ways to write the same thing and fewer ways to get it wrong.
- **Errors an agent can act on.** Diagnostics are structured JSON that names the problem, its location, and the fix, so an agent can correct its code without guessing.
- **Fast to start, fast to run.** Ahead-of-time compilation to native machine code, with a content-hashed cache so unchanged scripts re-run immediately.
- **Batteries included.** HTTP, JSON, files, processes, time, environment, and concurrency ship in the standard library, so automation scripts need no package installs.

## Quickstart

You need Rust 1.85 or later (`cargo`) and a C compiler (`cc` / `clang`). Programs that use `http` also need libcurl development headers (`libcurl4-openssl-dev` on Debian/Ubuntu; the macOS SDK already ships them). HTTP is linked in-process against libcurl only for those programs.

```
./install.sh
export PATH="$HOME/.cargo/bin:$PATH"
rodeo ride examples/hello.rodeo
```

```
$ rodeo ride examples/hello.rodeo
hello
$ rodeo rope --json examples/hello.rodeo
$ rodeo wrangle examples/hello.rodeo
```

### Try it interactively

```
$ rodeo saddle
saddle> let n: i64 = 42
saddle> n
=> 42 : i64
```

`rodeo repl` is the same command. Agents can drive a session with `rodeo saddle --json`.

Agents should load [`llms.txt`](llms.txt). The full language is in [`SPEC.md`](SPEC.md). A short tour is in [`primer.md`](primer.md). Worked automations live in [`cookbook/`](cookbook/).

Commands: `rodeo ride` (`run`), `rodeo brand` (`build`), `rodeo wrangle` (`fmt`), `rodeo rope` (`check`), `rodeo saddle` (`repl`), `rodeo corral` (`pkg`).

Rodeo caches compiled scripts in a private per-user directory (`$XDG_CACHE_HOME/rodeo`, or `$HOME/.cache/rodeo`). Cache keys include generated C and runtime content, so compiler changes invalidate old binaries. Set `RODEO_CACHE` only to a trusted directory: cached binaries are executed directly.

## A taste of Rodeo

```rust
struct Repo { name: str, stargazers_count: i64 }

fn popular_repos(login: str, min_stars: i64) -> !void {
    let url: str = "https://api.github.com/users/{login}/repos"
    let res: http.Response = http.get(url)?          // ? passes the error up to the caller
    let repos: [Repo] = json.parse<[Repo]>(res.body)?

    for repo: Repo in repos where repo.stargazers_count >= min_stars {
        print("{repo.name}: {repo.stargazers_count}")
    }
}

fn main() -> !void {
    let login: str = "colesmcintosh"
    popular_repos(login, 10)?
}
```

- `let` is immutable and `var` is mutable.
- `!T` means the function returns a `T` or an error, and `?` propagates that error to the caller.
- `where` filters a loop, and `{expr}` interpolates inside strings.

## Design goals

| Goal | Approach |
| --- | --- |
| **Clarity for agents** | Explicit types everywhere, a small and regular grammar, and structured diagnostics. Clarity for agents comes before readability for humans. |
| **Native performance** | Ahead-of-time compilation to machine code. The goal is to beat Rust on speed and memory for automation workloads. |
| **Lean memory** | Region (arena) allocation: memory is taken in large blocks and freed all at once. No garbage collector and no borrow checker. |
| **Fast automations** | Built-in HTTP, JSON, filesystem, process, time, environment, and concurrency support, with efficient I/O and parsing. |
| **Good to work with** | Short, direct programs, errors that say exactly what to fix, and tooling that makes the generate, check, and fix loop quick. |

## Cookbook

[`cookbook/`](cookbook/) has six runnable recipes: GitHub repo ranking, CSV reports, log scans, parallel uptime checks, duplicate files, and git stats. Each recipe is a single `.rodeo` file with fixtures and sample output.

## Status

**Rodeo v0 compiles `.rodeo` files to native binaries.** `ride`, `brand`, `wrangle`, `rope`, and `saddle` work today. `corral` is a stub: v0 programs use the standard library and need no packages.

## Roadmap

- [x] Language specification: grammar, types, semantics, and memory model
- [x] Lexer
- [x] Parser and AST
- [x] Type checker with structured (JSON) diagnostics
- [x] Native backend
- [x] Standard library: `http`, `json`, `fs`, `proc`, `time`, `env`, `task`
- [x] Tooling: CLI and formatter
- [x] REPL
- [ ] Benchmarks against existing languages on automation workloads

## License

MIT. See [LICENSE](LICENSE).
