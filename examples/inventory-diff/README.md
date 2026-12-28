# Compare two version inventories

Run from this directory with Rodeo v0.1.1. Each line contains one
`name=version` pair. Surrounding spaces are trimmed. Versions are compared
as text, so `1` and `1.0` differ.

```sh
rodeo rope --json main.rodeo
rodeo ride main.rodeo -- before.txt after.txt
```

The [expected output](expected.out) lists changes in name order. The worker
version stayed the same, so it has no row.

```text
~ api 1.0 -> 1.1
- cache 4
+ queue 3
```

Both a successful diff and identical inventories exit 0. Identical inventories
produce no output. Check the exit status before treating silence as a match.

```sh
rodeo ride main.rodeo -- before.txt duplicate.txt
```

The duplicate entry exits 1 with `error: duplicate api in duplicate.txt` on
stderr. Both inventories are validated before the first change is printed.
