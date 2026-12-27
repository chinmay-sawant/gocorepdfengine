This is the C implementation of gocorepdfengine (`c/`, mirrors `blood/`).
Read `CONTRACT.md` first — module APIs there are the contract for subagents.

Build and test (run inside `c/`):
- `make` — debug build of `./corepdf` (clang, `-std=c11 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Werror`)
- `make test` — smoke tests under ASan+UBSan (not a benchmark)
- `make release` — optimized binary for the Python bench harnesses
- Do NOT run `bench_pdf.py` / `bench_x10.py` (or root `bench-zerodha-c*`)
  without the orchestrator/user asking first. Blood benchmarks are not
  re-run for comparison either; use the committed `blood/*RESULTS.md`.

C rules (see CONTRACT.md): library code returns `corepdf_status_t`, never
prints/exits; check every allocation; document ownership per function;
no VLA/`gets`/`strcpy`; internal helpers `static` and snake_case.
Do not edit files you do not own. Do not tick anything in `c_plans/`.
Do not commit. The orchestrator integrates, ticks, benchmarks on request, commits.
