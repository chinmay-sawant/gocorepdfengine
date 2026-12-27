This is the Rust implementation of gocorepdfengine (`rust/`, mirrors `blood/`).
Read `CONTRACT.md` first — module APIs there are the contract for subagents.

Toolchain: cargo/rustc 1.96 (`~/.cargo/bin`). Run inside `rust/`:
- `make` / `cargo build` — debug build (`target/debug/corepdf`)
- `make test` — `cargo test` (not a benchmark)
- `make clippy` — `cargo clippy --all-targets`
- Do NOT run `bench_pdf.py` / `bench_pages.py` / `bench_x10.py` (or root
  `bench-zerodha-rust*` / `bench-rust*`) — benchmarks run only when the
  user explicitly asks. Other engines' benchmarks are not re-run either;
  use the committed `*RESULTS.md` baselines.

Rust rules (see CONTRACT.md): fallible functions return `Result<_, CoreError>`
and propagate with `?`; indexing must be bounds-checked first (Rust panics
on OOB index — a panic on malformed input is a crash defect); no `unsafe`
without a comment justifying it (prefer none); prefer iterators and
checked conversions (`usize::try_from`, `checked_mul` for size math in
parsers) over casts. Dependencies are limited to the scaffold's
(`flate2`, `serde`, `serde_json`) — adding one needs orchestrator approval.
Do not edit files you do not own. Do not tick anything in `rust_plans/`.
Do not commit. The orchestrator integrates, ticks, benchmarks on request, commits.
