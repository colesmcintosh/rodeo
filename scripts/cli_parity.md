# Rodeo CLI comparisons

Run from the repo root on Linux or macOS with Python 3.9+ (standard library).
Use trusted executables. The harness runs generated programs and isolates files,
but provides no security sandbox. The fixtures and comparisons work offline.
The reference needs a working `cc` for `ride` and `brand`.

## Verify the harness

Build the frozen Rust reference in a separate worktree. This assumes the locked
Cargo dependencies are cached. Create the worktree once, then keep it clean.

```sh
rev=e7d86308cdbdfdaebd032302244830ae95ac5271
git worktree add --detach ../reference-integration "$rev"
(cd ../reference-integration && cargo build --locked --offline --bin rodeo)
ref=$PWD/../reference-integration/target/debug/rodeo
mkdir -p target
RODEO_REFERENCE="$ref" python3 scripts/test_cli_parity.py -v
python3 scripts/cli_parity.py --reference "$ref" --reference-rev "$rev" \
  --candidate "$ref" --candidate-rev "$rev" --tier all > target/self-check.json
```

The tests use `RODEO_REFERENCE` (default `target/debug/rodeo`). They exercise all
tiers, verify cleanup, reject an invalid reference and use the system `true`
executable to force mismatches. This negative control should exit 1 and show a
file-only mismatch on `fmt/indent`.

```sh
python3 scripts/cli_parity.py --reference "$ref" --reference-rev "$rev" \
  --candidate /usr/bin/true --tier fmt > target/mismatch.json
```

## Compare a staged build

The standalone C11 lexer uses its own token probe. These cases require a build
that accepts Rodeo CLI arguments for the selected features. Set `candidate`
and `candidate_rev` to the executable path and its build revision.
Select independent tiers explicitly, for example

```sh
python3 scripts/cli_parity.py --reference "$ref" --reference-rev "$rev" \
  --candidate "$candidate" --candidate-rev "$candidate_rev" \
  --tier cli --tier check > target/comparison.json
```

| Tier | Observations |
| --- | --- |
| `cli` | Version, help, alias, unknown command and missing argument |
| `check` | Valid files, lexical, parse and type errors, suggestions, human and JSON diagnostics |
| `fmt` | Source bytes after success and failure |
| `ride` | Literal argv, cookbook CSV stdout and written report, wordcount runtime failure |
| `brand` | Execute the built hello program and verify a rejected build leaves no binary |

`all` selects these fixtures only. A match says nothing about omitted tiers or
untested behaviors such as the REPL, HTTP, concurrency or the rest of the SPEC.
Identical executable hashes are labeled `self-check`. The JSON report records
paths, SHA-256 hashes, optional caller-supplied revisions, both `--version`
probes (compared only in `cli`), input hashes, arguments, results and differences.
A summary goes to stderr. Exit 0 means every selected case matched, 1 means a
difference, and 2 means a setup error, invalid reference or 30-second process timeout.

Each side of each case gets fresh work, home, temporary and cache directories.
Only PATH and optional CC carry over. Relative filenames, fixed locale and time
zone, and fixtures without clocks avoid volatile output. Streams, including JSON,
and selected text files are compared byte for byte with no normalization. The
report uses UTF-8 with Python's `surrogateescape` for invalid bytes. Native code
layout and build IDs vary by compiler, so `brand` compares executability, exit
status and streams of the generated program. Cache contents are implementation details.
