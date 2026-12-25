# Rodeo v0 syntax interviews: report

Date: Dec 24, 2026 (America/Chicago). Primer under test: [`../primer.md`](../primer.md) (55 lines).
Raw prompts, requests, responses, and outputs: `interviews/<provider>__<model>/`. Files named `C_v1_*` are the first C run, made before the "feel great for an agent" question (decision 5) was added; `C_*` is the rerun with that question.

## Setup

Models were picked from the live OpenRouter model list (`../models.json`, fetched Dec 24, 2026).

| Tier | Model ID | Released | Why |
|---|---|---|---|
| Strong | `openai/gpt-6.3-astra` | Dec 11, 2026 | Latest OpenAI flagship |
| Strong | `anthropic/claude-opus-5.6` | Dec 21, 2026 | Latest Anthropic flagship |
| Strong | `google/gemini-4-carbon` | Nov 10, 2026 | Google's frontier coding model (the newer Gemini Helium succeeds the efficiency-tier Hydrogen) |
| Strong | `x-ai/grok-4.7` | Sep 21, 2026 | Latest xAI flagship |
| Small | `qwen/qwen4-35b-a3b` | Dec 3, 2026 | Small open-weight Qwen (3B active) |
| Small | `google/gemma-4-26b-a4b-it` | Apr 3, 2026 | Small Gemma (3.8B active) |
| Small | `meta-llama/llama-3.1-8b-instruct` | Jul 2024 | Small Llama |
| Small | `mistralai/ministral-8b-2512` | Dec 2, 2025 | Small Mistral |

- Tasks: **A** = primer + write 6 automations (code only). **B** = cold read of a Rodeo snippet with no primer: explain it, then extend it. **C** = strong models only: ambiguities, what would make generation more reliable, and what would make Rodeo feel great for an agent.
- Settings: `max_tokens` 16000 (A) or 8000 (B, C). `temperature` 0.2 where the endpoint accepts it; the OpenAI and Anthropic endpoints don't list temperature support, so none was sent. Reasoning was left at each model's default.
- 23 calls in total, about $0.83. Grok 4.7's task A used 33,192 reasoning tokens and cost $0.21 by itself.
- Every response finished with `stop`; none were truncated.
- Scripts: `../run_interviews.py` (calls), `../check_compliance.py` (heuristic rule checks, output in `checks.json`). Scores below come from reading every output by hand, with the script as a cross-check.

## Scorecard

Task A grades cover the six programs. "Typed" means every binding, parameter, return type, and loop variable carries an explicit type.

| Model | Tier | A: typed everywhere | A: no semicolons | A: `?` / `!T` used correctly | A: `where` loops used | A: foreign syntax leaked in | B: cold read correct (`!void`, `?`, `where`, `let`/`var`) | B: extension stayed in style |
|---|---|---|---|---|---|---|---|---|
| gpt-6.3-astra | Strong | Yes (24/24 bindings, all loops) | Yes | Yes | Yes (3 loops) | None | Yes, all four | Yes |
| claude-opus-5.6 | Strong | Yes (20/20) | Yes | Yes | Yes (4) | None | Yes, all four | Yes |
| gemini-4-carbon | Strong | Yes (29/29) | Yes | Yes | Yes (4) | Trailing commas in struct literals | Yes, all four | Yes |
| grok-4.7 | Strong | Yes (35/35) | Yes | Yes | Yes (2) | None | Yes, all four | Yes |
| qwen4-35b-a3b | Small | Yes (21/21) | Yes | Yes | Yes (4) | None in syntax; mutated a `let` map | Yes, all four | Yes |
| gemma-4-26b-a4b-it | Small | Mostly: bindings typed, but `Ok(resp)` match bindings untyped | Yes | Partly: wrote `let res: !http.Response = http.get(...)` and matched on it instead of using `?` | Yes (3) | `let mut` (8 times), `while`, `1..n` ranges, `fn(u: str) -> !void {...}` closure | Partly: `!void` read as "side-effect or exception-throwing" | Mostly: one untyped `let file_handle = ...` |
| llama-3.1-8b-instruct | Small | Mostly: one untyped tuple loop `for (ext, size) in sizes` | Yes | Yes, but also `panic(...)` | Rarely (1) | Single-quoted strings, `+=`, tuple destructuring, Python slices `parts[1..]`, map type `{[str]: i64}` | Partly: `!void` read as plain "void"; `let`/`var` not explained | No: ternary `?:` (which collides with `?`), wrong argument index, `fs.write` in a loop overwrites the file |
| ministral-8b-2512 | Small | No: all 4 loop variables untyped | No: 30 lines end in `;` | Mostly no: `?` used once, and put on calls that don't fail | Rarely (1) | Rust closures `\|x\|`, `.map`/`.filter_map`/`.collect`, `async`, `.then`, `parse::<f64>`, `loop`/`catch`, `let mut`, `+=`, `format!`-style `format!` | No: `!void` read as "never returns" | Yes (it copied the snippet's style) |

