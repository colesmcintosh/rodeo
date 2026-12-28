# 06 — Git stats

Run `git log` through `proc.run` with an argument list, then print commits per author and the busiest day.

```
rodeo ride cookbook/06-git-stats/main.rodeo -- .
```

The log format puts the date first. Everything after the first `|` belongs to the author name, so `Alice` and `Alice|Ops` count separately.

Tests build a tiny repo with Alice, Bob, and Cara commits. Pass that repo path as the argument.

Sample output:

```
commits: 5
authors: 3
  3  Alice
  1  Bob
  1  Cara
busiest_day: 2026-03-02 (3)
```

Features: `proc.run(["git", "-C", repo, "log", ...])`, no shell, `split`, maps, `sort_by` with a descending count key.
