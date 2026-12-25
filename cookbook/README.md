# Rodeo cookbook

Six automation recipes in idiomatic Rodeo. Each folder has `main.rodeo`, a short README, fixtures, and `expected.txt`.

Run from the repository root after `./install.sh`. Tests use local servers and temp dirs only.

| Recipe | What it shows | How to run |
| --- | --- | --- |
| [01-github-repos](01-github-repos/) | HTTP + JSON struct decode, extra and null fields ignored, sort by stars | `rodeo ride cookbook/01-github-repos/main.rodeo -- colesmcintosh 5` |
| [02-csv-report](02-csv-report/) | CSV parse, group totals/averages, `fmt(2)`, write a report | `rodeo ride cookbook/02-csv-report/main.rodeo -- cookbook/02-csv-report/sales.csv sales-report.txt` |
| [03-log-scan](03-log-scan/) | Log counts, top errors/IPs, nonzero exit for CI | `rodeo ride cookbook/03-log-scan/main.rodeo -- cookbook/03-log-scan/app.log 50` |
| [04-uptime-check](04-uptime-check/) | `task.map`, `5s` timeout, status/latency table | `rodeo ride cookbook/04-uptime-check/main.rodeo -- cookbook/04-uptime-check/urls.txt` |
| [05-dupe-finder](05-dupe-finder/) | `fs.walk`, group by size then content, reclaimable bytes | `rodeo ride cookbook/05-dupe-finder/main.rodeo -- cookbook/05-dupe-finder/tree` |
| [06-git-stats](06-git-stats/) | `proc.run` argument list, commits per author, busiest day | `rodeo ride cookbook/06-git-stats/main.rodeo -- .` |

Recipe 01 talks to GitHub unless `GITHUB_API_BASE` points at a mock. Recipe 04 needs reachable URLs; replace `urls.txt` for a real check.
