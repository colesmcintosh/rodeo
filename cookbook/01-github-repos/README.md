# 01 — GitHub repos

Fetch a user's public repos, decode JSON into a struct, sort by stars, and print the top N.

```
GITHUB_API_BASE=https://api.github.com rodeo ride cookbook/01-github-repos/main.rodeo -- colesmcintosh 5
```

Username defaults to `colesmcintosh`. Set `GITHUB_API_BASE` to point at a mock server. Tests serve `repos.json`.

Sample output:

```
user: colesmcintosh
repos: 6
top 5:
rodeo  stars=42  language=Rodeo
agent-protocol  stars=17  language=Python
adk-python  stars=9  language=Python
notes  stars=9  language=Markdown
hello  stars=3  language=Go
```

Features: `http.get`, `json.parse<[Repo]>`, extra JSON fields ignored, `sort_by`, `!T` + `?`, env args.
The fixture uses string `language` values. Live GitHub may send `"language": null`, which v0 rejects for a declared `str` field.
