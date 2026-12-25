1. Ambiguities

**Memory.** Regions are the memory model, but there is no syntax or rule for creating a region, what lives in it, whether values are copied or referenced, or whether anything can outlive the function that allocated it. An agent cannot tell if returning a struct, list, or string is legal.

**Errors.** `!T` and `?` are shown, not defined. Unknown: the `Error` type, how to construct one, whether `?` is allowed only in `!` functions, how HTTP status failures differ from transport failures, and how to handle an error instead of propagating it. No `match` on errors is shown.

**Statements vs layout.** “No semicolons” does not say whether newlines are significant, whether a block is an expression, or whether `return` is required. The trailing commas in `match` are also unexplained.

**Data model.** No indexing, length, update, or missing-key behavior for `[T]` and `{K: V}`. No rule for mutating fields of a `let` struct, or for `+=` versus `=`. No absence type besides errors. Enum payloads look named (`Failed(msg: str)`), but patterns repeat types, so it is unclear what is a pattern binding and what is a type.

**Strings and operators.** `{expr}` interpolation has no escape for a literal `{`, no formatting, and no defined set of interpolatable types. Operators, precedence, equality, and overflow behavior are absent.

**Generics and modules.** `json.parse<T>` implies generics, but defining them is unspecified. `http.get` is used with no import syntax. `fs`, `proc`, `time`, `env`, and `task` are names only.

**Failure policy.** Out-of-bounds, missing keys, and overflow: panic, error, or wrap? Unspecified, so an agent will invent one.

2. What would make generation reliable

A short normative spec, not more prose: grammar; newline and `return` rules; copy/ownership rules (even “all values are copied; regions are implicit and nothing escapes”); the full `Error` type plus construct, `?`, and `match`; signatures for every stdlib function you expect agents to call; list/map operations and their failure mode; string escape rules; operator table; one complete program that mutates, loops, returns an error, and handles one locally. State explicitly what does not exist (methods, inference, nulls, references) so agents do not fill gaps from other languages.