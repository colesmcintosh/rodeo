# Rodeo v0 language specification

This is the complete v0 language. If a form is not listed here, it is not in Rodeo.

Rodeo is statically typed, ahead-of-time compiled, and uses region (arena) memory: no garbage collector and no borrow checker. Source files use the `.rodeo` extension.

## 1. Lexical rules

- Encoding: UTF-8.
- Whitespace: spaces and tabs separate tokens. Newlines end statements (see §6).
- Comments: `//` to end of line. No block comments.
- Identifiers: `[A-Za-z_][A-Za-z0-9_]*`. Case-sensitive.
- Keywords: `let` `var` `fn` `struct` `enum` `match` `for` `in` `where` `if` `else` `while` `break` `continue` `return` `true` `false`.
- Integer literals: decimal `i64`, optional leading `-` as a unary operator, not part of the literal. Example: `42`.
- Float literals: decimal with a point. Example: `0.5`, `1.0`. `1.` and `.5` are invalid.
- Bool literals: `true`, `false`.
- String literals: double quotes. See §8.
- Duration literals: integer immediately followed by `ms`, `s`, `m`, or `h`. Examples: `200ms`, `5s`, `2m`, `1h`. Type is `Duration`.
- No semicolons. A semicolon is a syntax error; the fix is to delete it.

## 2. Types

| Type | Meaning |
| --- | --- |
| `i64` | 64-bit signed integer |
| `f64` | 64-bit float |
| `bool` | `true` or `false` |
| `str` | UTF-8 string |
| `void` | no value |
| `Duration` | span of time from a duration literal |
| `Error` | built-in error value |
| `[T]` | list of `T` |
| `{K: V}` | map from `K` to `V`. `K` is `str` or `i64` |
| `!T` | `T` or `Error` |
| named struct or enum | user type |

Every binding, parameter, return type, loop variable, and match payload is explicitly typed.

`void` is only valid as a return type. `!void` means success or `Error`.

There is no optional type, no null, and no tuple type.

## 3. Bindings and mutability

```
let n: i64 = 42
var count: i64 = 0
```

- `let` freezes the binding: the name cannot be reassigned.
- `var` allows reassignment of the same type. If you match on an enum declared with `var`, an arm can assign another variant of that enum to the variable.
- `let` does **not** freeze list, map, or struct contents. `xs.push(x)` is allowed on a `let` list. Rebinding `xs = ...` requires `var`.
- A name cannot be declared twice in the same block.

## 4. Functions

```
fn add(a: i64, b: i64) -> i64 {
    return a + b
}

fn main() -> !void {
    print("hello")
}
```

- All functions are top-level. Nested functions and closures are not in v0.
- Parameter types and the return type are required.
- `main` takes no parameters. Its return type is `void` or `!void`.
- If `main` returns `Error`, the runtime prints `error: {msg}` to stderr and exits with status 1.
- A function whose return type is not `void` or `!void` must return a value on every path. A `!void` function that reaches the end of its body succeeds. `void` is not a value, so `Ok(value: void)` is invalid. Write `return` or omit the return.
- Recursion is allowed.

## 5. Structs, enums, and literals

```
struct Repo { name: str, stars: i64 }
enum Status { Ready, Failed(msg: str) }
enum Shape { Rect(width: f64, height: f64) }

let repo: Repo = Repo { name: "rodeo", stars: 1 }
let s: Status = Failed(msg: "nope")
let r: Shape = Rect(width: 2.0, height: 3.0)
```

- Struct literal: `T { field: value, ... }`. Every field is required. Field order does not matter. Trailing commas are allowed. No extra fields.
- Enum variant with no payload: `Ready`.
- Enum variant with payload: `Failed(msg: "nope")` or `Rect(width: 2.0, height: 3.0)`. Payload names and types are required at the declaration, construction, and match. Field order must match the declaration.
- Field access: `repo.name`.

Built-in `Error` is a struct:

```
Error { msg: str, code: str }
```

Construct with `Error("message")` (sets `code` to `"error"`) or `Error { msg: "...", code: "..." }`.

## 6. Statements and newlines

