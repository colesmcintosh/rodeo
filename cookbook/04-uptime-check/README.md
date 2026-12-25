# 04 — Uptime check

Check a list of URLs in parallel with `task.map` and a `5s` timeout. Print status and latency. Exit 1 if any URL is down.

```
rodeo ride cookbook/04-uptime-check/main.rodeo -- cookbook/04-uptime-check/urls.txt
```

Pass `400ms` as a second argument to use a shorter timeout. Tests do that so the local `/slow` endpoint still counts as down. Latency varies, so `expected.txt` uses `{{LATENCY}}`.

Sample output from a local run:

```
url  status  latency_ms  result
http://127.0.0.1:18082/ok  200  3  up
http://127.0.0.1:18082/missing  404  4  down
http://127.0.0.1:18082/boom  500  2  down
http://127.0.0.1:18082/slow  0  403  timeout
checked: 4
down: 3
error: 3 URL(s) down
```

Features: `task.map` with a named function, `http.get_timeout`, duration literals `5s` and `400ms`, `time.now_ms()`, match on `!http.Response`.
