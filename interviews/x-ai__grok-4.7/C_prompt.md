Here is the draft primer for Rodeo, a new programming language whose primary writers are AI agents (used mostly for fast automations and scripting):

# Rodeo v0 primer (draft)

Rodeo is a statically typed, ahead-of-time compiled language for AI agents writing fast automations.
Memory is managed by regions (arenas): no garbage collector, no borrow checker.
Syntax: curly braces, no semicolons. EVERY binding, parameter, return type, and loop variable is explicitly typed.

## Bindings
```
let n: i64 = 42
var count: i64 = 0                 // var = mutable, let = immutable
let name: str = "rodeo"
let ok: bool = true
let ratio: f64 = 0.5
let xs: [i64] = [1, 2, 3]          // list
let m: {str: i64} = {"a": 1}       // map
```

## Types
```
struct Repo { name: str, stars: i64 }
struct User { login: str, repos: [Repo] }
enum Status { Ok, Failed(msg: str) }
```
Primitive types: i64, f64, bool, str, void. `[T]` is a list, `{K: V}` is a map.

## Functions and errors
```
fn add(a: i64, b: i64) -> i64 { return a + b }

fn load(url: str) -> !User {        // !T = returns T or an Error
    let res: http.Response = http.get(url)?   // ? passes the error up to the caller
    return json.parse<User>(res.body)?
}

fn main() -> !void { ... }
```

## Control flow
```
match s {
    Ok => print("ok"),
    Failed(msg: str) => print(msg),
}

for repo: Repo in user.repos where repo.stars > 10 {   // where filters the loop
    print("{repo.name}: {repo.stars}")                 // {expr} interpolates inside strings
}

if count > 0 { print("some") } else { print("none") }
```

## Standard library
Modules: `http`, `json`, `fs`, `proc` (run shell commands), `time`, `env`, `task` (concurrency).
Shown so far: `http.get(url) -> !http.Response` (with a `.body: str` field), `json.parse<T>(s) -> !T`, `print(s)`.
Other functions are not specified yet.


From an AI agent's point of view, answer briefly (under 400 words):
1. What in this primer is ambiguous or underspecified?
2. What would make you generate correct Rodeo code more reliably?
3. A design goal is that Rodeo should feel like a genuinely cool, enjoyable language to use, for AI agents specifically. What would make Rodeo feel great or satisfying for an agent to write? Consider things like concise idioms for common automation tasks, error messages that say exactly what to fix, tooling, and naming with personality.
