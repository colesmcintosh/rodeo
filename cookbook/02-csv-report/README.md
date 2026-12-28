# 02 — CSV sales report

Read a sales CSV, group by region and product, and write totals plus averages with two decimal places.

```
rodeo ride cookbook/02-csv-report/main.rodeo -- cookbook/02-csv-report/sales.csv sales-report.txt
```

Use the header `region,product,units,amount` in that order. Each nonblank row needs four unquoted, comma-separated fields. The last field is the total for that sale, so the recipe sums it directly. Counts and averages are per row, regardless of units.

The recipe splits on commas and uses `|` between region and product in the grouping key. Keep commas out of values and pipes out of both labels. A missing header, a wrong field count or a pipe in a label stops the run before it writes the report. Check the exit status before reading an existing report.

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
