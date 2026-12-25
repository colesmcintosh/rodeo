# 03 — Log scan

Count log levels, list the top error messages and IPs, and exit nonzero when the error rate exceeds a threshold. Useful as a CI gate.

```
rodeo ride cookbook/03-log-scan/main.rodeo -- cookbook/03-log-scan/app.log 50
```

The second argument is the error-rate percent. Default is `50`. The fixture is `33.33`, so `50` succeeds and `10` exits 1.

Sample output:

```
lines: 12
ERROR: 4
INFO: 6
WARN: 2
error_rate: 33.33
top errors:
  2  disk full
  1  connection reset
  1  timeout talking to db
top ips:
  3  10.0.0.1
  3  10.0.0.8
  2  10.0.0.2
  2  192.168.1.9
  1  10.0.0.3
```

Features: maps as counters, `sort_by` for ranking, `f64` rates, `main` returning `Error` for a nonzero exit.
