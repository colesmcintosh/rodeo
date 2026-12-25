## 1. What's ambiguous or underspecified?

The syntax is immediately approachable. My biggest risk would be **confidently hallucinating reasonable-looking Rodeo that doesn't exist.**

- **Collections:** Indexing, appending, slicing, length, membership, map iteration, and missing keys.
- **Errors:** How do I catch, inspect, construct, wrap, or recover from errors? What happens when `main` returns one?
- **Memory:** When are regions created and destroyed? Can I return locally constructed collections? Can tasks share data?
- **Types:** Optional values, nullability, conversions, numeric coercion, equality, and struct initialization.
- **Strings:** Escaping interpolation braces, multiline literals, splitting, and formatting.
- **Control flow:** `while`, `break`, `continue`, ranges, exhaustive matching, and whether `match` produces a value.
- **Modules:** Imports, visibility, dependencies, and entry points.
- **Standard library:** By far the biggest gap. Most automation code is library calls.

## 2. What would make me more reliable?

- **A compact, authoritative API reference** with exact signatures, error behavior, and one example per function. Make it cheap to fit into context.
- **A canonical idiom for every common operation.** Avoid three equally valid ways to accomplish something.
- **A cookbook of complete, compiling programs**, not just syntax fragments. Include pagination, retries, JSON transformation, concurrent downloads, and CLI arguments.
- **A fast `rodeo check`** with machine-readable diagnostics, precise source spans, and suggested edits.
- **Predictable conventions.** Consistent argument ordering, naming, return types, and error handling across modules.

## 3. What would make Rodeo feel great?

Give it **high intent density**: very little distance between describing an automation and implementing it.

Some hypothetical syntax I'd love:

```rodeo
let users: [User] = http.get_json<[User]>(url)?

for user: User in users where user.active parallel 8 {
    let data: str = http.get(user.url)?.body
    fs.write("out/{user.id}.txt", data)?
}
```

Other satisfying features:

- First-class retries, timeouts, bounded concurrency, and structured subprocess execution.
- Typed JSON decoding with errors pinpointing the offending JSON path.
- Error context that composes naturally with `?`.
- Diagnostics like: `fs.read returns !str, but you declared str. Insert ? after the call.`
- A formatter that eliminates cosmetic decisions.

Give the tooling some personality: `rodeo run`, `rodeo check`, `rodeo fmt`, `rodeo corral` for dependency management. Keep the cowboy theme out of core syntax, though.

**The ideal agent experience is writing a nontrivial automation in one pass, compiling it successfully, and finding that it behaves exactly as the code suggests.** Predictability is a form of delight.