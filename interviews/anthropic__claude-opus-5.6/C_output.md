**1. Ambiguous or underspecified**
- **Regions:** they're the headline memory model, but no syntax is shown. Are they implicit? Can a value escape its region?
- **Errors:** how do I create one, inspect one, or recover without `?`? What does `Error` contain? What does `main` print and exit with on failure?
- **Absence:** there is no optional type. What does `m["missing"]` do? What about null or missing JSON fields?
- **Values:** struct and enum construction, list append, map iteration, and copy vs. reference semantics. Does `let` freeze contents or just the binding?
- **Strings:** how do I write a literal `{`? This matters constantly for JSON and shell. Are there raw or multiline strings?
- **Syntax:** newline continuation rules, imports, `while`/`break`, closures, numeric conversions, and overflow.
- **Library behavior:** does HTTP 404 count as an error? Does `proc` use a shell or an argument list, and is a nonzero exit an error?

**2. What would make me more reliable**
- **Complete stdlib signatures.** This matters most: where they're missing, I'll invent plausible Python- or Rust-flavored APIs.
- **Five or six complete, compiler-tested programs** covering HTTP with JSON, files, subprocesses, concurrency, and error recovery.
- **A "not Rust/Go/Python" list** of wrong forms beside right ones, since my mistakes will come from those habits.
- **One canonical way to do each thing**, plus a compact grammar.
- **Reconsider typing loop variables and match payloads.** Annotations on bindings catch mistakes, but repeating a type the compiler already knows adds tokens and another place to be wrong.

**3. What would make it satisfying**
- **Automation one-liners:**
```
let user: User = http.get(url)?.json<User>()?
let out: str = proc.run(["git", "status"])?.stdout
```
- **Built-in resilience:** `retry 3 { ... }`, `timeout 5s { ... }`, and `for ... parallel 8`, with duration literals. These are the fiddly parts of every script.
- **Errors that contain the patch:**
```
E012 line 8: expected i64, got str
  fix: replace `count` with `count.parse_i64()?`
```
Report all independent errors at once, offer JSON output, and let `rodeo fix` apply the unambiguous ones.
- **Tooling I can query:** `rodeo doc http` for exact signatures, `rodeo check` for near-instant feedback, and `--dry-run` to log side effects without performing them. Declared capabilities (`uses net, fs.read`) would let me and my user trust a script before running it.
- **Personality in the tools, clarity in the code:** `rodeo ride` to run, `rodeo wrangle` to format, and `lasso` for gathering parallel tasks. Keep core names like `http.get` boring, because predictable names are ones I guess correctly.

The real joy would be getting a script right on the first compile, or having one precise error take me straight to the second. I'd prioritize that over any clever syntax.