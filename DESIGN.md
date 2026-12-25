# Rodeo design doc

A running record of Rodeo's language decisions, with dates and reasons. Interview evidence lives in [`interviews/REPORT.md`](interviews/REPORT.md); the current draft primer is [`primer.md`](primer.md).

## North star

**Dec 24, 2026.** Rodeo should become wildly used by AI agents because it's fast and easy to use.

## Goals

- **Scope (Dec 24, 2026):** Rodeo is a general-purpose language for AI agents. Fast automation and scripting is the flagship use case, and design priorities optimize for it first.
- The primary writers are AI agents, so clarity for agents matters more than human readability.

## Decision log

| # | Date | Decision | Reasons |
|---|---|---|---|
| 1 | Dec 24, 2026 | Goal: a hyper-efficient, extremely performant language for AI agents to use for anything, mostly very fast automations and scripting. Later clarified: general-purpose, with automation/scripting as the flagship use case. | Cole's pitch. Implications noted: one obvious way to do each thing, a small grammar, static types, structured (JSON) errors, near-instant startup, and HTTP, JSON, files, shell, and concurrency in the standard library. |
| 2 | Dec 24, 2026 | Performance target: faster than Rust and more memory efficient. Rodeo compiles ahead of time to native machine code. | On raw compute Rodeo can at best tie Rust, since both become optimized machine code. The edge is meant to come from region/arena allocation, built-in zero-copy I/O and kernel-level async I/O, and tiny binaries with no runtime to boot. |
| 3 | Dec 24, 2026 | Memory: region (arena) based, with no garbage collector and no borrow checker. | Cole approved. Agents and humans fight Rust's borrow checker; regions give most of the speed without that friction, and freeing a whole region at once is cheap for short-lived scripts. |
| 4 | Dec 24, 2026 | Syntax: curly braces, no semicolons, `?` error propagation, close to Python/TypeScript. Everything explicitly typed: every binding, parameter, return type, and loop variable. | Cole approved the sketch and asked for everything to be typed so agents get maximum information and clearly know the correct choice; readability matters less than clarity for agents. To be validated by interviewing strong and weak models. |
| 5 | Dec 24, 2026 | Rodeo should feel like a genuinely cool, enjoyable language to use, for AI agents specifically. | Cole's design goal. Interview C asked strong models what would make Rodeo satisfying for an agent; see below. |

## Findings from the v0 interviews (Dec 24, 2026)

- All four strong models (GPT-6.3 Astra, Claude Opus 5.6, Gemini 4 Carbon, Grok 4.7) and Qwen4-35B-A3B followed decision 4's rules and understood the syntax on a cold read. Gemma 4 26B, Llama 3.1 8B, and Ministral 8B broke rules and leaked Rust/Python syntax; the three also misread `!void`.
- Models converged on: struct literals `T { f: v }`, `.push`, method-style calls, `.len()`, `.keys()`, `env.args()`, `fs.walk` + `fs.Entry`, `http.get_timeout`, `time.sleep`.
- Models diverged on: the error arm in `match` (`Err` / `Failed` / `Error`), error construction, string-to-number parsing, timeout and sleep units, spawn/join vs parallel map, and most standard-library names.
- On "feel great for an agent", the strong models agreed that predictability is the delight: correct on the first compile, or one error that names the exact fix. They also asked for high-intent automation idioms (built-in retry, timeout, parallel loops, `http.get_json`), diagnostics that contain the patch, and personality in tooling rather than in core library names (one model, Gemini, preferred thematic keywords in the language itself).

## Open questions

Adoption lens: since no model has Rodeo in its training data, adoption hinges on a tiny complete spec that fits in an agent's context (for example an llms.txt-style primer), one-command install, and machine-readable compiler errors. Anything models couldn't infer from the primer is an adoption risk. The items below are ordered roughly by how often the interviews exposed them.

1. **Standard library signatures.** The primer names modules but gives almost no signatures, and every model invented APIs (for example `fs.read` vs `fs.read_text` vs `fs.read_lines` vs `fs.read_csv`). Every strong model named this the biggest gap. Needs a compact signature reference.
2. **Errors beyond `?`.** How to construct an `Error`, what it contains, how to match on a `!T` (`Err` vs `Failed` vs `Error`), whether a `!T` can be stored in a variable, and what happens when `main` returns an error.
3. **Regions.** The memory model has no syntax or rules yet: implicit or declared, escaping values, copy vs reference semantics.
4. **Absence.** No optional type; behavior of missing map keys, out-of-bounds indexing, and null or missing JSON fields.
5. **Strings.** No escape for a literal `{` in interpolated strings; formatting rules.
6. **Units.** Timeouts and sleeps were written in seconds by some models and milliseconds by others. Duration literals (`5s`, `200ms`) were suggested.
7. **Mutability.** Does `let` freeze only the binding or also list, map, and struct contents?
8. **Statement boundaries.** Without semicolons, are newlines significant, and can expressions span lines? Trailing commas?
9. **Missing basics.** `while`, `break`, `continue`, ranges, `else if`, closures, imports and modules, numeric conversions, overflow.
10. **Library semantics.** Is an HTTP 404 an error? Does `proc` run a shell or an argument list, and is a nonzero exit an error? Does `env.args()` include the program name?
11. **Explicit types on loop variables and match payloads.** Opus suggested these are redundant tokens; Gemini called mandatory types a superpower. Capable models typed them correctly, so the cost is mostly tokens.
12. **Enjoyment features (decision 5).** Whether to add `retry`, `timeout`, and `parallel` idioms; whether personality belongs in tooling names (`rodeo ride`, `rodeo wrangle`) or in keywords (`buck`, `lasso`).
13. **Adoption mechanics.** Format of the llms.txt-style spec, one-command install, and the JSON schema for compiler errors (code, span, expected/actual, fix).
14. **Repository.** A public repo `colesmcintosh/rodeo` is being created; these files will move there.
