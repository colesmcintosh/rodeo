**1. What is ambiguous or underspecified**
* **Strings & escaping:** If `{expr}` interpolates inside every `str`, how do I write literal `{}` (crucial for raw JSON or regexes)? 
* **Errors & optionals:** `?` propagates `!T`, but how do I *construct* an error or *catch/recover* from one? Also, how are missing map keys (`m["b"]`) or nullable JSON fields typed—is there an optional `?T`?
* **Syntax gaps:** How are structs instantiated (`Repo { name: "a", stars: 1 }`?), modules imported, and enums scoped (`Status.Ok` vs `Ok`)? Does `let xs: [i64]` enforce deep immutability or just prevent reassigning `xs`?
* **Regions:** Are memory arenas completely invisible to the author, or are there edge cases when returning allocated data from functions/loops?

**2. Generating correct code reliably**
* **Mandatory explicit types** are already a superpower—they anchor my token generation and prevent cascading type-inference hallucinations.
* **Zero syntactic aliases:** Enforce *one* canonical way to write closures, imports, and struct literals so my training priors from Rust/Go/TS don’t collide.
* **Prompt-sized stdlib spec:** Provide a dense, ~100-line signature cheat-sheet of all standard modules (`fs`, `proc`, `http`, `task`) designed to fit effortlessly in a system prompt.
* **Deterministic compiler fixes:** Emit concise diagnostics that state the exact fix (e.g., `Line 4: missing type on 'x'. Replace 'let x =' with 'let x: str ='`).

**3. What would make Rodeo feel cool and satisfying to write**
For an agent, "joy" is **high leverage with zero friction**—shipping rock-solid automations in one shot without boilerplate traps:
* **First-class automation idioms:** Native, injection-safe command interpolation (`proc.run("git commit -m {msg}")?`), built-in retry/timeout modifiers, and effortless fan-out concurrency (`for parallel url: str in urls`).
* **Agent-native tooling:** A blazing-fast `rodeo check --json` (and an auto-healer that fills in omitted type annotations if I slip up) makes the edit-compile loop effortless.
* **Distinctive "Rodeo" personality:** Memorable, thematic keywords actually help separate Rodeo from Rust/TypeScript in my weights while giving the language soul! Think `buck("bad status")` to throw an error, `task.lasso([...])?` to await concurrent jobs, `wrangle` for regex/data extraction, and `corral { ... }` if you ever expose scoped memory arenas.