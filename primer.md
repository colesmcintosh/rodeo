# Rodeo v0 primer

Rodeo is a statically typed, ahead-of-time compiled language for AI agents writing fast automations.
Memory is managed by regions (arenas): no garbage collector, no borrow checker.
Syntax: curly braces, no semicolons. EVERY binding, parameter, return type, loop variable, and match payload is explicitly typed.
Source files use `.rodeo`. Full rules: [`SPEC.md`](SPEC.md). Agent one-pager: [`llms.txt`](llms.txt).

## Bindings
```
let n: i64 = 42
var count: i64 = 0                 // var = reassignable, let = frozen name
let name: str = "rodeo"
let ok: bool = true
let ratio: f64 = 0.5
let xs: [i64] = [1, 2, 3]          // list; xs.push(4) is allowed on let
let m: {str: i64} = {"a": 1}       // map
let timeout: Duration = 5s         // also 200ms, 2m, 1h
```

`let` freezes the binding, not list/map/struct contents.

## Types
```
struct Repo { name: str, stars: i64 }
struct User { login: str, repos: [Repo] }
enum Status { Ready, Failed(msg: str) }
enum Shape { Rect(width: f64, height: f64) }

let repo: Repo = Repo { name: "rodeo", stars: 1 }
let s: Status = Failed(msg: "nope")
let r: Shape = Rect(width: 2.0, height: 3.0)
```
Primitive types: `i64`, `f64`, `bool`, `str`, `void`, `Duration`, `Error`. `[T]` is a list, `{K: V}` is a map. `!T` means `T` or `Error`.

## Functions and errors
```
fn add(a: i64, b: i64) -> i64 { return a + b }

fn load(url: str) -> !User {        // !T = returns T or an Error
    let res: http.Response = http.get(url)?   // ? passes the error up to the caller
    if !res.ok {
        return Err(error: Error("HTTP {res.status}"))
    }
    return json.parse<User>(res.body)?
}

fn main() -> !void {
    match load("https://example.com/user.json") {
        Ok(value: User) => print(value.login),
        Err(error: Error) => print(error.msg),
    }
}
```

`http.get(url)?` propagates transport errors. A 404 still returns a response, so check `res.ok` before decoding the body.

Construct errors with `Error("message")`. Match `!T` as `Ok(value: T)` / `Err(error: Error)`.
Returning a plain `T` from a `!T` function is treated as `Ok`.
A `!void` function succeeds by reaching the end of its body or by `return`. Do not write `Ok(value: void)`.
A `!T` may be stored in a binding and must be consumed by `?`, `match`, or `return`.

## Control flow
```
match s {
    Ready => print("ready"),
    Failed(msg: str) => print(msg),
}

for repo: Repo in user.repos where repo.stars > 10 {   // where filters the loop
    print("{repo.name}: {repo.stars}")                 // {expr} interpolates inside strings
}

for i: i64 in 0..3 { print(str(i)) }                  // 0, 1, 2

if count > 0 { print("some") } else { print("none") }
while count < 3 { count = count + 1 }
```

`&&` and `||` short-circuit. The right operand is evaluated only when the left operand does not already decide the result.

Literal `{` in a string is written `\{`.

## Standard library
Modules are always in scope: `http`, `json`, `fs`, `proc`, `time`, `env`, `task`.

```
fs.read(path: str) -> !str
fs.write(path: str, contents: str) -> !void
fs.walk(path: str) -> ![fs.Entry]          // Entry has path, is_file, is_dir, size
env.args() -> [str]                       // does not include the program name
proc.run(args: [str]) -> !proc.Output     // argument list, no shell; nonzero exit is Error
time.sleep(d: Duration) -> void
json.parse<T>(s: str) -> !T
json.stringify<T>(value: T) -> str
http.get(url: str) -> !http.Response      // Response has status, body, ok; 404 is not an Error
http.get_timeout(url: str, timeout: Duration) -> !http.Response
http.post(url: str, body: str) -> !http.Response
task.spawn(f, arg) -> task.Handle<U>
task.join(handle: task.Handle<U>) -> U
task.map(xs, f)                           // parallel map; f is a named function
// let h: task.Handle<i64> = task.spawn(double, 21)
```

Methods: `xs.push(x)`, `xs.len()`, `xs.sort()`, `xs.sort_by(key)`, `xs.join(sep)`, `n.fmt(2)`, `s.lines()`, `s.split(sep)`, `m.keys()`, `m.get_or(k, default)`.
Parse numbers with `i64.parse(s)` and `f64.parse(s)`. Print with `print(s)`.

For fields that allow surrounding spaces, use `i64.parse(s.trim())` and handle the `!i64` result. String lengths and slice offsets count bytes. Slice at UTF-8 code point boundaries.

For a recursive file listing, filter `fs.walk` entries with `entry.is_file`. The walk includes directories and its starting path.

Tools: `rodeo ride` (`run`), `rodeo brand` (`build`), `rodeo wrangle` (`fmt`), `rodeo rope` (`check`), `rodeo saddle` (`repl`), `rodeo corral` (`pkg`).
