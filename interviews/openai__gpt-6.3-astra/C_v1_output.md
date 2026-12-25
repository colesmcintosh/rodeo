## 1. What’s ambiguous or underspecified?

- **Memory and regions:** Who creates and destroys regions? Can I return locally allocated lists, store references in structs, or accumulate data across loop iterations? Are regions automatic or explicit?
- **Mutability:** Does `let` prevent rebinding only, or also mutation of list contents and struct fields? Are arguments passed by value or reference?
- **Collections:** How do I append, index, slice, remove, check membership, iterate maps, and get lengths? What happens on missing keys or out-of-bounds access?
- **Errors:** How do I construct, inspect, catch, recover from, and annotate errors? What exactly happens when `main` returns an error?
- **Missing values:** Is there an optional type? How does JSON parsing handle missing fields, nulls, extra fields, and naming mismatches?
- **Type construction:** How do I instantiate structs and enum variants? Are enum variants namespaced?
- **Expressions:** What operators exist? Are implicit conversions allowed? Are `if` and `match` expressions? How are literal braces escaped in strings?
- **Program structure:** How do imports, modules, visibility, dependencies, and multiple files work?
- **Concurrency:** How are tasks spawned, awaited, cancelled, and isolated across regions?
- **Standard library:** Module names alone aren't enough to generate working automations.

## 2. What would make me generate correct Rodeo code more reliably?

In descending order of impact:

1. **A compact, authoritative standard-library signature reference.** Include parameter names, return types, error behavior, and common defaults. Otherwise, I'll invent plausible APIs from other languages.
2. **A collection of complete, compiler-verified programs.** Cover HTTP → JSON → filter → output, file transformation, CLI arguments, subprocess execution, retries, and concurrent requests.
3. **One canonical idiom per common operation.** Minimize equivalent syntaxes, implicit behavior, and context-dependent rules.
4. **A precise language reference.** Include grammar, operator precedence, type compatibility, memory semantics, and edge cases.
5. **Examples of invalid code alongside corrections.** Especially for mistakes likely to transfer from Rust, Go, TypeScript, and Python.
6. **Fast, structured compiler diagnostics.** Stable error codes, exact source spans, expected versus actual types, and suggested fixes enable autonomous repair loops.

**My strongest recommendation:** Design the primer as a generation contract, not a human tutorial. Prioritize completeness, consistency, and executable examples over explanatory prose. Every unspecified behavior is an invitation for me to hallucinate syntax or semantics.