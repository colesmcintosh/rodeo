Here is the Rodeo v0 primer:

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


Write these 6 automations in Rodeo. Output code only (Rodeo line comments starting with // are fine to label each program). Separate the programs with a comment line "// ===== N =====".

1. Fetch a JSON API (https://api.github.com/users/colesmcintosh/repos), parse it into a list of repos, and print the names of repos with more than 10 stars.
2. Read a CSV file "sales.csv" with columns name,amount and write a summary file "summary.txt" containing the row count and the total of the amount column.
3. Run the shell command "git log --oneline -n 5" and parse its output into a list of (hash, message) pairs, then print each message.
4. Fetch many URLs concurrently (the list comes from the command-line arguments), with a 5 second timeout per request, and print each URL with its HTTP status code.
5. Fetch a URL, retrying up to 5 times with exponential backoff (1s, 2s, 4s, ...) when the request fails.
6. Walk a directory tree starting at "." and total file sizes by file extension, then print each extension with its total bytes.
