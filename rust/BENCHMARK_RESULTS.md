# Rust vs Blood vs Go benchmark results

Status: Rust PDF-sweep and page-scaling numbers measured 2026-12-27
(single worker, release build; comparison baselines are the same-session
C/Blood/V reruns and the earlier committed Go sweep). The x10 harness
was not run. Full tables: `BENCH_PDF_RESULTS.md`, `BENCH_PAGES_RESULTS.md`.

## Blood baseline (committed in `blood/BENCHMARK_RESULTS.md`, 2026-12-26)

- Mixed 80/15/5 weighted equivalent: compliant about 138 ops/sec, non-compliant about 274 ops/sec.
- | Mean throughput (ops/sec) | 1140.59 | 1171.68 | 2349.29 | 2623.99 |
- Mean throughput 2,869.61 ops/sec, median 2,922.60, best 3,117.16,
- ## Five-session aggregate (50 runs)

Full Blood x10 comparison table (vs Go PR #5/#6/#4), methodology and
caveats: see `../blood/BENCHMARK_RESULTS.md`. Five-session Blood x10
aggregate mean: 2,920.04 ops/sec (48 workers, 5,000 mixed ops/run).

## Rust PDF sweep vs C/Blood/V/Go (2026-12-27)

Ops/sec at the largest cell (1000 iters retail/active, 300 iters HFT).
Geomean vs Rust: C 0.94x (Rust/C 1.06x), Blood 1.71x in Rust's favor,
V 1.55x, Go 1.83x. Total sweep generation time: Rust 29.0s (fastest),
C 30.4s, V 40.0s, Go 49.3s, Blood 56.8s. Rust is single-threaded
throughout; C's HFT cells include its parallel deflate. Rust output
sizes are larger (miniz_oxide ratio): retail comply 210,834 B,
HFT comply 909,991 B vs C 199,689 / 784,943 B.

| Harness | Rust result | Blood baseline | Notes |
|---|---|---|---|
| bench_pdf.py sweep (single worker) | measured above | measured same session | retail/active/hft, comply + nocomply |
| bench_pages.py (exact pages) | comply 49-51k pg/s (1.83-2.01x Blood), nocomply 77-82k pg/s at 200p+ except 100p anomaly below | see BENCH_PAGES_RESULTS.md | 100/200/300/500 pages, comply + nocomply |
| bench_x10.py (48 workers x10) | not run | mean 2,920.04 ops/sec (5-session aggregate) | 80/15/5 mix, cache on |

Anomaly: the 100-page nocomply cell measures 29,237 pg/s, far below
the 200p cell (78,252 pg/s) and below C/Blood/V at 100p — and manual
reruns of that cell reproduce ~330 docs/sec consistently while 200p
is unaffected. It is recorded as measured; cause not yet identified
(first-cell fixed cost inside the timed loop is the prime suspect).
