# Rodeo roadmap

Rodeo is v0.1.1. The production compiler is the Rust crate in `crates/rodeo`. A C11 rewrite lives in `compiler/` and is not the released CLI yet.

This file tracks what is shipped versus what is still open. Design notes and benchmark write-ups stay outside this repository.

## Now

- [x] Language specification, lexer, parser, and explicit types
- [x] Type checker with human and JSON diagnostics (`rodeo rope --json`)
- [x] Native backend through C, compiled-script cache, and CLI (`ride`, `brand`, `wrangle`, `rope`, `saddle`)
- [x] Standard library: `fs`, `json`, `http`, `proc`, `env`, `time`, `task`
- [x] Formatter and interactive / JSON REPL
- [x] Tagged v0.1.1 archives for Linux x86-64 and Apple silicon macOS
- [ ] Keep `SPEC.md`, `llms.txt`, and the CLI aligned with shipped behavior
- [ ] Security hardening of untrusted input, generated C, cache, HTTP, and CI

## Next

- [ ] Close the largest measured gaps versus optimized Rust: CSV, word frequency, string building, directory walk
- [ ] Finish C11 compiler parity with the production Rust CLI, then cut over
- [ ] Document remaining platform prerequisites as they are verified
- [ ] Enable private vulnerability reporting and keep `SECURITY.md` current

## Later

- [ ] Package manager (`rodeo corral` is a stub; v0 programs use the built-in library)
- [ ] Optional types (`?T`) — waiting on a language design decision
- [ ] Additional release targets beyond Linux x86-64 and Apple silicon macOS
- [ ] Imports, user packages, and other syntax deferred until agent evals show a need
