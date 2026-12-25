<p align="center">
  <img src="assets/banner.png" alt="Rodeo" width="100%">
</p>

<h1 align="center">Rodeo</h1>

<p align="center">
  <strong>A hyper-efficient, natively compiled language built for AI agents, with fast automation as its home turf.</strong><br>
  <em>Wide open performance. Everything typed.</em>
</p>

<p align="center">
  <img alt="Status: design phase" src="https://img.shields.io/badge/status-design%20phase-c2703e">
  <img alt="Target: native code" src="https://img.shields.io/badge/target-native%20code-3b5b7a">
  <img alt="Memory: regions, no GC" src="https://img.shields.io/badge/memory-regions%2C%20no%20GC-7d8b6a">
</p>

---

## Why Rodeo

Most languages are designed around what people find pleasant to read and write. Rodeo is designed around its main author: the AI agent. Agents generate code, read compiler output, and fix their own mistakes, so Rodeo optimizes for that loop.

Rodeo is a general-purpose language, and its flagship use case is the code agents write most often: fast automations and scripts. The goal is simple: be the language agents reach for first, because it's the fastest and easiest thing to get right.

- **Explicit by design.** Every binding, parameter, return type, and loop variable carries its type. Nothing important is left for the reader to infer, so an agent always knows exactly what a value is.
- **One obvious way.** A small grammar with curly braces and no semicolons, so there are fewer ways to write the same thing and fewer ways to get it wrong.
- **Errors an agent can act on.** Diagnostics are planned as structured data (JSON) that names the problem, its location, and the fix, so an agent can correct its code without guessing.
- **Fast to start, fast to run.** Ahead-of-time compilation to native machine code, with near-instant startup for scripts that run constantly.
- **Batteries included.** HTTP, JSON, files, processes, time, environment, and concurrency are planned for the standard library, so automation scripts need no package installs.

## A taste of Rodeo

> The syntax below is a design draft. It will change as the language is specified and tested with models.

```rust
struct Repo { name: str, stars: i64 }

fn popular_repos(login: str, min_stars: i64) -> !void {
    let url: str = "https://api.github.com/users/{login}/repos"
    let res: http.Response = http.get(url)?          // ? passes the error up to the caller
    let repos: [Repo] = json.parse<[Repo]>(res.body)?

    for repo: Repo in repos where repo.stars >= min_stars {
        print("{repo.name}: {repo.stars}")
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

## Status

**Rodeo is in early design. There is nothing to run yet.** No compiler, interpreter, or toolchain exists, and the syntax shown here is provisional. Design decisions, with dates and reasoning, are recorded in [DESIGN.md](DESIGN.md).

## Roadmap

- [ ] Language specification: grammar, types, semantics, and memory model
- [ ] Lexer
- [ ] Parser and AST
- [ ] Type checker with structured (JSON) diagnostics
- [ ] Native backend
- [ ] Standard library: `http`, `json`, `fs`, `proc`, `time`, `env`, `task`
- [ ] Tooling: CLI, REPL, and formatter
- [ ] Benchmarks against existing languages on automation workloads

## License

To be decided.