- A newline ends a statement, unless the parser is inside `(...)`, `[...]`, or `{...}` of an unfinished expression, or the line ends with an operator, comma, `.`, or `:`.
- Expressions may span lines inside brackets.
- Trailing commas are allowed in lists, maps, struct literals, argument lists, and parameter lists.
- Blocks are `{` statements `}`.

## 7. Control flow

```
if count > 0 {
    print("some")
} else if count == 0 {
    print("none")
} else {
    print("negative")
}

while count < 3 {
    count = count + 1
}

for repo: Repo in repos where repo.stars > 10 {
    print(repo.name)
}

for i: i64 in 0..3 {
    print(str(i))
}

match status {
    Ready => print("ready"),
    Failed(msg: str) => print(msg),
}
```

- `if` conditions are `bool`. Parentheses around the condition are optional.
- `else if` and `else` are supported.
- `while` conditions are `bool`.
- `for x: T in xs` iterates a list `[T]`. `T` must match the element type.
- `for i: i64 in a..b` iterates `i64` values from `a` inclusive to `b` exclusive.
- `where cond` keeps items for which `cond` is `true`. `cond` may use the loop variable.
- `break` and `continue` work in `for` and `while`.
- `match` is exhaustive. Every variant of an enum, both `Ok` and `Err` of a `!T`, or both `true` and `false` must appear. `_` is a wildcard arm and must be last if present.
- `match` is a statement, not an expression. To compute a value, declare a typed `var` before the match and assign to it in each arm. Wrap loop control in a block: `=> { continue }` or `=> { break }`.
- Match payload bindings are typed: `Failed(msg: str)`, `Rect(width: f64, height: f64)`, `Ok(value: T)`, `Err(error: Error)`.

## 8. Strings

- Escapes: `\\`, `\"`, `\n`, `\t`, `\r`, `\{`, `\}`.
- Interpolation: `{expr}` inside a string. `expr` is an identifier, field access, index, or a call. The value is converted with the same rules as `str(...)`.
- Literal braces: `\{` and `\}`. `"{{"` is not an escape; write `"\{{"`.
- `s.len()` is the length in bytes.
- `s + t` concatenates. Reassigning `s = s + t` in a loop is amortized: the runtime grows a dedicated string buffer with capacity doubling. A slice of a string that later grows is copied, so the slice stays valid.
- Indexing `s[i]` is not supported. Use `s.slice(start, end)` with byte offsets. For UTF-8 text, choose offsets at code point boundaries. For example, `"aéZ".slice(1, 3)` selects `"é"`.

## 9. Operators

From highest to lowest precedence:

1. call `f(...)`, field `.`, index `[]`, `?`
2. unary `-`, `!`
3. `*`, `/`, `%`
4. `+`, `-`
5. `..` (range, only in `for`)
6. `<`, `<=`, `>`, `>=`
7. `==`, `!=`
8. `&&`
9. `||`

- Integer `/` truncates toward zero. Division or modulo by zero aborts the process with a diagnostic. Check the divisor first.
- `+` on `str` concatenates.
- `==` and `!=` work on `i64`, `f64`, `bool`, `str`, `Duration`.
- `&&` and `||` short-circuit. `a && b` evaluates `b` only when `a` is `true`. `a || b` evaluates `b` only when `a` is `false`. The skipped operand is not evaluated, including index expressions and `?`.
- No `+=`, `++`, ternary `?:`, or bitwise operators.

`?` unwraps `!T`: on `Ok` it yields `T`; on `Err` it returns that `Error` from the enclosing function. The enclosing function must return `!U`.

## 10. Errors

`!T` is matchable:

```
match http.get(url) {
    Ok(value: http.Response) => print(value.body),
    Err(error: Error) => print(error.msg),
}
```

- A `!T` may be stored in a binding: `let res: !http.Response = http.get(url)`.
- A `!T` must be consumed by `?`, `match`, or `return`. Ignoring a `!T` is a type error.
- `Ok(value)` and `Err(error)` construct `!T` when the expected type is known.
- Returning a `T` from a function whose return type is `!T` wraps the value as `Ok`. `return Ok(value: x)` is equivalent.
- There is one built-in `Error` type. User enums may still use their own variant names; do not use `Ok`/`Err` as user variant names.

