# gocorepdfengine — C Implementation Phase Plans

Cloned from [`blood_plans`](../blood_plans) as introduced in commit `48199ae`
("Add blood_plans phase checklists, all unchecked") and adapted for the
**C implementation**. Every checklist item starts unchecked (`- [ ]`); tick
items off as the C engine lands them. The Go engine keeps using
[`plans/`](../plans) and the Blood engine keeps using
[`blood_plans/`](../blood_plans) — this directory is independent of both.

Source: [baseplan/base-pdf-engine-pdfa4-pdfua2-plan.md](./baseplan/base-pdf-engine-pdfa4-pdfua2-plan.md)

Each phase is a **checklist plan** you can execute independently. Complete phases in order unless noted.

| Phase | File | Goal | Gate |
|-------|------|------|------|
| 1 | [phase-01-core-pdf20-writer.md](./phase-01-core-pdf20-writer.md) | Minimal PDF 2.0 shell | Unit / open in viewer |
| 2 | [phase-02-layout-primitives.md](./phase-02-layout-primitives.md) | Text, tables, multi-page, images | Visual fixtures |
| 3 | [phase-03-font-embedding.md](./phase-03-font-embedding.md) | TTF subset + Type0 embed | Glyph/width tests |
| 4 | [phase-04-pdfa4-compliance.md](./phase-04-pdfa4-compliance.md) | PDF/A-4 archival objects | **veraPDF `-f 4`** |
| 5 | [phase-05-pdfua2-tagging.md](./phase-05-pdfua2-tagging.md) | PDF/UA-2 structure tree | **veraPDF `-f ua2`** |
| 6 | [phase-06-performance-pooling.md](./phase-06-performance-pooling.md) | Speed / memory (buffer + arena reuse) | Bench (after 4+5 green) |
| 7 | [phase-07-optional-product-features.md](./phase-07-optional-product-features.md) | Sign, encrypt, forms | Separate product gates |
| 8 | [phase-08-zerodha-benchmark.md](./phase-08-zerodha-benchmark.md) | Zerodha-style JSON→model→layout bench (cache on/off) | Local engine only |

**Template field contract:** [guides/TEMPLATE_REFERENCE.md](../guides/TEMPLATE_REFERENCE.md) (full `config`/`elements` shape; phase 8 maps domain JSON → layout).

**Default compliant profile (end of phase 5):** PDF 2.0 + PDF/A-4 + PDF/UA-2.

**Out of scope:** HTTP API, frontend, bindings, **gopdfsuit as a dependency**, merge/redact product surface.

## C conventions (apply in every phase)

The PDF object/checklist content is identical to `blood_plans`; only the
implementation surface changes:

| Go / Blood plan wording | C equivalent |
|---|---|
| `engine/<pkg>/` packages | `c/include/<pkg>.h` + `c/src/<pkg>.c` (one module per engine package: `doc`, `write`, `page`, `content`, `layout`, `font`, `image`, `color`, `meta`, `pdfa`, `structure`, `model`, `render`, `engine`) |
| `go.mod` + `go test` | `Makefile` (or `CMakeLists.txt`); plain-assert tests in `c/tests/test_<module>.c`, run with `make test-c` |
| `ModePDF20` / `ModePDFA4` / `ModePDFUA2` / `ModeEmbedFonts` | `MODE_PDF20` / `MODE_PDFA4` / `MODE_PDFUA2` / `MODE_EMBED_FONTS` bitflags in `c/include/engine.h` |
| CamelCase funcs (`GenerateSubsets`, `generateDocument`…) | snake_case (`generate_subsets()`, `generate_document()` in `c/src/engine.c`) |
| `bytes.Buffer` pools, `allocs/op` | Reusable growable byte buffers (`buf_t`, `c/src/buf.c`) + arena allocator; track mallocs/op and peak allocated bytes (phase 6) |
| FlateDecode from Go stdlib | zlib (`-lz`) |
| `encoding/json` (phase 8) | A small bundled JSON parser or cJSON; no Go module involved |
| JPEG/PNG decode (phase 2) | libjpeg/libpng, or pass through JPEG DCTDecode / decode PNG with zlib inflate |

The plan's historical references to the Go `gopdfsuit` sources (§2 of the
baseplan) stay as-is: they are the code being ported, not C build inputs.

The Go-specific code-review files cloned under `blood_plans/reviews/` are
**not** cloned here — they audit Go code. See
[`plans/reviews/`](../plans/reviews) / [`blood_plans/reviews/`](../blood_plans/reviews)
if needed.

## Compliance + Zerodha harness (targets to create for the C engine)

The existing `compliance/` scripts (veraPDF, structure-tree check) are
language-agnostic and reused as-is. The `make` targets below are the C
equivalents to add as phases land (the Go/Blood targets of the same names
without the `-c` suffix are unchanged):

```bash
make install-verapdf
make test-verify-pdfs
make test-c                       # C unit tests (c/tests/test_*.c)
make bench-zerodha-c              # cache ON
make bench-zerodha-c-uncached     # rebuild model each iter
make bench-zerodha-c-nocomply
```

See [`../compliance/README.md`](../compliance/README.md) and [`../sampledata/zerodha/README.md`](../sampledata/zerodha/README.md).
