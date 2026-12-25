# Rodeo design doc

A running record of Rodeo's language decisions, with dates and reasons. The current draft primer is [`primer.md`](primer.md).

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
| 4 | Dec 24, 2026 | Syntax: curly braces, no semicolons, `?` error propagation, close to Python/TypeScript. Everything explicitly typed: every binding, parameter, return type, and loop variable. | Cole approved the sketch and asked for everything to be typed so agents get maximum information and clearly know the correct choice; readability matters less than clarity for agents. Validated on Dec 24, 2026 by testing frontier and small models: frontier models wrote it correctly from the one-page primer and read it cold; small models leaked Rust/Python habits. |
| 5 | Dec 24, 2026 | Rodeo should feel like a genuinely cool, enjoyable language to use, for AI agents specifically. | Cole's design goal. Testing with models pointed to predictability as the main source of delight: code that compiles right the first time, or one error that names the exact fix. |
| 6 | Dec 24, 2026 | Errors: a `!T` value is matchable as `Ok(value: T)` or `Err(error: Error)`, with a single built-in `Error` type. | Models split three ways on the error arm (`Err`, `Failed`, `Error`); one fixed, familiar shape removes the guess. |
| 7 | Dec 24, 2026 | Duration literals such as `5s`, `200ms`, and `2m` for timeouts and sleeps. | Models split between seconds and milliseconds; a unit in the literal makes timeouts unambiguous. |
| 8 | Dec 24, 2026 | Personality lives in tooling, not the language: keywords and standard library names stay plain. Draft CLI: `rodeo ride` (run), `rodeo brand` (build), `rodeo wrangle` (format), `rodeo rope` (type-check with JSON errors), `rodeo corral` (packages), each also answering to its plain alias (`run`, `build`, `fmt`, `check`, `pkg`). | Cole approved. Plain names keep generated code predictable; themed commands make the tooling fun, and plain aliases mean an agent's first guess always works. |

## Open questions

Adoption lens: since no model has Rodeo in its training data, adoption hinges on a tiny complete spec that fits in an agent's context (for example an llms.txt-style primer), one-command install, and machine-readable compiler errors. Anything models couldn't infer from the primer is an adoption risk. The items below are ordered roughly by how often model testing exposed them.

1. **Standard library signatures.** The primer names modules but gives almost no signatures, and every model invented APIs (for example `fs.read` vs `fs.read_text` vs `fs.read_lines` vs `fs.read_csv`). Needs a compact signature reference.
2. **Errors beyond `?`.** The `Ok`/`Err` shape is decided (decision 6). Still open: how to construct an `Error`, what fields it carries, whether a `!T` can be stored in a variable, and what happens when `main` returns an error.
3. **Regions.** The memory model has no syntax or rules yet: implicit or declared, escaping values, copy vs reference semantics.
4. **Absence.** No optional type; behavior of missing map keys, out-of-bounds indexing, and null or missing JSON fields.
5. **Strings.** No escape for a literal `{` in interpolated strings; formatting rules.
6. **Units.** Duration literals are decided (decision 7). Still open: the full set of suffixes and whether other units (bytes, for example) get literals too.
7. **Mutability.** Does `let` freeze only the binding or also list, map, and struct contents?
8. **Statement boundaries.** Without semicolons, are newlines significant, and can expressions span lines? Trailing commas?
9. **Missing basics.** `while`, `break`, `continue`, ranges, `else if`, closures, imports and modules, numeric conversions, overflow.
10. **Library semantics.** Is an HTTP 404 an error? Does `proc` run a shell or an argument list, and is a nonzero exit an error? Does `env.args()` include the program name?
11. **Explicit types on loop variables and match payloads.** Some models called these redundant tokens, others called mandatory types a strength. Capable models typed them correctly, so the cost is mostly tokens.
12. **Enjoyment features (decision 5).** Whether to add `retry`, `timeout`, and `parallel` idioms. Personality placement is decided (decision 8).
13. **Adoption mechanics.** Format of the llms.txt-style spec, one-command install, and the JSON schema for compiler errors (code, span, expected/actual, fix).
