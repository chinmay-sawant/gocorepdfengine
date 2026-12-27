# V implementation (`v/`)

V port of the `blood/` engine, phase plans in [`../v_plans/`](../v_plans),
API contract in [`CONTRACT.md`](./CONTRACT.md). Layout mirrors `blood/`:
one module `main`, one `.v` file per Blood module, tests beside sources
(`<module>_test.v`), Python bench harnesses cloned from `blood/`.

Toolchain: V 0.5.3 from source at `~/vlang` (`~/.local/bin/v`).

```bash
make            # ./corepdf
make test       # v test . (not a benchmark)
make release    # optimized ./corepdf for bench harnesses
./corepdf minimal
./corepdf pdf retail out.pdf            # compliant Zerodha-style PDF
./corepdf bench retail 100 cache comply # bench line (harness format)
```

Benchmarks (cloned from Blood, same CLI/output — run only on explicit request):

```bash
python3 bench_pdf.py --quick      # sweep: ops/sec + bytes/op (single worker)
python3 bench_x10.py              # 80/15/5 mix, 48 workers, 10 runs x 5000
```

Blood baselines for comparison are committed in
[`BENCHMARK_RESULTS.md`](./BENCHMARK_RESULTS.md) and
[`BENCH_PDF_RESULTS.md`](./BENCH_PDF_RESULTS.md). V numbers are filled in
only after an explicit benchmark run; Blood is not re-run.
