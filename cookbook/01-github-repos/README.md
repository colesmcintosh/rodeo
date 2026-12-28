# 01 — GitHub repos

Rank one page of a user's public repositories by stars. The recipe makes one request to
`/users/{username}/repos`. The limit controls how many rows it prints after sorting.
It doesn't fetch additional pages, so `repos` counts only the returned page.

```
rodeo ride cookbook/01-github-repos/main.rodeo -- colesmcintosh 5
```

The username defaults to `colesmcintosh` and the limit to 5.

## Reproduce the sample offline

From the repository root, serve the same fixture as the tests with Python 3.7+.
Only the temporary directory is served.

```sh
fixture=$(mktemp -d) &&
  mkdir -p "$fixture/users/colesmcintosh" &&
  cp cookbook/01-github-repos/repos.json "$fixture/users/colesmcintosh/repos" &&
  python3 -m http.server 18081 --bind 127.0.0.1 --directory "$fixture"
```

In a second terminal at the repository root, override the API base for this run.
Stop the server with Ctrl+C when finished.

```sh
GITHUB_API_BASE=http://127.0.0.1:18081 NO_PROXY=127.0.0.1 rodeo ride cookbook/01-github-repos/main.rodeo -- colesmcintosh 5
```

Expected output from the fixture:

```
user: colesmcintosh
repos: 6
top 5:
rodeo  stars=42
agent-protocol  stars=17
adk-python  stars=9
notes  stars=9
hello  stars=3
```

Features: `http.get`, `json.parse<[Repo]>`, extra JSON fields ignored, `sort_by`, `!T` + `?`, env args.
The struct decodes `name` and `stargazers_count` only. GitHub often sends `"language": null`, and v0 has no optional type, so `language` stays an extra field and null is ignored.
