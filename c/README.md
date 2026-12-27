# C implementation (`c/`)

C11 port of the `blood/` engine, phase plans in [`../c_plans/`](../c_plans),
API contract in [`CONTRACT.md`](./CONTRACT.md). Layout mirrors `blood/`:
one module per Blood file, headers in `include/`, sources in `src/`,
tests in `tests/`, Python bench harnesses cloned from `blood/`.

```bash
make            # ./corepdf (clang, C11, warnings as errors)
make test       # smoke tests under ASan+UBSan (not a benchmark)
make release    # optimized ./corepdf for bench harnesses
./corepdf minimal                 # (works once engine integration lands)
./corepdf pdf retail out.pdf            # compliant Zerodha-style PDF
./corepdf bench retail 100 cache comply # readiness: prints bench line
```

Benchmarks (cloned from Blood, same CLI/output format, not yet run for C):

```bash
python3 bench_pdf.py --quick      # sweep: ops/sec + bytes/op (single worker)
python3 bench_x10.py              # 80/15/5 mix, 48 workers, 10 runs x 5000
```

Blood baselines for comparison are committed in
[`BENCHMARK_RESULTS.md`](./BENCHMARK_RESULTS.md) (x10 vs Go PRs) and
[`BENCH_PDF_RESULTS.md`](./BENCH_PDF_RESULTS.md) (per-tier sweep). C numbers
are filled in only after an explicit benchmark run; Blood is not re-run.
