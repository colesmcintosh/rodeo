# 02 — CSV sales report

Read a sales CSV, group by region and product, and write totals plus averages with two decimal places.

```
rodeo ride cookbook/02-csv-report/main.rodeo -- cookbook/02-csv-report/sales.csv sales-report.txt
```

Sample output:

```
rows: 7
groups: 5
grand_total: 59.50
east gadget count=1 total=9.00 avg=9.00
east widget count=2 total=15.75 avg=7.88
north widget count=1 total=4.25 avg=4.25
west gadget count=2 total=10.50 avg=5.25
west widget count=1 total=20.00 avg=20.00
```

Features: `fs.read` / `fs.write`, `lines()`, `split`, `continue` to skip the header, maps of structs, `f64` math, `n.fmt(2)`.