Runtime failures that are not `!T` (out-of-bounds index, missing map key, division by zero, integer overflow, a path with an interior NUL) abort the process with a diagnostic on stderr and exit status 1.

## 11. Memory

- Allocation is implicit and arena-based. The programmer never names a region.
- One arena lives for the process. Memory is released when the process exits.
- `i64`, `f64`, `bool`, `Duration`, and `void` are copied.
- `str`, lists, maps, structs, enums, and `Error` are references into the arena.
- Values may be returned from functions; they remain valid until process exit.
- There is no borrow checker and no manual free.

## 12. Collections and methods

Lists `[T]`:

- literal: `[1, 2, 3]`, `[]` needs a type from context (`let xs: [i64] = []`)
- `xs.len() -> i64`
- `xs.push(x: T) -> void`
- `xs[i] -> T` (aborts if `i` is out of bounds)
- `xs.get(i: i64) -> !T`
- `xs.slice(start: i64, end: i64) -> [T]` (end exclusive; aborts if out of range)
- `xs.contains(x: T) -> bool` (`T` must be comparable)
- `xs.sort() -> void` sorts in place. `T` must be `i64`, `f64`, `bool`, `str`, or `Duration`.
- `xs.sort_by(key) -> void` sorts in place by a named function `key` that takes `T` and returns an orderable type.
- `xs.join(sep: str) -> str` joins `[str]`.

Maps `{K: V}`:

- hash maps with amortized O(1) insert and lookup
- literal: `{"a": 1}`, `{}` needs a type from context
- `m.len() -> i64`
- `m[k] -> V` (aborts if `k` is missing)
- `m.get_or(k: K, default: V) -> V`
- `m.has(k: K) -> bool`
- `m.keys() -> [K]` (insertion order)
- `m.set(k: K, v: V) -> void`

Strings:

- `s.len() -> i64`
- `s.lines() -> [str]` (splits on `\n`, drops a trailing empty line)
- `s.split(sep: str) -> [str]`
- `s.trim() -> str`
- `s.contains(part: str) -> bool`
- `s.starts_with(part: str) -> bool`
- `s.ends_with(part: str) -> bool`
- `s.replace(old: str, new: str) -> str`
- `s.slice(start: i64, end: i64) -> str`
- `s.lower() -> str`
- `s.upper() -> str`
- `s.to_i64() -> !i64` (same as `i64.parse(s)`)
- `s.to_f64() -> !f64`

`str(x)` converts `i64`, `f64`, `bool`, `Duration`, or `str` to `str`.
`n.fmt(decimals: i64) -> str` formats an `f64` or `i64` with a fixed number of decimal places. `3.14159.fmt(2)` is `"3.14"`.

## 13. Conversions

- `i64.parse(s: str) -> !i64`. If the format allows surrounding spaces, use `i64.parse(s.trim())`. Validate any restrictions on signs and digits before parsing.
- `f64.parse(s: str) -> !f64`
- `i64.from_f64(x: f64) -> i64` (truncates toward zero)
- `f64.from_i64(x: i64) -> f64`

## 14. Built-in functions

- `print(s: str) -> void` writes `s` and a newline to stdout.
- `Error(msg: str) -> Error`
- `Ok(value: T) -> !T` (needs expected type)
- `Err(error: Error) -> !T` (needs expected type)
- `str(x) -> str`
- `i64.parse`, `f64.parse`, `i64.from_f64`, `f64.from_i64`

## 15. Standard library

Modules are always in scope. There is no `import` in v0. Programs are a single `.rodeo` file.

### `fs`

```
fs.read(path: str) -> !str
fs.write(path: str, contents: str) -> !void
fs.append(path: str, contents: str) -> !void
fs.exists(path: str) -> bool
fs.remove(path: str) -> !void
fs.mkdir(path: str) -> !void   // creates parent directories
fs.walk(path: str) -> ![fs.Entry]
```

`fs.Entry`:

```
struct fs.Entry { path: str, is_file: bool, is_dir: bool, size: i64 }
```

`fs.walk` returns every file and directory under `path`, recursive, sorted by path. `path` itself is included. A path with an interior NUL byte aborts.

### `env`

```
env.args() -> [str]          // does NOT include the program name
env.get(name: str) -> !str   // Error if unset
env.get_or(name: str, default: str) -> str
env.cwd() -> !str
```

