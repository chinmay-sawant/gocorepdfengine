# Blood vs Go benchmark results (2026-12-26)

Blood numbers: `blood run --release -- bench <tier> <iters> cache|nocache comply|nocomply`
in `blood/`, sequential (1 worker), Clang 18.1.8 local LLVM.

```text
bench all 20 cache comply
  retail  272.07 ops/sec   (73.5 ms / 20)
  active  217.65 ops/sec   (91.9 ms / 20)
  hft      13.94 ops/sec   (1435 ms / 20)

bench all 20 cache nocomply
  retail 3234.53 ops/sec   (6.2 ms / 20)
  active  895.19 ops/sec   (22.3 ms / 20)
  hft      15.44 ops/sec   (1295 ms / 20)

nocache comply: retail 273.06 ops/sec (50 iters), active 203.26 ops/sec (50 iters)
```

Mixed 80/15/5 weighted equivalent: compliant about 138 ops/sec, non-compliant about 274 ops/sec.

Go baseline: `BENCH_ITERATIONS=200 BENCH_WORKERS=1 go run .` in `sampledata/zerodha`:

```text
compliant:   100.91 ops/sec (cache on, 1 worker)
non-compliant: 395.29 ops/sec (cache on, 1 worker)
```

Same-machine sequential comparison: Blood compliant mixed throughput is higher
(about 138 vs 101 ops/sec), Blood non-compliant is lower (about 274 vs 395 ops/sec).
Blood loads and embeds full Liberation fonts on every compliant generation
(about 100 KB per PDF), where Go subsets fonts. Blood HFT output is 616 KB across
27 pages, where Go HFT is 3,029 KB, because Blood tagging uses one `P` element
per page while Go builds per-cell structure elements.

Compliance (veraPDF 1.30.2, local): Blood minimal, retail, active, and HFT
dual-mode PDFs all pass flavour `4` and flavour `ua2` with 0 failed rules.
`compliance/structure_tree_check.py` passes on the same PDFs.

## x10 comparison vs Go branches (2026-12-26, this machine)

Go numbers: PR #5 `base/b4-codehound`, PR #6 `base/b4-codehound-allints`,
PR #4 `chore/after-codehound` (Zerodha x10 harness, 5,000 iterations, 48 workers,
compliant, cache on), from `baselines/zerodha_bench_x10_stats_latest.txt`
and the PR #4 summary. Blood numbers: `bench_x10.py`, same shape, 5,000
mixed ops (4,000 retail, 750 active, 250 HFT) split across 48 parallel
worker processes, 10 runs, compliant, cache on.

Why Blood was slow at first: the first Blood pass ran 1 sequential worker
against Go's 48, and the compliant path re-parsed two TTF fonts and
re-deflated both full font files on every document. Fixes, in order of
impact: (1) bench driver now runs 48 parallel workers like the Go
harness; (2) `render_note_reg` reuses one parsed `FontRegistry` across
bench iterations (`clear_used` resets tracking per document, parsed
faces stay); (3) compressed font bytes and CIDToGIDMap bytes are cached
in the registry (`compressed`, `cidmaps` fields); (4) stream deflate
uses level 1 (`deflate_zlib_level`), which grows output a few percent
(HFT 616 KB to 721 KB) for a large speed gain. Parallel mean went from
1,004 ops/sec before the fixes to 2,624 ops/sec after (2.61x).
Single-worker mixed throughput went from about 149 ops/sec to about
355 ops/sec (retail about 2,700, active about 1,014, HFT about 21.1
ops/sec per tier).

| Metric | PR #5 baseline | PR #6 lints only | PR #4 after CodeHound | Blood x10 (48 workers) |
|---|---:|---:|---:|---:|
| Mean throughput (ops/sec) | 1140.59 | 1171.68 | 2349.29 | 2623.99 |
| Median throughput (ops/sec) | 1157.70 | 1174.06 | 2359.69 | 2630.17 |
| Best throughput (ops/sec) | 1198.73 | 1206.68 | 2530.34 | 2673.58 |
| Worst throughput (ops/sec) | 1032.68 | 1137.15 | 2197.11 | 2514.09 |
| Mean avg latency (ms) | 41.522 | 40.373 | 19.851 | 18.298 |
| Peak memory (MB) | 429.45 | 435.99 | 510.04 | 22.1 RSS/worker |
| Stddev throughput (ops/sec) | 50.35 | 25.56 | 114.54 | 42.11 |

