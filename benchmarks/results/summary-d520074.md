Rodeo commit: `d520074edc930c4bf0d71cc007b5ba2edf5782aa`. Measured 2026-12-26T04:00:23.216098+00:00.

Host: AMD EPYC 9V74 80-Core Processor, 9 available CPUs. Linux-6.18.64-x86_64-with-glibc2.41.

Toolchains: rust: rustc 1.101.0 (4fe83d837 2026-12-22); go: go version go1.27.3 linux/amd64; python: 3.12.16 (main, Dec  8 2026, 22:30:23) [Clang 23.1.3 ]; node: v24.24.0; cc: cc (Debian 14.2.0-19) 14.2.0.

### Median wall time, milliseconds

| Workload | Rodeo | Rust | Go | Python | Node |
| --- | ---: | ---: | ---: | ---: | ---: |
| Hello startup | **0.90** | 1.11 | 1.45 | 13.38 | 78.61 |
| JSON (50 KB) | 1.25 | **1.18** | 2.28 | 55.63 | 70.00 |
| JSON (51.6 MB) | 257.31 | **134.99** | 308.44 | 605.31 | 381.55 |
| CSV (1M rows) | 523.42 | **60.86** | 133.06 | 510.61 | 532.06 |
| Word frequency (100 MB) | 2,351.44 | **353.03** | 809.98 | 1,541.79 | 1,512.58 |
| Directory walk (100k files) | 272.11 | **119.77** | 217.03 | 348.11 | 417.42 |
| String build (500k appends) | 78.58 | **22.10** | 135.80 | 161.90 | 230.56 |
| Map (1M insert + lookup) | 1,039.11 | 1,364.33 | **908.30** | 1,137.86 | 1,398.18 |
| Subprocess (200) | 163.40 | **142.48** | 162.91 | 206.09 | 359.19 |
| HTTP (500, 8 workers) | 16.13 | **8.73** | 15.95 | 123.57 | 239.83 |
| Parallel primes (8 workers) | 20.98 | **18.25** | 22.05 | 407.13 | 181.04 |

### Median peak RSS, MiB

| Workload | Rodeo | Rust | Go | Python | Node |
| --- | ---: | ---: | ---: | ---: | ---: |
| Hello startup | **0.62** | 1.05 | 1.89 | 5.62 | 37.01 |
| JSON (50 KB) | **0.88** | 1.27 | 6.01 | 13.50 | 37.82 |
| JSON (51.6 MB) | 185.88 | **106.39** | 153.01 | 243.41 | 181.58 |
| CSV (1M rows) | 313.75 | 24.36 | **11.01** | 13.25 | 183.52 |
| Word frequency (100 MB) | 388.19 | 97.01 | **11.23** | 14.50 | 228.07 |
| Directory walk (100k files) | 33.75 | **1.27** | 11.33 | 13.38 | 51.90 |
| String build (500k appends) | **24.12** | 24.52 | 56.03 | 86.38 | 126.01 |
| Map (1M insert + lookup) | 264.88 | 128.24 | **99.38** | 134.64 | 178.66 |
| Subprocess (200) | **0.75** | 1.26 | 10.63 | 13.25 | 40.69 |
| HTTP (500, 8 workers) | 5.91 | **1.26** | 9.68 | 14.38 | 73.93 |
| Parallel primes (8 workers) | **0.75** | 1.25 | 5.26 | 16.12 | 178.26 |

### Hello executable size, KiB

| Language | As built | Stripped |
| --- | ---: | ---: |
| Rodeo | 97.1 | 86.9 |
| Rust | 4,498.9 | 329.4 |
| Go | 2,283.2 | 1,471.9 |

### Hello build and ride latency, milliseconds

| Measurement | Median | Min–max |
| --- | ---: | ---: |
| `rodeo_brand_cold` | 1,373.23 | 1,275.09–1,485.31 |
| `rodeo_brand_warm` | 47.14 | 37.76–50.73 |
| `rustc_optimized` | 70.70 | 63.65–102.70 |
| `go_build_cold` | 3,869.62 | 3,660.70–4,269.23 |
| `go_build_warm` | 146.89 | 127.14–350.88 |
| `rodeo_ride_cold` | 1,285.34 | 1,253.79–1,420.41 |
| `rodeo_ride_warm` | 1.97 | 1.71–3.31 |

Bold marks the lowest observed median, not a statistically significant win. See raw trials for ranges. RSS does not sum concurrent worker-process memory.
