This is the V implementation of gocorepdfengine (`v/`, mirrors `blood/`).
Read `CONTRACT.md` first — module APIs there are the contract for subagents.

Toolchain: V 0.5.3 built from source at `~/vlang` (`~/.local/bin/v` symlink).
Run inside `v/`:
- `make` — build `./corepdf`
- `make test` — `v test .` (all module tests; NOT a benchmark)
- `make fmt` — `v fmt -w .` (run before finishing your module)
- `make vet` — `v vet .`
- Do NOT run `bench_pdf.py` / `bench_x10.py` (or root `bench-zerodha-v*` /
  `bench-v*`) — benchmarks are only run when the user explicitly asks.
  Blood benchmarks are not re-run either; use committed `blood/*RESULTS.md`.

V rules (see CONTRACT.md): fallible functions return `!T` and propagate with
`?`; malformed input must return an error, never panic (bounds-check before
indexing — V panics on OOB index, which counts as a crash defect); no
`unsafe` blocks without a comment justifying them (prefer none); rely on
autofree, avoid reference cycles (link by object id, not pointers).
Do not edit files you do not own. Do not tick anything in `v_plans/`.
Do not commit. The orchestrator integrates, ticks, benchmarks on request, commits.
