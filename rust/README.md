# Rust implementation (`rust/`)

Rust port of the `blood/` engine, phase plans in [`../rust_plans/`](../rust_plans),
API contract in [`CONTRACT.md`](./CONTRACT.md). Layout mirrors `blood/`:
one module per Blood file in `src/`, inline tests per module, Python bench
harnesses cloned from `blood/`. The Blood performance improvements
(registry reuse, font caches, hash-set tracking, level-1 deflate,
capacity-estimated assembly, one-P-per-page tagging) are baked into the
contract from the start.

```bash
make            # cargo build (target/debug/corepdf)
make test       # cargo test (not a benchmark)
make release    # cargo build --release (target/release/corepdf)
./target/release/corepdf pdf retail out.pdf            # compliant PDF
./target/release/corepdf benchpages 100 5 comply       # page bench line
```

Benchmarks (cloned from Blood, same CLI/output — run only on explicit request):

```bash
python3 bench_pdf.py --quick      # tier sweep: ops/sec + bytes/op
python3 bench_pages.py            # exact 100/200/300/500-page scaling
python3 bench_x10.py              # 80/15/5 mix, 48 workers, 10 runs x 5000
```

Blood baselines for comparison are committed in
[`BENCHMARK_RESULTS.md`](./BENCHMARK_RESULTS.md) and
[`BENCH_PDF_RESULTS.md`](./BENCH_PDF_RESULTS.md) /
[`BENCH_PAGES_RESULTS.md`](./BENCH_PAGES_RESULTS.md). Rust numbers are
filled in only after an explicit benchmark run; other engines are not re-run.
