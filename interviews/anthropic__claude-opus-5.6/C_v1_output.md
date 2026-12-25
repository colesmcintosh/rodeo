**1. Ambiguous or underspecified**

- **Regions:** they're the core memory model, but no syntax is shown. Are they implicit per function, or declared? What happens if a value escapes its region? This is the biggest gap.
- **Error handling:** only `?` is shown. How do I catch an error, supply a default, retry, or create one? What fields does `Error` have? Does `!void` need an explicit return?
- **Absence:** there is no optional type. What does `m["missing"]` do? What about out-of-bounds indexing, or null and missing JSON fields?
- **Construction:** there are no struct literals or enum values. Is it `Repo { name: "x", stars: 1 }`? `Failed("x")`, `Failed(msg: "x")`, or `Status.Failed(...)`?
- **Mutation and aliasing:** does `let` freeze contents or only the binding? Does assigning a list copy or share it? How do I append?
- **Statement boundaries:** without semicolons, when does a newline end a statement? Can method chains or binary expressions span lines?
- **Strings:** how do I escape a literal `{`? This matters constantly for JSON and shell commands. Are there raw or multiline strings?
- **Missing basics:** imports, `while`, `break`, `else if`, ranges, map iteration, numeric conversion, closures, and overflow behavior. Is `match` exhaustive, and is it an expression?
- **Library semantics:** does `http.get` return an error on a 404? Does `proc` use a shell or an argument list, and is a nonzero exit an error?

**2. What would make me more reliable**

In rough priority order:

1. **Complete standard library signatures.** I will otherwise invent plausible functions from Python, Go, or Rust. Include headers, POST, timeouts, exit codes, stderr, and `task` operations.
2. **Three or four full, compiling programs** covering typical work: fetch, filter, and write a file; run commands and handle failures; make concurrent requests with a limit. I copy patterns more reliably than I infer them from rules.
3. **A "not in Rodeo" list**, such as "no `null`, no exceptions, no `x := 1`, no `.map()`". The syntax resembles Rust, Go, and TypeScript, so their habits will leak in.
4. **One canonical way to do each thing**, with a formatter to enforce it.
5. **Compiler errors designed for repair:** exact location, expected versus actual type, and a suggested fix, ideally as JSON. Report all independent errors in one pass.
6. **A compact grammar**, including newline and precedence rules.
7. **Safe defaults:** exhaustive matches, no silently ignored `!T`, and argument lists for `proc` rather than interpolated shell strings.

I'd also reconsider mandatory types on loop variables and match patterns. They're redundant, cost tokens, and add chances for mismatch. Explicit function signatures and struct fields provide most of the benefit. If you keep the rule, have the compiler state the correct type when I get it wrong.

If you only do two things, specify regions and publish the full standard library signatures.