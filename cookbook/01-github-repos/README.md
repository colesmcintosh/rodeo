# 01 — GitHub repos

Fetch a user's public repos, decode JSON into a struct, sort by stars, and print the top N.

```
rodeo ride cookbook/01-github-repos/main.rodeo -- colesmcintosh 5
```

Username defaults to `colesmcintosh`. Set `GITHUB_API_BASE` to point at a mock server. Tests serve `repos.json`.

Sample output:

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