### `proc`

```
proc.run(args: [str]) -> !proc.Output
```

- `args[0]` is the executable. Remaining items are arguments.
- No shell is invoked. `"git status"` as a single string is not a command; pass `["git", "status"]`.
- Extra file descriptors from the parent are closed before exec.
- A nonzero exit is an `Error` whose `msg` includes the exit code and stderr.
- Failure to spawn is an `Error`.

`proc.Output`:

```
struct proc.Output { stdout: str, stderr: str, status: i64 }
```

On success, `status` is `0`.

### `time`

```
time.sleep(d: Duration) -> void
time.now_ms() -> i64          // Unix epoch milliseconds
time.duration_ms(d: Duration) -> i64
```

### `json`

```
json.parse<T>(s: str) -> !T
json.stringify<T>(value: T) -> str
```

- `T` may be a primitive, list, map with `str` keys, struct, or a combination.
- Unknown or extra JSON object fields are ignored when parsing into a struct. Real APIs send extra fields.
- A declared struct field that is missing is an `Error`.
- JSON `null` is an `Error` for a declared field (no optional type). Extra fields may be `null`.
- Type mismatches are `Error`. Decode errors name the field path and the actual value kind, for example `json: field [3].language: expected str, got null`, and include a `fix:` hint.
- Nested arrays and objects are capped at 256. Deeper input is an `Error`: `json: nesting is too deep`.
- Struct field names match JSON object keys exactly.

### `http`

```
http.get(url: str) -> !http.Response
http.get_timeout(url: str, timeout: Duration) -> !http.Response
http.post(url: str, body: str) -> !http.Response
http.post_timeout(url: str, body: str, timeout: Duration) -> !http.Response
```

`http.Response`:

```
struct http.Response { status: i64, body: str, ok: bool }
```

- Default timeout is `30s`.
- Requests and redirects are limited to `http` and `https`. TLS certificates are verified. Redirects follow at most 10 hops.
- Every request sends `User-Agent: rodeo/<version>`, for example `rodeo/0.1.0`. The v0 HTTP API does not take custom headers.
- HTTP 4xx and 5xx are **not** errors. Check `res.ok` (`status` in 200..299) or `res.status`.
- Network failure and timeout are `Error`. Handle these separately from a response with a non-success status.
- `http.post` sends `Content-Type: text/plain`.
- HTTP is performed in-process with libcurl. Programs that call `http` link libcurl and need its development headers. Other programs do not.

### `task`

```
task.spawn<T, U>(f: fn(T) -> U, arg: T) -> task.Handle<U>
task.join<U>(h: task.Handle<U>) -> U
task.map<T, U>(xs: [T], f: fn(T) -> U) -> [U]
task.map<T, U>(xs: [T], f: fn(T) -> U, workers: i64) -> [U]
```

- `f` is a named function, not a closure.
- If `U` is `!V`, `task.join` returns `!V` and `task.map` returns `[!V]`.
- `task.map` runs in parallel and preserves input order. The worker count is the number of online CPUs, capped by the list length. An optional third argument sets the worker count explicitly; `0` keeps the CPU default. The count is still capped by the list length.
- `task.Handle<U>` is opaque.

## 16. Diagnostics

`rodeo rope file.rodeo` prints human diagnostics.
`rodeo rope --json file.rodeo` prints one JSON object:

```
{
  "ok": false,
  "diagnostics": [
    {
      "code": "E0301",
      "severity": "error",
      "span": { "file": "file.rodeo", "start_line": 1, "start_col": 10, "end_line": 1, "end_col": 13 },
      "message": "expected i64, got str",
      "expected": "i64",
      "actual": "str",
      "fix": "change the binding type to str, or convert with i64.parse(...)"
    }
  ]
}
```

The compiler reports every diagnostic it can in one pass and never panics on bad input.

## 17. CLI

| Command | Alias | Action |
| --- | --- | --- |
| `rodeo ride file.rodeo [-- args...]` | `run` | compile if needed, then run |
| `rodeo brand file.rodeo [-o path]` | `build` | compile to a native binary |
| `rodeo wrangle file.rodeo` | `fmt` | format in place |
| `rodeo rope file.rodeo [--json]` | `check` | type-check |
| `rodeo saddle [--json]` | `repl` | start an interactive session |
| `rodeo corral` | `pkg` | package manager (stub in v0) |