Blood mean throughput is 2.30x the PR #5 baseline and 1.12x PR #4 after
CodeHound, at the same 48 workers. Mean latency is 2.27x lower than
baseline and 1.08x lower than after CodeHound. Peak memory is not the
same metric (Go harness peak allocated heap across 48 goroutines vs
Blood per-process peak RSS), so do not compare those two columns
directly.

Caveats: Blood does less tagging work per document (one `P` element per
page instead of per-cell structure elements; HFT output 721 KB vs Go
3,029 KB after the deflate change) and more font work (full font embed
instead of subsetting). Blood workers are separate processes, Go
workers are goroutines in one process. All Blood PDFs still pass
veraPDF flavours `4` and `ua2` after these changes. Reproduce with
`make bench-blood`.

## Further Blood fixes and repeat sessions (2026-12-26, later)

Two more algorithmic fixes landed after the table above:
`cidtogidmap_bytes` now stops at the highest used codepoint instead of
looping all 65,536 codepoints with a hash lookup each
(`cidtogidmap_bytes(face, max_cp)`, cache keyed by coverage), and glyph
tracking in `track_text`/`ensure_ascii` uses a per-face hash `Set`
instead of a linear `Vec.contains` scan per character. On the bench
path these are within run-to-run noise, because the CIDToGIDMap was
already cached across iterations. Their benefit is the per-document
library path (`render_note`), where the 65,536-lookup loop ran per
face per document. A deflate level 0 experiment on HFT gained only
about 4% and grew output to 4.3 MB, so level 1 stays.

Repeat 48-worker x10 sessions after those fixes, back to back on a
heat-soaked VM, degraded within each session: mean 1,969.13 ops/sec
(stddev 318.52, latency 24.988 ms, runs fell from 2,484 to about 1,700)
and mean 1,979.83 ops/sec (stddev 247.30, latency 24.603 ms). Against
PR #5 baseline that is 1.73x, and against PR #4 after CodeHound 0.84x.
Read the Blood x10 mean as a range across machine states: 1,969 to
2,624 ops/sec (1.73x to 2.30x baseline, 0.84x to 1.12x after
CodeHound). Cool-machine runs sit at the top of the range.

veraPDF revalidation after all changes above: minimal, retail, active,
and HFT compliant PDFs all pass flavours `4` and `ua2` with 0 failed
rules, and `compliance/structure_tree_check.py` passes on all four.

## Rerun after cooldown (same binary, same harness)

Mean throughput 2,869.61 ops/sec, median 2,922.60, best 3,117.16,
worst 2,520.47, stddev 167.66, mean avg latency 16.787 ms, peak RSS
23.2 MB per worker process. That is 2.52x the PR #5 baseline mean and
1.22x the PR #4 after-CodeHound mean, with latency 2.47x lower than
baseline and 1.18x lower than after CodeHound. Same code as the two
degraded sessions above: the difference is machine thermal state.

## Five-session aggregate (50 runs)

Five back-to-back external x10 sessions (48 workers, 5,000 ops/run),
session means: 3,092.07, 2,985.69, 2,851.63, 2,855.88, 2,814.94
ops/sec. Across all 50 runs: high 3,236.91 ops/sec, low 2,630.91
ops/sec, median 2,888.65 ops/sec, mean 2,920.04 ops/sec, stddev
127.31 ops/sec. The median is 2.53x the PR #5 baseline mean and 1.23x
the PR #4 after-CodeHound mean. Session means drift down about 9%
from first to last consecutive session under sustained load.

## Page-count scaling (2026-12-27, benchpages)

Added `benchpages`/`pdfpages` modes (exact 100/200/300/500-page PDFs,
identical per-page content across engines; see `bench_pages.py` in
`blood/`, `c/`, `v/`). Results in `BENCH_PAGES_RESULTS.md`: Blood
scales linearly (~25-27k pages/sec comply, ~66-70k nocomply, flat
across sizes). Same-session comparison: C 1.69x Blood (geomean,
single-threaded deflate enforced), V 1.04x Blood. Total page-sweep
generation time: Blood 5.3s, V 4.7s, C 2.9s. Comply outputs in all
three engines pass veraPDF -f 4/-f ua2 (0 failed rules).
