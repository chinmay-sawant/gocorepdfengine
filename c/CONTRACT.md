# C implementation contract (all subagents: read this first)

Package layout mirrors `blood/` (one module per Blood file). Headers in
`include/`, sources in `src/`, tests in `tests/`. The header signatures are
the contract — implement exactly (extra `static` helpers in your `.c` are
fine; do not change public signatures without telling the orchestrator).

Orchestrator-owned (do not edit): `include/status.h`, `include/types.h`,
`include/buf.h`, `include/engine.h`, `src/main.c`, `src/engine.c`,
`src/buf.c`, `src/types.c`, `Makefile`, this file. `src/doc.c`/`src/write.c`
are implemented (phase 1 core) — extend carefully, tests must stay green.
Do not tick anything in `c_plans/`. Do not commit. Do not run benchmarks.

## Error / ownership rules

- Fallible library functions return `corepdf_status_t` (`status.h`); output
  goes through caller-provided out-params / buffers. Library code never
  prints, calls `exit`/`abort`, or uses globals.
- Every `malloc/calloc/realloc/strdup` is checked; on `COREPDF_ERR_NOMEM`
  free partial work and leave out-params untouched where practical.
- Ownership is documented per function in the headers: `buf` appends copy
  bytes; `doc_add_*` copy dict/stream; specs/notes/cells own their strings
  and arrays (free with the matching `*_free`); registries own faces and
  caches. Borrowed `const char *` parameters must outlive the call only.
- Sizes are `size_t`; ids/counts are `uint64_t` (print with `%llu` casts).
  No implicit conversions: build is `-Wconversion -Wsign-conversion -Werror`.

## Assembler convention (same as Blood CONTRACT.md)

- Every emitter produces dict INNER text: no `<< >>`, no `/Length`.
- Stream objects store RAW bytes; `corepdf_doc_build_pdf` zlib-deflates
  (`compress2`, level 1) when `compress=true` and adds
  `/Filter /FlateDecode`; it always emits `/Length`.
- `build_pdf` writes objects sorted by id, `%PDF-2.0\n%\x80\x80\x80\x80\n`,
  xref with 10-digit offsets, trailer `/Size`, `/Root <catalog_id>`,
  fixed `/ID <c55c...e56>` twice, `startxref`, `%%EOF`. Info omission
  under MODE_PDFA4 is `finish_pdf`'s job, not the assembler's.

## C best practices enforced here

C11 (`-std=c11 -D_POSIX_C_SOURCE=200809L`), `-Wall -Wextra -Wpedantic
-Wshadow -Wconversion -Wsign-conversion -Werror`; self-contained headers
with include guards; `const` correctness; `static` for file-local helpers;
snake_case functions, `corepdf_` prefix on public symbols, `_t` on types;
no VLAs, no `gets/strcpy/strcat/sprintf`; `snprintf` bounds checked;
integer overflow checked before size computations; zlib `-lz` for
FlateEncode; tests are plain `assert` in `tests/test_<module>.c` and run
under ASan+UBSan via `make test`. Release bench builds use `make release`
(`-O3 -DNDEBUG`, no sanitizers) — never benchmark a sanitizer build.

## Sources to read (repo root = gocorepdfengine/)

- Your phase file: `c_plans/phase-0N-*.md` (exceptions: module APIs below
  override Go package wording where they differ)
- Port logic from the matching `blood/*.blood` module (same module names),
  then the Go source under `engine/` where Blood delegates to it.
- Benchmarks: `bench_pdf.py` / `bench_x10.py` in this directory are clones
  of the Blood harnesses (same CLI/output). Blood baselines live in
  `BENCHMARK_RESULTS.md` / `BENCH_PDF_RESULTS.md` here and originally in
  `blood/`. Do not run them; the orchestrator runs C benchmarks only when
  the user asks, then compares against those baselines.

## Module APIs (implement exactly the header signatures)

Headers are normative; key groupings, mirroring Blood subagent slices:

- S1 doc+write+page+content (phases 1-2): `doc.h`, `write.h`, `page.h`, `content.h`
- S2 layout (phase 2): `layout.h`
- S3 image+color (phases 2/4): `image.h`, `color.h`, `pdfa.h`
- S4 font (phase 3): `font.h`
- S5 meta (phase 4): `meta.h`
- S6 structure (phase 5): `structure.h`
- S7 extra features (phase 7): `extra.h`
- S8 model JSON (phase 8): `model.h` (small JSON parser needed in C)
- S9 render (phase 8): `render.h`
- S10 bench driver: `bench.h` + timing in `bench.c` (`clock_gettime`)
- Integration (orchestrator): `engine.c` `finish_pdf`, `main.c` dispatch

Finish gate per module: your `tests/test_<module>.c` passes under
`make test`, `make` is warning-free, and no stubs remain in your module.
