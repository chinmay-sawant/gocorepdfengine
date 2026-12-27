# V implementation contract (all subagents: read this first)

Module `main` in `v/` — one file per Blood module, mirroring `blood/`
layout. This file's signatures are the contract — implement exactly (extra
private helpers in your file are fine; do not change public signatures).

Orchestrator-owned: `v.mod`, `types.v`, `write.v`, `doc.v` (implemented),
`main.v`, `Makefile`, this file. `engine.v` is owned by the engine subagent.
Do not tick anything in `v_plans/`. Do not commit. Do not run benchmarks.

## Error / memory rules (V-specific)

- Fallible functions return `!T`; propagate with `?` (or explicit match).
  Library code never panics on bad input, never calls `exit`, never prints.
  V panics on out-of-bounds indexing — bounds-check BEFORE every index in
  parsers (font/image/json/utf8); a panic on malformed input is a defect.
  Prefer `arr[i] or { return error('...') }` guards and explicit length
  checks with subtraction-form comparisons to avoid overflow.
- Memory: V autofree manages ownership; there is NO manual free. Avoid
  reference cycles (structs pointing at parents) — the design links objects
  by id (u64), never by pointer, keep it that way. Clone arrays/strings
  when storing caller data into long-lived structs (value semantics:
  `arr.clone()`, string assignment copies header — strings are immutable,
  sharing is safe). Watch accidental O(n^2) `.clone()` in hot loops
  (phase 6) — reuse builders.
- `unsafe` blocks are forbidden unless unavoidable (C interop); if used,
  add a comment proving the bounds. Prefer pure-V stdlib: `compress.zlib`
  for Flate, `json2` for JSON, `os` for files, `time` for timestamps.
- Style: `v fmt` clean (run `make fmt` in your file scope before finishing),
  snake_case functions, PascalCase structs, `pub` on exported items,
  `mut` only where mutation is the documented contract.

## Assembler convention (same as Blood CONTRACT.md)

- Every emitter returns dict INNER text: no `<< >>`, no `/Length`.
- `PdfObj` stream objects store RAW bytes; `build_pdf` (doc.v, done)
  zlib-deflates when `compress=true` and adds `/Filter /FlateDecode`.
- `build_pdf` sorts objects by id, writes `%PDF-2.0\n%\x80\x80\x80\x80\n`,
  xref (10-digit offsets), trailer `/Size`, `/Root <catalog_id>`, fixed
  `/ID <c55c...e56>` twice, `startxref`, `%%EOF`. Info omission under
  PDF/A-4 is `finish_pdf`'s job, not the assembler's.

## Sources to read (repo root = gocorepdfengine/)

- Your phase file: `v_plans/phase-0N-*.md`
- Port logic from the matching `blood/*.v` counterpart — i.e. `blood/*.blood`
  (same module names), then Go `engine/` where Blood delegates to it.
- V stdlib: sources in `~/vlang/vlib/` (`compress/zlib`, `json2`, `time`, `os`),
  examples in `~/vlang/examples/`. Run `v doc <module>` if unsure of an API.
- Benchmarks: `bench_pdf.py` / `bench_x10.py` here are clones of Blood's
  (same CLI/output). Blood baselines in `BENCHMARK_RESULTS.md` /
  `BENCH_PDF_RESULTS.md`. Do not run them — explicit user request only.

## Module APIs (implement exactly these signatures)

Signatures mirror Blood's pub functions translated to V idioms (`!T` where
Blood `fails`, `mut x` where Blood `mut x`). Key groupings:

- page+content (phases 1-2): `page_dict/page_dicts/catalog_dict/info_dict`
  in page.v; `ContentBuilder` + `c_*` methods in content.v
- layout (phase 2): BorderStyle/Cell/Row/TableLayout/CellProps/FlowState,
  `styled_cell/parse_props/text_width/wrap_text/new_flow/flow_table/
  flow_text/flow_spacer/add_watermark/add_watermark_embed/finish_flow_pages`
- image+color+pdfa (phases 2/4): `image_from_jpeg/image_from_png/
  image_dict_inner/add_image_obj/image_name/draw_image_ops`;
  `parse_hex/must_hex/srgb_profile/gray_profile/add_srgb_obj/add_gray_obj`;
  `add_output_intent_obj/output_intents_entry/page_colorspace_extra`
- font (phase 3): FontFace/FontRegistry, `font_from_bytes/font_from_path/
  liberation_path/new_registry/register_face/register_standard/track_text/
  ensure_ascii/clear_used/resource_name_for/face_count/gid_for/width1000/
  tounicode_cmap/cidtogidmap_bytes/emit_fonts`
- meta (phase 4): XmpCfg, `xmp_bytes/add_xmp_obj/now_iso8601/uuid_from`
- structure (phase 5): StructElem/StructManager, `new_struct_manager/
  new_elem/alloc_mcid/add_element/build_structure_objects/
  catalog_ua_extra/page_struct_parents`
- extra (phase 7): Bookmark, `add_outline/outline_catalog_extra/add_link_annot`
- model (phase 8): ContractNote tree, `note_from_json/load_note/
  expand_trades/clone_note/money/note_kind`
- render (phase 8): RenderOpts, `build_table/render_note/render_note_reg/
  render_note_simple`
- bench: `tier_file/tier_trade_count/tier_cached_seed/resolve_note_path/
  prepare_note/checksum_bytes/bench_generation` (main.v times the call)
- engine: FinishOpts, `finish_pdf/generate_minimal_pdf/usage_text`

Finish gate per module: your `v/<module>_test.v` passes via `v test .`
(run your tests with `v test .` and `-run-only 'test_<module>*'` glob if
others' tests are transiently red), `v fmt` clean on your files, `v vet`
clean for your file, no stubs left in your module, no panics on malformed
input tests.
