# C vs Blood vs Go benchmark results

Status: C PDF-sweep numbers measured 2026-12-27, second run after porting
the Blood performance improvements into C (16-subagent pass; first run
had C at ~0.5x Blood). Single worker, cache on, release build, idle
machine; Blood re-run in the same session for a same-machine comparison
— see `blood/BENCH_PDF_RESULTS.md`. The x10 harness was not run.

## Blood baseline (committed in `blood/BENCHMARK_RESULTS.md`, 2026-12-26)

- Mixed 80/15/5 weighted equivalent: compliant about 138 ops/sec, non-compliant about 274 ops/sec.
- Mixed 80/15/5 weighted equivalent: compliant about 138 ops/sec, non-compliant about 274 ops/sec.
- | Mean throughput (ops/sec) | 1140.59 | 1171.68 | 2349.29 | 2623.99 |
- Mean throughput 2,869.61 ops/sec, median 2,922.60, best 3,117.16,
- ## Five-session aggregate (50 runs)

Full Blood x10 comparison table (vs Go PR #5/#6/#4), methodology and
caveats: see `../blood/BENCHMARK_RESULTS.md`. Five-session Blood x10
aggregate mean: 2,920.04 ops/sec (48 workers, 5,000 mixed ops/run).

## C PDF sweep vs Blood (2026-12-27, same machine, single worker, cache on)

Ops/sec at the largest sweep cell (1000 iters retail/active, 300 iters HFT).
Full tables: `BENCH_PDF_RESULTS.md` here and `../blood/BENCH_PDF_RESULTS.md`.

| Tier | Mode | C ops/sec | Blood ops/sec | C/Blood | C bytes/op | Blood bytes/op |
|---|---|---:|---:|---:|---:|---:|
| retail | comply | 4379.95 | 3637.82 | 1.20 | 199689 | 197455 |
| retail | nocomply | 11641.19 | 5804.89 | 2.01 | 3574 | 3421 |
| active | comply | 1360.84 | 1098.38 | 1.24 | 207173 | 203947 |
| active | nocomply | 2352.16 | 1481.45 | 1.59 | 10645 | 10233 |
| hft | comply | 43.12 | 21.55 | 2.00 | 784943 | 718033 |
| hft | nocomply | 44.74 | 24.70 | 1.81 | 533694 | 489856 |

After porting the Blood performance improvements (hash-set glyph
tracking, register-standard reuse guard, allocation cuts in
content/layout/doc/structure/model, ICC/XMP caching, streaming PNG),
C is now faster than Blood in every cell of this run (1.15x–1.71x),
with similar output sizes. A later profiling pass found one more
C-side gap: stream deflate was ~58% of HFT document time and purely
sequential. `build_pdf` now pre-compresses streams in parallel
(up to 4 threads, byte-identical `compress2` output, sequential
fallback for small docs), lifting HFT comply from 28.3 to 43.1
ops/sec in the rerun above (2.00x Blood) and cutting total sweep
generation time to 30.4s (Blood 56.8s, V 40.0s). Single session on
an idle machine; treat as a range, not a precise constant (Blood's
own x10 sessions varied ~2x with thermal state, see below).

| Harness | C result | Blood baseline | Notes |
|---|---|---|---|
| bench_pdf.py sweep (single worker) | measured above | measured same session | retail/active/hft, comply + nocomply |
| bench_x10.py (48 workers x10) | not run this session | mean 2,920.04 ops/sec (5-session aggregate) | 80/15/5 mix, cache on |

## Page-count scaling (2026-12-27, benchpages)

Exact page counts (100/200/300/500) with identical per-page content in
every engine; C forced single-threaded deflate via
`COREPDF_DEFLATE_THREADS=1` for strict parity. Full table:
`BENCH_PAGES_RESULTS.md`. Pages/sec is flat across sizes in all
engines (linear scaling, no cliff). Geomean vs Blood: **C 1.69x**,
V 1.04x. Total page-sweep generation time: C 2.9s, Blood 5.3s,
V 4.7s. Comply outputs pass veraPDF -f 4/-f ua2 (0 failed rules).
