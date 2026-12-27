# gocorepdfengine — Rust Implementation Phase Plans

Cloned from [`blood_plans`](../blood_plans) as introduced in commit `48199ae`
("Add blood_plans phase checklists, all unchecked") and adapted for the
**Rust implementation**. Every checklist item starts unchecked (`- [ ]`); tick
items off as the Rust engine lands them. Go keeps [`plans/`](../plans), Blood
keeps [`blood_plans/`](../blood_plans), C keeps [`c_plans/`](../c_plans), and
V keeps [`v_plans/`](../v_plans) — this directory is independent.

Source: [baseplan/base-pdf-engine-pdfa4-pdfua2-plan.md](./baseplan/base-pdf-engine-pdfa4-pdfua2-plan.md)

Each phase is a **checklist plan** you can execute independently. Complete phases in order unless noted.

| Phase | File | Goal | Gate |
|-------|------|------|------|
| 1 | [phase-01-core-pdf20-writer.md](./phase-01-core-pdf20-writer.md) | Minimal PDF 2.0 shell | Unit / open in viewer |
| 2 | [phase-02-layout-primitives.md](./phase-02-layout-primitives.md) | Text, tables, multi-page, images | Visual fixtures |
| 3 | [phase-03-font-embedding.md](./phase-03-font-embedding.md) | TTF subset + Type0 embed | Glyph/width tests |
| 4 | [phase-04-pdfa4-compliance.md](./phase-04-pdfa4-compliance.md) | PDF/A-4 archival objects | **veraPDF `-f 4`** |
| 5 | [phase-05-pdfua2-tagging.md](./phase-05-pdfua2-tagging.md) | PDF/UA-2 structure tree | **veraPDF `-f ua2`** |
| 6 | [phase-06-performance-pooling.md](./phase-06-performance-pooling.md) | Speed / memory (buffer + cache reuse) | Bench (after 4+5 green) |
| 7 | [phase-07-optional-product-features.md](./phase-07-optional-product-features.md) | Sign, encrypt, forms | Separate product gates |
| 8 | [phase-08-zerodha-benchmark.md](./phase-08-zerodha-benchmark.md) | Zerodha-style JSON→model→layout bench (cache on/off) | Local engine only |

**Template field contract:** [guides/TEMPLATE_REFERENCE.md](../guides/TEMPLATE_REFERENCE.md) (full `config`/`elements` shape; phase 8 maps domain JSON → layout).

**Default compliant profile (end of phase 5):** PDF 2.0 + PDF/A-4 + PDF/UA-2.

**Out of scope:** HTTP API, frontend, bindings, **gopdfsuit as a dependency**, merge/redact product surface.

## Rust conventions (apply in every phase)

The PDF object/checklist content is identical to `blood_plans`; only the
implementation surface changes. Rust mirrors the Blood layout most closely:
one crate `corepdf`, one `.rs` file per Blood module in `rust/src/`, with the
Blood performance improvements (registry reuse, font caches, hash-set glyph
tracking, level-1 deflate, capacity-estimated assembly) baked in from the start.

| Go / Blood plan wording | Rust equivalent |
|---|---|
| `engine/<pkg>/` packages | `rust/src/<pkg>.rs` modules in crate `corepdf` (same modules as Blood: `doc`, `write`, `page`, `content`, `layout`, `font`, `image`, `color`, `meta`, `pdfa`, `structure`, `extra`, `model`, `render`, `engine`, `bench`, `types`) |
| `go.mod` + `go test` | `rust/Cargo.toml`; tests inline (`#[cfg(test)] mod tests`) run with `cargo test` |
| `ModePDF20` / `ModePDFA4` / `ModePDFUA2` / `ModeEmbedFonts` | `MODE_PDF20` / `MODE_PDFA4` / `MODE_PDFUA2` / `MODE_EMBED_FONTS` consts in `rust/src/types.rs` (mode is `u32` bitflags) |
| CamelCase funcs (`GenerateDocument`) | snake_case Rust fns (`finish_pdf()`), PascalCase structs (`PdfDoc`, `PageSpec`) |
| `bytes.Buffer` pools | `Vec<u8>` builders with capacity estimates; registry caches persist across generations (phase 6) |
| FlateDecode from Go stdlib | `flate2` with `Compression::fast()` (level 1, like Blood) |
| `encoding/json` (phase 8) | `serde` + `serde_json` derive decoding into model structs |
| JPEG/PNG decode (phase 2) | JPEG passthrough; PNG unfilter in `rust/src/image.rs` (flate2 inflate) |

The plan's historical references to the Go `gopdfsuit` sources (§2 of the
baseplan) stay as-is: they are the code being ported, not Rust build inputs.

The Go-specific code-review files cloned under `blood_plans/reviews/` are
**not** cloned here. See [`plans/reviews/`](../plans/reviews) /
[`blood_plans/reviews/`](../blood_plans/reviews) if needed.

## Compliance + Zerodha harness (targets to create for the Rust engine)

The existing `compliance/` scripts (veraPDF, structure-tree check) are
language-agnostic and reused as-is. The `make` targets below are the Rust
equivalents (the Go/Blood/C/V targets of similar names are unchanged):

```bash
make install-verapdf
make test-verify-pdfs
make -C rust test                 # cargo test
make bench-zerodha-rust           # cache ON
make bench-zerodha-rust-uncached  # rebuild model each iter
make bench-zerodha-rust-nocomply
```

See [`../compliance/README.md`](../compliance/README.md) and [`../sampledata/zerodha/README.md`](../sampledata/zerodha/README.md).