`ride` caches native binaries by content hash so a second run of an unchanged file starts immediately. The cache is `$XDG_CACHE_HOME/rodeo` or `$HOME/.cache/rodeo`. `RODEO_CACHE` overrides that path and must be a private directory: created with mode `0700`, not a symlink, and not group- or world-accessible.
All arguments after the source file are passed to `env.args()` in order. An optional initial `--` separator is consumed; any later `--` is a literal argument. `rodeo ride --help` shows tool help, while `rodeo ride file.rodeo --help` passes the flag to the program.

## 18. REPL

`rodeo saddle` (alias `rodeo repl`) keeps a session. Top-level `fn`, `struct`, and `enum` definitions accumulate. Statements such as `let` and `var` accumulate. Each input is type-checked in the current session.

Rodeo is ahead-of-time compiled, so the session does **not** re-run earlier statements. After each successful input, the runtime snapshots every binding. The next input restores those values as literals, then runs only the new input. A `print` in an earlier line does not print again. Mutations to lists, maps, and structs are part of the snapshot. `task.Handle` values do not persist across inputs.

Failed inputs print the normal diagnostics, including the fix, and leave the session unchanged. Runtime aborts also leave the session unchanged.

Expressions print their value and type:

```
saddle> 40 + 2
=> 42 : i64
```

A top-level `!T` expression may be printed without `?`, `match`, or `return`.

Input continues while `(`, `[`, or `{` is still open. Commands:

| Command | Action |
| --- | --- |
| `:help` | list commands |
| `:type <expr>` | print the type of an expression |
| `:defs` | list session definitions and bindings |
| `:reset` | clear the session |
| `:load <file>` | load definitions and run `main` from a `.rodeo` file |
| `:save <file>` | write the session as a runnable `.rodeo` program |
| `:quit` | exit |

`:save` writes the original successful inputs, so running the saved file starts from a fresh process and performs those statements again.

When stdin is a TTY, the REPL uses line editing and history. When stdin is not a TTY, it reads plain lines and prints no prompt.

`rodeo saddle --json` is agent mode. It reads one input per line, or one JSON object per line with an `input` string. It writes one JSON object per result:

```
{ "ok": true, "value": "42", "type": "i64", "stdout": "", "diagnostics": [] }
```

`value` and `type` are `null` when the input is not an expression. `diagnostics` uses the same `code`, `severity`, `message`, and `fix` fields as `rope --json`.

## 19. Not in Rodeo

Do not write: semicolons, `let mut`, `mut`, `fn(...) -> T { }` closures, `|x|`, `async`/`await`, `null`/`nil`/`None`, `Option`, `Result`, `?` as a ternary, `+=`, `++`, single-quoted strings, `import`, `package`, `while let`, `loop`, `1..=n`, tuple destructuring, `panic`, `try`/`catch`, `interface`, `class`, `pub`, `mut` parameters.

## 20. Grammar (compact)

```
program     := { item }
item        := struct_decl | enum_decl | fn_decl
struct_decl := "struct" IDENT "{" { IDENT ":" type [","] } "}"
enum_decl   := "enum" IDENT "{" { variant [","] } "}"
variant     := IDENT [ "(" IDENT ":" type { "," IDENT ":" type } ")" ]
fn_decl     := "fn" IDENT "(" [ params ] ")" "->" type block
params      := param { "," param } [","]
param       := IDENT ":" type
type        := "!" type | "[" type "]" | "{" type ":" type "}" | IDENT [ "." IDENT ] [ "<" type { "," type } ">" ]
block       := "{" { stmt } "}"
stmt        := binding | assign | if_stmt | while_stmt | for_stmt | match_stmt
             | "return" [ expr ] | "break" | "continue" | expr
binding     := ("let" | "var") IDENT ":" type "=" expr
assign      := lvalue "=" expr
lvalue      := IDENT | lvalue "." IDENT | lvalue "[" expr "]"
```

Expressions are the operators in §9 plus literals, lists, maps, struct literals, calls, and grouping `( expr )`.
