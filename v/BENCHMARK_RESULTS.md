# V vs Blood vs Go benchmark results

Status: V PDF-sweep numbers measured 2026-12-27, second run after porting
the Blood performance improvements into V (16-subagent pass; first run
was after the ContentBuilder/deflate-level fixes, at 0.38x–0.83x Blood).
Single worker, cache on, release build, idle machine; Blood re-run in
the same session — see `blood/BENCH_PDF_RESULTS.md`. The x10 harness
was not run.

## Blood baseline (committed in `blood/BENCHMARK_RESULTS.md`, 2026-12-26)

- Mixed 80/15/5 weighted equivalent: compliant about 138 ops/sec, non-compliant about 274 ops/sec.
- | Mean throughput (ops/sec) | 1140.59 | 1171.68 | 2349.29 | 2623.99 |
- Mean throughput 2,869.61 ops/sec, median 2,922.60, best 3,117.16,
- ## Five-session aggregate (50 runs)

Full Blood x10 comparison table (vs Go PR #5/#6/#4), methodology and
caveats: see `../blood/BENCHMARK_RESULTS.md`. Five-session Blood x10
aggregate mean: 2,920.04 ops/sec (48 workers, 5,000 mixed ops/run).

## V PDF sweep vs Blood (2026-12-27, same machine, single worker, cache on)

Ops/sec at the largest sweep cell (1000 iters retail/active, 300 iters HFT).
Full tables: `BENCH_PDF_RESULTS.md` here and `../blood/BENCH_PDF_RESULTS.md`.

| Tier | Mode | V ops/sec | Blood ops/sec | V/Blood | V bytes/op | Blood bytes/op |
|---|---|---:|---:|---:|---:|---:|
| retail | comply | 2455.21 | 3637.82 | 0.67 | 199423 | 197455 |
| retail | nocomply | 5770.64 | 5804.89 | 0.99 | 3576 | 3421 |
| active | comply | 1133.85 | 1098.38 | 1.03 | 206903 | 203947 |
| active | nocomply | 1786.54 | 1481.45 | 1.21 | 10643 | 10233 |
| hft | comply | 32.79 | 21.55 | 1.52 | 784676 | 718033 |
| hft | nocomply | 34.53 | 24.70 | 1.40 | 533465 | 489856 |

After porting the Blood performance improvements (register-standard
reuse guard, font deflate level 1, zero-allocation content emission,
bulk-append doc assembly, cached ICC profiles, single-pass XMP/JSON),
V now matches or beats Blood on every cell except retail-comply
(0.67x in this rerun, where pure-V font compression still costs).
A later profiling pass added parallel stream deflate to C only
(byte-identical output), lifting C HFT to 43.1/44.7 ops/sec
(2.00x/1.81x Blood) — C now leads every cell in this session; see
`../c/BENCHMARK_RESULTS.md`. V's earlier HFT lead was real but
narrow: with 2,000 trades the fixed per-document costs vanish and
V's zero-allocation per-row emission beat C's per-cell allocations;
C's parallel deflate (its ~58%-of-HFT cost) removed that edge.

Optimization found by this benchmark run: the first V sweep measured
active comply at ~42 ops/sec and HFT comply at ~0.4 ops/sec. Root causes
in the V port (not the language): (1) `ContentBuilder.buf` was a string
appended with `+=` per operator, recopying the whole page each time —
quadratic in document size; changed to a `[]u8` append buffer. (2) V's
stdlib deflate is pure V at default level 6; switched stream compression
to level 1 like Blood. Post-fix active comply rose ~15x to the numbers
above. Remaining gap vs Blood is mostly compliant-path work (font emit +
pure-V deflate) — V nocomply is within ~20-35% of Blood on active/HFT.

Single session on an idle machine; treat as a range, not a precise
constant (Blood's own x10 sessions varied ~2x with thermal state).

| Harness | V result | Blood baseline | Notes |
|---|---|---|---|
| bench_pdf.py sweep (single worker) | measured above | measured same session | retail/active/hft, comply + nocomply |
| bench_x10.py (48 workers x10) | not run this session | mean 2,920.04 ops/sec (5-session aggregate) | 80/15/5 mix, cache on |

## Page-count scaling (2026-12-27, benchpages)

Exact page counts (100/200/300/500) with identical per-page content in
every engine, single-threaded everywhere (C deflate threads forced
to 1 via env). Full table: `BENCH_PAGES_RESULTS.md`. Pages/sec is
flat across sizes (comply ~31-34k, nocomply ~57-60k). Geomean vs
Blood: V 1.04x (comply 1.23-1.29x, nocomply 0.84-0.99x); C 1.69x.
Total page-sweep generation time: V 4.7s, Blood 5.3s, C 2.9s.
Comply outputs pass veraPDF -f 4/-f ua2 (0 failed rules).