Summary: all four strong models, plus Qwen4-35B-A3B, followed every surface rule in decision 4 (explicit types, no semicolons, `?`, `!T`, `where`) in both A and B. The three smaller models broke rules and pulled in Rust, Python, or JavaScript syntax. On the cold read, the same five models understood `!void` correctly; the three smaller ones misread it.

## Top failure patterns

1. **Standard library calls were invented, and names diverged.** The primer names the modules but gives almost no signatures, so every model made up APIs. Examples:
   - Reading a file: `fs.read` (Opus, Gemma, Qwen, Grok, Ministral), `fs.read_text` (Gemini), `fs.read_lines` (Llama), `fs.read_csv<Sale>` (GPT).
   - Running a command: `proc.run` (most), `proc.shell` (Gemini). Its return type was `proc.Output`, `proc.Result`, or plain `str` (Llama, Ministral, Grok).
   - Timeouts: `http.get_timeout(url, ms)`, `http.get_timeout(url, seconds)`, `http.get_with_timeout`, `http.get(url, timeout: 5)`, `http.get(url, 5000)`.
   - Sleep: `time.sleep` in seconds or milliseconds, `time.sleep_secs`.
2. **Error handling beyond `?` is unspecified.** To retry or report a failure, models had to match on a `!T`, and they split three ways on the error arm: `Err(...)` (GPT, Opus, Grok), `Failed(msg: str)` (Gemini, Gemma, borrowed from the primer's `Status` enum), and `Error(msg: str)` (Qwen). The payload type also split between `Error` and `str`. For building an error, Opus invented `fail("...")` and Qwen invented `return Error("...")`.
3. **`!T` was misread as a value type.** Gemma and Ministral wrote `let res: !http.Response = http.get(url)` and matched on `res`. The primer never says whether a `!T` can be held in a variable.
4. **Timeout and sleep units were split between seconds and milliseconds.** Opus and Grok used seconds; GPT and Gemini used milliseconds for timeouts; Qwen used milliseconds; Gemma used seconds.
5. **Mutability of `let` contents is unclear.** Qwen declared `let totals: {str: i64} = {}` and then assigned `totals[ext] = ...`. Opus raised the same question in C.
6. **Literal `{` in strings.** Three of four strong models flagged in C that there is no way to write a literal brace, which JSON and shell work need constantly.
7. **Small-model leakage.** `let mut`, semicolons, untyped loop variables, closures, `+=`, single quotes, ternaries. Ministral 8B produced mostly Rust with Rodeo keywords.
8. **Argument indexing.** Llama's extension used `args[1]` as the minimum-stars argument. Models disagreed on whether `env.args()` includes the program name (GPT assumed it excludes it).

## Invented syntax for gaps: convergence vs divergence

| Gap | What models wrote | Verdict |
|---|---|---|
| Struct literal | `Commit { hash: parts[0], message: parts[1] }` (Opus, Gemini, GPT, Qwen, Grok). Gemma used `{ hash: ..., msg: ... }` with no type name. | **Converged** (Rust-style named literal) |
| Append to list | `commits.push(commit)` (Opus, Gemini, GPT, Gemma, and the B snippet's `.push`). Grok used `append(commits, x)`; Ministral used `.collect()`. | **Converged** on `.push` |
| Split lines | `.lines()` (Opus, Gemini, GPT) vs `.split("\n")` (Gemma, Llama, Qwen, Ministral) vs `str.lines(text)` (Grok) | Split |
| Concurrency | `task.spawn(f, arg)` + `task.join(h)` (GPT, Gemini, Gemma); `task.map(urls, f)` (Opus, Qwen); `task.parallel(urls, f)` (Grok); `task.join_all` (Ministral) | Two camps: spawn/join and a parallel map. Both pass a named function, not a closure. |
| Closures | Mostly avoided; named helper functions instead. Gemma: `fn(u: str) -> !void {...}`. Ministral: Rust `\|x\|`. | Weak signal for `fn(x: T) -> U { ... }` |
| Timeout | `http.get_timeout(url, n)` (GPT, Opus, Gemini, Grok); `http.get_with_timeout` (Gemma, Ministral) | **Converged** on `http.get_timeout`, units diverge |
| Sleep | `time.sleep(...)` (Opus, GPT, Gemma, Qwen, Ministral); `time.sleep_secs` (Gemini, Grok) | **Converged** on `time.sleep`, units diverge |
| CLI args | `env.args() -> [str]` (GPT, Opus, Gemini, Gemma, Qwen, Grok; also in the B snippet). Ministral used `proc.args()`. | **Converged** |
| Directory walk | `fs.walk(".") -> ![fs.Entry]` with `.is_file`, `.size`, extension (GPT, Opus, Gemini, Qwen; Ministral `fs.walk`). Others: `fs.walk_dir`, `fs.read_dir`, `fs.list`. | **Converged** on `fs.walk` + `fs.Entry` |
| Map default lookup | `m.get_or(k, 0)` (Opus, GPT); `m.get(k, 0)` (Qwen, Ministral); `map.get(m, k, 0)` (Grok); `if k in m` (Gemma); `contains` (Gemini) | Leaning `.get_or`, not settled |
| Map keys | `totals.keys()` (GPT, Opus, Gemini, Qwen); `map.keys(totals)` (Grok) | **Converged** on `.keys()` |
| Method vs function style | Method style `s.lines()` everywhere except Grok, which used free functions `str.lines(s)`, `len(xs)`, `map.get(m, k, d)` | **Converged** on methods |
| Length | `.len()` (GPT, Opus, Gemma, Qwen, Ministral, and most B extensions); Grok A used `len(x)` and Grok B wrote `args.len` as a field | **Converged** on `.len()` |
| String to number | A: `parse_f64()` (Opus, Gemini), `f64.parse(s)` (Gemma, Grok), `.parse<i64>()` (Qwen), `.parse()` (Llama, Ministral). B: `i64.parse(s)` (GPT, Gemini, Grok), `json.parse<i64>(s)` (Opus, Qwen, Gemma), `s.parse<i64>()` (Llama, Ministral) | **Diverged** |
| Error arm in `match` | `Err` (3), `Failed` (2), `Error` (1) | **Diverged** |
| Retry | `match` on the call inside a `for` over a list of attempts, with `time.sleep` doubling (GPT, Opus, Gemini, Grok, Qwen recursively). No model invented a retry keyword. | Converged on the pattern |
| Loops for counting | `for i: i64 in [1, 2, 3, 4, 5]` or a literal list (GPT, Gemini, Grok, Opus, Llama) rather than ranges, except Gemma and Llama `0..n` | Mild convergence on iterating literal lists; ranges unspecified |

## What the strong models said in C

Ambiguities named by most or all four:
- **Regions** are the memory model, but no syntax or rules are given: who creates them, whether values can escape, copy vs reference. Opus called this the biggest gap.
- **Errors**: how to construct, inspect, catch, or recover from one; what `Error` holds; what `main` does when it returns an error.
- **Absence**: no optional type; behavior of missing map keys, out-of-bounds indexes, and null or missing JSON fields.
- **Standard library**: module names alone aren't enough. All four said this is the largest source of invented APIs.
- **Strings**: no escape for a literal `{`, and no format rules.
- Also: struct and enum construction, whether `let` freezes contents, newline/statement rules without semicolons, imports, `while`/`break`, ranges, closures, and whether HTTP 404 or a nonzero exit code is an error.

What would make generation more reliable (all four):
- A compact, authoritative standard-library signature list that fits in a prompt.
- Complete, compiler-verified example programs for common automations.
- One canonical way to do each thing, plus an explicit "not in Rodeo" list of forms from Rust, Go, Python, and TypeScript.
- Compiler diagnostics that state the exact fix, ideally as JSON, reporting all errors in one pass.

Pushback on decision 4: Opus suggested reconsidering mandatory types on loop variables and match payloads, calling them redundant tokens and one more place to be wrong. Gemini, by contrast, called mandatory explicit types "already a superpower" that anchors generation. In task A, every strong model and Qwen typed loop variables correctly, so the rule cost nothing in compliance for capable models; the small models were the ones that dropped loop-variable types.

### What would make Rodeo feel great for an agent (decision 5)

- **Predictability is the delight.** GPT: "The ideal agent experience is writing a nontrivial automation in one pass, compiling it successfully, and finding that it behaves exactly as the code suggests. Predictability is a form of delight." Opus: getting a script right on the first compile, or having one precise error lead straight to the second fix, matters more than clever syntax. Grok: "The next token should be obvious."
- **High intent density.** GPT proposed `http.get_json<[User]>(url)?` and `for user: User in users where user.active parallel 8 { ... }`. Opus proposed `http.get(url)?.json<User>()?` and `proc.run(["git", "status"])?.stdout`.
- **Built-in resilience idioms.** Opus: `retry 3 { ... }`, `timeout 5s { ... }`, `for ... parallel 8`, with duration literals like `5s`. Gemini: `for parallel url: str in urls`, and injection-safe command interpolation `proc.run("git commit -m {msg}")`.
- **Errors that contain the patch.** Opus's example: `E012 line 8: expected i64, got str` with `fix: replace ...`. Also: report all errors at once, offer JSON output, and have `rodeo fix` apply unambiguous fixes. Gemini suggested an auto-healer that fills in a missing type annotation.
- **Tooling agents can query.** `rodeo check --json`, `rodeo doc http` for exact signatures, `rodeo fmt`, and `--dry-run` to log side effects without performing them (Opus). Opus also suggested declared capabilities (`uses net, fs.read`) so an agent and its user can trust a script before running it.
- **Personality in tooling, boring names in code.** GPT and Opus both said to keep core names like `http.get` plain, because predictable names are the ones agents guess correctly, and to put the cowboy theme in tools: `rodeo ride`, `rodeo wrangle` (format), `rodeo corral` (dependencies), `lasso` for parallel tasks. Gemini disagreed and wanted thematic keywords in the language itself: `buck("bad status")` to raise an error, `task.lasso([...])`, `wrangle` for regex, `corral { ... }` for scoped arenas. Grok: personality is welcome "if the verbs stay stable".

## Recommended next syntax decisions

These are recommendations from the interviews, not decisions. Cole decides.

1. **Specify the `Error` type and matching.** Define `Error` with at least `msg: str`, and make `!T` matchable as `Ok(v: T)` and `Err(e: Error)`. `Err` was the plurality choice and matches Rust, which agents know; `Failed` collides with user enum variants. Add a constructor, e.g. `fail("bad status {s}") -> Error` or `Error("...")`. Say that a `!T` must be consumed by `?`, `match`, or `return`, and can't be stored as a plain value.
   ```
   match http.get(url) {
       Ok(res: http.Response) => print(res.body),
       Err(e: Error) => print("failed: {e.msg}"),
   }
   ```
2. **Struct literals:** `Commit { hash: h, message: m }`, with no trailing comma (only Gemini added them).
3. **Methods, not free functions:** `xs.push(x)`, `xs.len()`, `s.lines()`, `s.split(sep)`, `m.keys()`, `m.get_or(k, default)`.
4. **One string-to-number form.** Models split between `i64.parse(s)`, `s.parse<i64>()`, `s.parse_f64()`, and reusing `json.parse<i64>(s)`. Pick one and show it in the primer.
5. **Concurrency:** `task.spawn(f, arg) -> task.Handle<T>` and `task.join(h) -> !T`, plus a parallel map `task.map(urls, f) -> [!T]` or `task.parallel`. Both camps passed named functions, so closures can wait.
6. **Timeouts and durations:** `http.get_timeout(url, 5s)` with duration literals (`5s`, `200ms`), which removes the seconds/milliseconds ambiguity. Same for `time.sleep(1s)`.
7. **Standard library signatures in the primer** (the llms.txt-style spec): `fs.read`, `fs.write`, `fs.walk` returning `[fs.Entry]`, `proc.run`, `env.args` (state whether it includes the program name), `json.parse<T>`, `http.get`. This was the top request from every strong model.
8. **Brace escaping in strings**, e.g. `"{{"` for a literal `{`.
9. **Mutability rule:** state whether `let` freezes only the binding or also the contents.
10. **Agent-facing extras to consider:** `retry`/`timeout`/`parallel` idioms, JSON diagnostics with a `fix` field, `rodeo check --json`, and cowboy-themed tool names with plain library names.

## Adoption lens (north star)

Anything the models couldn't infer from the primer is an adoption risk, because no model has Rodeo in its training data. The surface syntax was inferred well by strong models and Qwen. What they couldn't infer, and so invented inconsistently, was everything around it: standard-library signatures, error construction and matching, units, string escaping, and regions. Those gaps are the adoption risks to close first in a tiny complete spec.
