# Collect findings without dropping good rows

Read one JSON object per line. Each finding needs an integer `id`.
Two workers decode rows with `task.map`. Matching each result keeps valid IDs
in input order and reports the one-based line numbers that need repair.

Run from this directory with Rodeo v0.1.1.

```sh
rodeo rope --json main.rodeo
rodeo ride main.rodeo -- findings.jsonl
```

Expected stdout (exit 0, [golden](findings.out))

```json
{"ids":[42,7],"failed_lines":[]}
```

```sh
rodeo ride main.rodeo -- mixed.jsonl
```

Expected stdout (exit 1, [golden](mixed.out))

```json
{"ids":[42,7],"failed_lines":[2,4]}
```

Line 2 has a null ID and line 4 has no ID. Capture stdout even on failure.
The message `error: invalid findings` goes to stderr. A file read error
exits before any report is printed.
