# Rust implementation contract (all subagents: read this first)

Crate `corepdf` in `rust/` — one module file per Blood module, mirroring
`blood/` layout (`src/lib.rs` declares the modules; `src/main.rs` is the CLI).
The scaffold signatures in `src/*.rs` are the contract — implement exactly
(private helpers in your file are fine; do not change pub signatures).

Orchestrator-owned (do not edit): `Cargo.toml`, `src/lib.rs`, `src/types.rs`,
`src/write.rs`, `src/doc.rs` (implemented), `src/main.rs`, `Makefile`, this file.
`src/engine.rs` is owned by the engine subagent. Do not tick anything in
`rust_plans/`. Do not commit. Do not run benchmarks (see AGENTS.md).

## Blood performance improvements — baked in from the start

These were ported into C and V after their first benchmarks; in Rust they
are requirements of the first implementation, not follow-ups:

1. **Registry reuse**: bench drivers create ONE `FontRegistry`, register
   standard fonts once, `clear_used` per iteration; `render_note_reg` is the
   reuse path (like Blood `bench_generation`).
2. **Register-standard reuse guard**: registering an already-registered
   Liberation face returns the existing index without re-parsing the TTF.
3. **Compressed font cache**: per-face zlib-compressed font bytes cached in
   the registry (`compressed`), regenerated never (face bytes immutable).
4. **CIDToGIDMap cache + trim**: cached per face keyed by covered max
   codepoint; generated length is `(need+1)*2` where `need` is the max used
   codepoint (min 127) — never a flat 65536-entry loop.
5. **Hash-set glyph tracking**: `used_sets: Vec<HashSet<u32>>` membership
   check before appending to `used` — no linear scans in `track_text`.
6. **Deflate level 1 everywhere**: `flate2::Compression::fast()` for content
   streams, font files, and ICC profiles (Blood `deflate_zlib_level(.., 1)`).
7. **Capacity-estimated assembly**: `build_pdf` pre-sizes with
   `Vec::with_capacity(estimate)`; builders `reserve` before hot loops.
8. **One `P` StructElem per page** tagging (Blood shortcut, MCID 0), full
   font embedding (not subsetting), `clear_used` resets ONLY usage
   (faces + compressed/cidmap caches persist).

## Error / safety rules

- Fallible functions return `Result<T, CoreError>` (`types.rs`); propagate
  with `?`. Library code never panics on bad input, never prints/exits.
  Rust panics on OOB indexing and arithmetic overflow in debug — bounds-
  and overflow-check BEFORE indexing/multiplying in parsers (font/image/
  json/utf8); a panic on malformed input is a defect. Use
  `checked_mul`/`saturating_*` for size math and `usize::try_from` for
  length conversions from file fields.
- `unsafe` is forbidden unless unavoidable, with a justifying comment
  (the C port needed one SHARED-cache block; Rust has `OnceLock` — prefer
  safe code; expect zero `unsafe`).
- Dependencies: only the scaffold's (`flate2`, `serde`, `serde_json`).
  PNG/JPEG parsing is hand-rolled like Blood (inflate via `flate2`).
- Style: `cargo fmt` clean on your files, `cargo clippy` clean on your
  module, snake_case fns, PascalCase structs, `pub` fields per scaffold.

## Assembler convention (same as Blood CONTRACT.md)

- Every emitter returns dict INNER text: no `<< >>`, no `/Length`.
- `PdfObj` stream objects store RAW bytes; `build_pdf` (doc.rs, done)
  zlib-deflates at level 1 when `compress=true` and adds
  `/Filter /FlateDecode`; it always emits `/Length`.
- `build_pdf` sorts objects by id, writes `%PDF-2.0\n%\x80\x80\x80\x80\n`,
  xref (10-digit offsets), trailer `/Size`, `/Root <catalog_id>`, fixed
  `/ID <c55c...e56>` twice, `startxref`, `%%EOF`. Info omission under
  PDF/A-4 is `finish_pdf`'s job, not the assembler's.

## Sources to read (repo root = gocorepdfengine/)

- Your phase file: `rust_plans/phase-0N-*.md`
- Port logic from the matching `blood/*.blood` module (same names), then
  `c/src/*.c` or `v/*.v` where their verified behavior differs from Blood
  (e.g. C model's splitmix expansion sequence and golden seed-42 values in
  `c/tests/test_model.c` — Rust expand_trades should match those values).
- Benchmarks: `bench_pdf.py` / `bench_pages.py` / `bench_x10.py` here are
  clones of Blood's (same CLI/output). Blood baselines in
  `BENCHMARK_RESULTS.md` / `BENCH_PDF_RESULTS.md` / `BENCH_PAGES_RESULTS.md`.
  Do not run them — explicit user request only.

## Module APIs (implement exactly the scaffold signatures)

Signatures mirror Blood translated to Rust idioms (`Result` where Blood
`fails`, `&mut` where Blood `mut`). Tests live in your module file under
`#[cfg(test)]`. Key groupings:

- page+content (phases 1-2): `page_dict` family in page.rs;
  `ContentBuilder` + `c_*` methods in content.rs (methods renamed for
  snake_case: `c_close_stroke`, `c_stroke`, `c_rg_stroke`, `c_q_save`, `c_q_restore`)
- layout (phase 2): BorderStyle/Cell/Row/TableLayout/CellProps/FlowState,
  `styled_cell/parse_props/text_width/wrap_text/new_flow/flow_table/
  flow_text/flow_spacer/add_watermark/add_watermark_embed/finish_flow_pages`
- image+color+pdfa (phases 2/4): `image_from_jpeg/image_from_png/
  image_dict_inner/add_image_obj/image_name/draw_image_ops` (PNG inflate
  capped at 512 MiB expected size before decoding);
  `parse_hex/must_hex/srgb_profile/gray_profile` (profiles cached via
  `OnceLock`)`/add_srgb_obj/add_gray_obj`;
  `add_output_intent_obj/output_intents_entry/page_colorspace_extra`
- font (phase 3): FontFace/FontRegistry + methods and free fns listed in
  font.rs scaffold, with improvements 1-6 above
- meta (phase 4): XmpCfg<'a>, `xmp_bytes/add_xmp_obj/now_iso8601/uuid_from`
  (now_iso8601 from SystemTime via civil-from-days, no chrono dep)
- structure (phase 5): StructElem/StructManager, `new_struct_manager/
  new_elem/alloc_mcid/add_element/build_structure_objects/
  catalog_ua_extra/page_struct_parents`
- extra (phase 7): Bookmark, `add_outline/outline_catalog_extra/add_link_annot`
- model (phase 8): ContractNote tree (serde Deserialize, `#[serde(default)]`
  fields), `note_from_json/load_note/expand_trades/clone_note/money/note_kind`
- render (phase 8): RenderOpts, `build_table/render_note/render_note_reg/render_note_simple`
- bench: tier helpers (done), `resolve_note_path/prepare_note/
  bench_generation/generate_pages_pdf/bench_pages_generation`
  (main.rs times the loops; benchpages mirrors bench_generation cache semantics)
- engine: FinishOpts, `finish_pdf/generate_minimal_pdf/usage_text`
  (usage_text must stay byte-identical)

Finish gate per module: your inline tests pass via `cargo test <module>`
(or `cargo test` filtered), `cargo fmt` clean on your files, `cargo clippy`
clean on your module, no stubs/panics left in your module, malformed-input
tests return errors instead of panicking.
