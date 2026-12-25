# 05 — Duplicate finder

Walk a directory, group files by size, then compare contents. Print duplicate groups and reclaimable bytes. The stdlib has no hash function, so this recipe compares file bodies.

```
rodeo ride cookbook/05-dupe-finder/main.rodeo -- cookbook/05-dupe-finder/tree
```

Sample output:

```
files: 8
groups: 2
reclaimable: 49
size=16 copies=3 reclaim=32
  cookbook/05-dupe-finder/tree/backup/readme.txt
  cookbook/05-dupe-finder/tree/docs/copy.txt
  cookbook/05-dupe-finder/tree/readme.txt
size=17 copies=2 reclaim=17
  cookbook/05-dupe-finder/tree/backup/two.txt
  cookbook/05-dupe-finder/tree/docs/one.txt
```

Features: `fs.walk`, `fs.Entry`, maps keyed by `i64`, nested loops, `where entry.is_file`.
