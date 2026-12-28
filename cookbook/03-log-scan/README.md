# 03 — Log scan

Count log levels, list the top error messages and IPs, and exit nonzero when the error rate exceeds a threshold. Useful as a CI gate.

```
rodeo ride cookbook/03-log-scan/main.rodeo -- cookbook/03-log-scan/app.log 50
```

The second argument is a percentage from `0` through `100` (default `50`). The gate compares the unrounded rate and allows equality. The fixture has 4 errors in 12 lines. It displays `33.33`, but a threshold of `33.33` fails and `33.34` passes.

For a CI check, read the exit status. When the rate exceeds the threshold, the recipe still prints the report to stdout, writes the counts and limit to stderr, and exits 1. An invalid threshold exits 1 before the scan.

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
