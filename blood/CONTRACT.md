# Blood implementation contract (all subagents: read this first)

Package `corepdf` in `blood/`. One namespace `corepdf` for every file.
`types.blood` (orchestrator-owned) already defines: `MODE_PDF20=1`,
`MODE_PDFA4=2`, `MODE_PDFUA2=4`, `MODE_EMBED_FONTS=8`, `ALIGN_LEFT/CENTER/RIGHT`,
`RGB{r,g,b}`, `Point{x,y}`, `Rect{x,y,w,h}`, `PdfObj{id,dict,stream,is_stream,compress}`,
`PdfDoc{mode,next_id,catalog_id,pages_id,objects}`, `FontRes{name,obj}`,
`ImageRes{name,obj}`, `PageSpec{w,h,content,fonts,images,annots,struct_parents(i64,-1=none),tabs_s,colorspace_extra}`,
`new_page_spec(w,h)`, `font_res_clone`, `font_res_vec_clone`.
`engine.blood` (orchestrator-owned) will provide after integration:
`FinishOpts{mode,title,author,lang}`, `finish_pdf(mut d, opts, pages, catalog_extra) -> Vec<u8>`,
`generate_minimal_pdf(text, mode, size, mut reg) -> Vec<u8> fails { std.Malformed }`.
Do not edit files you do not own. Do not tick anything in `blood_plans/`.
Do not commit. The orchestrator integrates, ticks, benchmarks, commits.

## Assembler convention (critical)

- Every emitter returns dict INNER text: no `<< >>`, no `/Length`.
- `PdfObj` stream objects: assembler emits `<< dict /Length n [ /Filter /FlateDecode if compress] >>\nstream\n<bytes>\nendstream`.
  When `compress=true` the stored `stream` bytes are RAW; the assembler zlib-deflates them.
  So emitters never add `/Filter` or `/Length` themselves.
- Non-stream objects: `<< dict >>`.
- `build_pdf` sorts objects by id, writes `%PDF-2.0\n%\x80\x80\x80\x80\n`,
  xref (10-digit offsets), trailer `/Size`, `/Root <catalog_id>`, `/ID` fixed
  `<c55c5898dcdbf0678c0f2f7a7a525a62e5912e82c8aec6f1f520e05baed0ed56>` twice (sha256("gocorepdfengine") first 16 bytes, lowercase hex),
  `startxref`, `%%EOF`. Info object is added by `finish_pdf`, not `build_pdf`.

## Blood rules learned the hard way (0.0.23)

- Env for every command: `export PATH="$HOME/.blood/bin:$HOME/.local/opt/llvm-18.1.8/bin:$PATH" BLOOD_CC="$HOME/.local/opt/llvm-18.1.8/bin/clang"`, workdir `blood/`.
- NO `let mut` (locals are mutable). NO trailing `;`. One statement per line. `//` comments only.
- `pub` on every exported fn/struct/field. `priv` for helpers.
- Params borrow by default. Mutating param: `mut x: T` in signature; free-function call sites write `f(mut x)`;
  dot calls `x.push(...)` are automatic. Moving an owned value into a vec/struct: `move x`.
  Storing a borrowed `str` into a struct/map/vec: `.clone()` it.
- Annotate float literals: binding `let x: f64 = 595.28`, interpolation `${595.28f64}` or interpolate a typed variable.
- `v[i]` traps out of range, fine in range. `.get(i)?` fails { NotFound }; `.get_cloned(i)` -> Option.
- String building: `let s = "...".clone()` then `s.push(t)`; or interpolation `"${a} ${b}"`. Never `+` on str.
- Numbers: interpolation `${x}` on f64 prints e.g. `100.0`, `3.3333333333333335`. For PDF output use `fmt_num` (doc.blood).
- Bytes: `std.bytes.Bytes.new()`, `.push_byte(u8)`, `.push_str(str)`, `.push_bytes([u8])`, `.push_u32_be(u32)`,
  `.push_u16_be(u16)`, `.push_i32_be(i32)`, `.push_u64(u64)`, `.len()`; finish with `std.bytes.Bytes.into_vec(move b)`.
  `std.bytes.of_str(s) -> Vec<u8>`. Byte reads on Vec<u8>: `v[i].to_u64()` etc. Big-endian read: `(v[i].to_u64() << 8) | v[i+1].to_u64()`.
  u8 arithmetic wraps? Use u64 math then `.to_u8()`.
- Deflate: `std.compress.deflate.deflate_zlib(bytes.view_of()) -> Vec<u8>` (no fails).
  Inflate zlib: `std.compress.deflate.inflate_zlib(bytes, Options) -> Vec<u8> fails { Error }` — check `blood map --sig 'std.compress.deflate.Options*'` in project, or `Options.default()` if exists.
- JSON derive works: `@derive(std.Json) pub struct X { pub field: str }`, `std.json.decode(txt)?` fails { std.json.Bad }.
- `std.time.Timestamp.now()` does NOT exist. Use `std.sys.Clock.wall()` (needs { std.sys.Clock }) + `std.time.format_rfc3339(t)`.
- File IO needs effects: `fn f(...) needs { std.sys.Fs } fails { std.sys.IoError }`, body inside
  `provide { std.sys.Host } { ... }` only in `main`. Library fns just declare `needs`; caller provides.
  `std.sys.Fs.read(path) -> Vec<u8>`, `read_text`, `write(path, bytes)`, `exists(path)`.
- Char handling: `for c in s.chars()` yields codepoints (u32-ish Char, no Show impl, do not dbg it directly; `c.to_u64()` works via conversion? use `std.text` helpers / arithmetic on u64(c)).
  `s.byte(i) -> u8`, `s.len()`, `s.chars()`.
- Errors: `fail .BadInput` style is for typed errors; library fns prefer `fails { std.Malformed }` and `fail std.Malformed`?? Use the pattern: declare `fails { std.Malformed }` and on bad input return early via `std.Malformed` propagation from helpers you call, or define behavior by panicking-free defaults where contract says. To fail explicitly, check `blood guide effects`.
- Tests: inline `test "name" { assert ... }` in your own file. Run `blood test <yourfile>.blood` first,
  then full `blood test` near the end. If your test is refused because a sibling file (another subagent's) is
  missing/broken, note it in your report; do not edit their file. Finish gate for you: your tests pass.
- `blood test` exits 2 on zero matches. Names: no stutter (module file `font.blood` -> `font_from_bytes`, not `font.font_from_bytes`).

## Sources to read (repo root = gocorepdfengine/)

- Your phase file: `blood_plans/phase-0N-*.md`
- Matching Go source (port logic, not syntax): see your task prompt.
- Blood API: `~/.blood/toolchains/v0.0.23/share/skill/SKILL.md`, references there, `blood guide <topic>` inside `blood/`.
- `guides/TEMPLATE_REFERENCE.md` for template/model fields.

## Module APIs (implement exactly these signatures; extra pub helpers allowed, priv preferred)

### doc.blood + write.blood + page.blood + content.blood (S1, Phase 1+2-content)

- `new_doc(mode: u64) -> PdfDoc`
- `alloc_id(mut d: PdfDoc) -> u64` (first id 1)
- `add_obj(mut d: PdfDoc, dict: str) -> u64`
- `add_obj_at(mut d: PdfDoc, id: u64, dict: str) -> u64`
- `add_stream_obj(mut d: PdfDoc, dict: str, stream: Vec<u8>, compress: bool) -> u64` (stream param: take `move stream` at call sites by caller convention `add_stream_obj(mut d, dict, move bytes, true)`)
- `add_stream_obj_at(mut d: PdfDoc, id: u64, dict: str, stream: Vec<u8>, compress: bool) -> u64`
- `has_mode(d: PdfDoc, mode: u64) -> bool`
- `build_pdf(d: PdfDoc) -> Vec<u8>` (sorted by id; xref offsets; fixed trailer ID above; capacity-estimate the output Bytes with `Bytes.with_capacity(estimate)`)
- `ref_str(id: u64) -> str` = `"${id} 0 R"`
- `fmt_num(x: f64) -> str`: round to 2 decimals, trim trailing zeros/dot. `100.0->"100"`, `595.28->"595.28"`, `0.5->"0.5"`, `3.3333->"3.33"`, `-0.0->"0"`. Implement via scaled i64.
- `pdf_string(s: str) -> str`: literal string with parentheses `(...)`, escape `(`, `)`, `\`, `\n`->`\n` two-char, `\r`, `\t`; codepoints >=128 as octal `\ooo` of the codepoint value capped 3 digits (match Go StringLit); control <32 as octal too.
- `hex_string(data: Vec<u8>) -> str`: `<` + lowercase hex + `>` (param borrow, do not move).
- `page_dict(spec: PageSpec, pages_id: u64, content_id: u64) -> str`:
  `/Type /Page /Parent <pages> 0 R /MediaBox [0 0 <w> <h>] /Contents <c> 0 R /Resources << <colorspace_extra> /Font << /F1 x 0 R ... >> [ /XObject << ... >> if images] >>`
  plus `/StructParents <n>` if spec.struct_parents >= 0, `/Tabs /S` if tabs_s, `/Annots [...]` if annots non-empty.
  Empty fonts dict must still be valid (omit /Font if none? Phase1 needs at least one font name when text exists; engine always supplies fonts).
- `pages_dict(kids: Vec<u64>) -> str`: `/Type /Pages /Kids [<id> 0 R ...] /Count <n>`
- `catalog_dict(pages_id: u64, extra: str) -> str`: `/Type /Catalog /Pages <p> 0 R <extra>`
- `info_dict(title: str, author: str) -> str`: `/Title (...) /Author (...) /Creator (gocorepdfengine) /Producer (gocorepdfengine)` (omit empty title/author entries)
- Content stream builder: `pub struct ContentBuilder { pub buf: str }` in content.blood with free fns:
  `new_content() -> ContentBuilder`, `c_bt(mut c)`, `c_et(mut c)`, `c_tf(mut c, name: str, size: f64)`,
  `c_td(mut c, tx: f64, ty: f64)`, `c_tj(mut c, text: str)` (literal via pdf_string), `c_tj_cid(mut c, text: str)` (`<XXXX>` 4-hex per codepoint),
  `c_tm(mut c, a,b,c2,d,e,f: f64)`, `c_tl(mut c, leading: f64)`, `c_re(mut c,x,y,w,h)`, `c_m`, `c_l`, `c_h`, `c_s()`, `c_f()`,
  `c_w(mut c, width: f64)`, `c_rg(mut c, r,g,b: f64)`, `c_RG`, `c_g` (gray fill), `c_q`, `c_Q`, `c_cm(mut c,a,b,c2,d,e,f)`,
  `c_do(mut c, name: str)`, `c_bdc(mut c, tag: str, mcid: u64)`, `c_bmc(mut c, tag: str)`, `c_emc(mut c)`,
  `c_artifact_top(mut c)` = `/Artifact << /Attached [/Top] /Type /Pagination >> BDC`, `content_bytes(c: ContentBuilder) -> Vec<u8>`.
  All numbers via fmt_num. Operator text exactly as Go engine/content/content.go.

### layout.blood (S2, Phase 2 layout)

Types: `BorderStyle{width:f64,color:RGB,left:bool,right:bool,top:bool,bottom:bool}`,
`CellStyle` NOT used; flat `Cell{text:str,font:str,size:f64,fg:RGB,bg:RGB,has_bg:bool,pad:f64,border:BorderStyle,width:f64,height:f64}`,
`Row{cells:Vec<Cell>,height:f64}`, `TableLayout{rows:Vec<Row>}`,
`CellProps{font:str,size:f64,bold:bool,italic:bool,align:u64,bl:bool,br:bool,bt:bool,bb:bool}`,
`FlowState{pages:Vec<str>,y:f64,x:f64,right:f64,top:f64,bottom:f64,page_w:f64,page_h:f64}`.
Functions:
- `default_border() -> BorderStyle` (black 0.5 all sides)
- `styled_cell(text: str, font: str, size: f64, fg: RGB, bg: RGB, has_bg: bool, w: f64, h: f64) -> Cell` (pad 4, default border)
- `parse_props(s: str) -> CellProps`: format `font:size:style:align:L:R:T:B` (style may contain bold/italic words; L/R/T:B are 0/1). Bad/empty input -> defaults Helvetica 10 left all borders. Never fails.
- `text_width(text: str, size: f64) -> f64` = char count * size * 0.52 (port Go).
- `wrap_text(text: str, size: f64, max_width: f64) -> Vec<str>` (port Go WrapText word wrap).
- `new_flow(page_w: f64, page_h: f64, x: f64, right: f64, top: f64, bottom: f64) -> FlowState`
- `flow_table(mut fl: FlowState, mut reg: FontRegistry, tbl: TableLayout, embed: bool)`
  Draws rows top-down from fl.y; cell height = cell.height if >0 else wrapped-lines*size*1.3+pad*2; row height = row.height if >0 else max cell height.
  Page break when y-row_h < bottom: push new empty page, y=top. Fill rect (re+f with rg), borders per-side lines (m/l/S with RG,w), text lines via content ops:
  font resource = `resource_name_for(reg, cell.font)` fallback "F1"; if embed: `c_tj_cid` after `track_text(mut reg, cell.font, text)` else `c_tj`. Text x = cell_x + pad (+align offset using text_width within cell width-pad*2), baseline y = cell_top - pad - size, step size*1.3.
  Track text BEFORE drawing each cell (even if !embed, harmless). After table fl.y = current y.
- `flow_text(mut fl: FlowState, mut reg: FontRegistry, text: str, font: str, size: f64, embed: bool)`
  Paragraph: wrap to (right-x), lines at 1.3*size leading, page break when next line < bottom. Color black.
- `flow_spacer(mut fl: FlowState, h: f64)`: y -= h; if y < bottom push page y=top (drop overflow).
- `add_watermark(content: str, text: str, font_name: str, page_w: f64, page_h: f64) -> str`:
  prepend `q 0.7071 0.7071 -0.7071 0.7071 <cx> <cy> cm /<font> 60 Tf 0.85 g (...) Tj Q` style ops (read Go PlaceWatermark). Returns new string.
- `finish_flow_pages(mut fl: FlowState, mut reg: FontRegistry, footer: str, embed: bool) -> Vec<str>`:
  drop trailing empty page if >1 pages and last == "". For each page append footer line (centered, y=24, Helvetica 8 via reg track + resource name fallback F1) if footer non-empty,
  and `Page X of Y` right-aligned at right margin (track_text it). Returns pages.

### image.blood (S3, Phase 2 images)

- `pub struct PdfImage { pub w: u64, pub h: u64, pub colorspace: str, pub bpc: u64, pub filter: str, pub data: Vec<u8> }`
  filter is `/DCTDecode` for JPEG (data = original jpeg bytes, compress=false) or `/FlateDecode` for PNG (data = raw RGB/gray rows, compress=true).
- `image_from_jpeg(move data: Vec<u8>) -> PdfImage fails { std.Malformed }`: verify SOI FFD8, scan markers for SOF0/SOF2 (FFC0/FFC2) for h,w,components (1=/DeviceGray,3=/DeviceRGB,4=/DeviceCMYK), EOI exists. bpc from SOF precision (8).
- `image_from_png(move data: Vec<u8>) -> PdfImage fails { std.Malformed }`: parse IHDR (w,h,bitdepth=8,color type 0 gray/2 rgb/6 rgba->strip alpha), concat IDAT, `inflate_zlib`, unfilter rows (filter types 0-4 incl Paeth, bpp by color type). Other bit depths/color types -> fail Malformed.
- `image_dict_inner(img: PdfImage, colorspace: str) -> str`:
  `/Type /XObject /Subtype /Image /Width <w> /Height <h> /ColorSpace <colorspace> /BitsPerComponent <bpc> /Filter <img.filter>` (no Length/Filter rule conflict: /Filter is in dict, assembler adds /Length; when compress=true assembler ALSO adds `/Filter /FlateDecode` — therefore for PNG pass dict WITHOUT /Filter and let assembler add it, for JPEG dict WITH /DCTDecode and compress=false. Implement exactly that: only include `/Filter ...` when filter != "/FlateDecode"`.)
- `add_image_obj(mut d: PdfDoc, move img: PdfImage, colorspace: str) -> u64` (compress = img.filter == "/FlateDecode")
- `image_res_name(i: u64) -> str` = `"Im${i+1}"`-style? Use `"Im${i}"` with i starting 1 from caller counting. Provide `pub fn image_name(n: u64) -> str` "Im<n>".
- `draw_image_ops(content: str, name: str, x: f64, y: f64, w: f64, h: f64) -> str` appends `q <w> 0 0 <h> <x> <y> cm /<name> Do Q\n` to a clone of content. (PDF image space is unit square y flipped by cm height sign in Go PlaceImage; copy Go: `cm w 0 0 -h x y+h`? READ Go layout.PlaceImage and mirror it.)

### font.blood (S4, Phase 3)

Types: `FontFace{name:str,units_per_em:u64,ascent:i64,descent:i64,bbox_xmin:i64,bbox_ymin:i64,bbox_xmax:i64,bbox_ymax:i64,italic_angle:i64,cap_height:i64,stem_v:u64,flags:u64,num_glyphs:u64,widths:Map<u32,u64>,cmap:Map<u32,u32>,raw:Vec<u8>}` (widths/cmap values: advance in 1000-em units / glyph id).
`FontRegistry{faces:Vec<FontFace>,res_names:Vec<str>,used:Vec<Vec<u32>>,counter:u64}`.
Functions:
- `font_from_bytes(name: str, move data: Vec<u8>) -> FontFace fails { std.Malformed }`: parse TTF table dir; head (unitsPerEm, bbox, macStyle), maxp numGlyphs, hhea ascender/descender/numberOfHMetrics, hmtx advances (scale to 1000), OS/2 sCapHeight if present else ascent*7/10, post italicAngle, cmap: pick unicode platform (3,1) or (0,*) fmt4 (and fmt12 if present) building cmap cp->gid. name param becomes face.name (caller sets resolved name like "LiberationSans").
- `font_from_path(name: str, path: str) -> FontFace needs { std.sys.Fs } fails { std.sys.IoError, std.Malformed }`
- `liberation_path(logical: str) -> str`: Helvetica->`/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf`, Helvetica-Bold->...Sans-Bold, Helvetica-Oblique/Italic->Sans-Italic, Times*->Serif-*, Courier*->Mono-*; default Sans-Regular. Read Go engine/font/liberation.go for exact mapping port.
- `new_registry() -> FontRegistry`
- `register_face(mut r: FontRegistry, move face: FontFace) -> u64` (assigns res name `F<counter+1>`, returns index)
- `register_standard(mut r: FontRegistry, logical: str) -> u64 needs { std.sys.Fs } fails { std.sys.IoError, std.Malformed }`
  Loads `liberation_path(logical)` but sets face.name to resolved Liberation name (e.g. LiberationSans-Bold). If the logical name contains "Bold" pick bold file, "Italic"/"Oblique" italic file (port Go manager).
- `track_text(mut r: FontRegistry, font: str, text: str)`: font matches face.name or res_name; adds each codepoint not already present in that face's used list.
- `ensure_ascii(mut r: FontRegistry, font: str)`: track codepoints 32..126 inclusive spaces etc (Go adds alphabet set; do 32..=126).
- `resource_name_for(r: FontRegistry, font: str) -> str`: match face.name or res_names; "" if none.
- `face_count(r: FontRegistry) -> u64`
- `gid_for(face: FontFace, cp: u32) -> u32` (0 if absent; cp param type must compile: use `cp:=u32` conversion from char codepoint via `.to_u32()`?? verify by compiling; fallback signature `gid_for_cp(face, cp: u64)`)
- `width1000(face: FontFace, cp: u64) -> u64` (width of .notdef gid0 if cp missing)
- `emit_fonts(mut d: PdfDoc, r: FontRegistry, mode: u64) -> Vec<FontRes>`:
  If r has no faces: one fallback Type1 object /BaseFont /Helvetica res "F1".
  Standard mode (!MODE_EMBED_FONTS): per face Type1 dict, BaseFont mapped from face.name (contains "Serif"->Times-Roman, "Mono"->Courier, else Helvetica; append -Bold/-Italic suffixes when face name has Bold/Italic: Go-ish: LiberationSans-Bold->Helvetica-Bold etc).
  Embed mode: per face emit chain and return FontRes{name: res_name, obj: type0_id}:
  fontfile stream obj (dict "/Length1 <rawlen>" only — assembler adds Length/Filter; compress=true) with subset data if you implemented subsetting else full raw TTF.
  CIDToGIDMap: if full embed use dict entry `/CIDToGIDMap /Identity` in CIDFont dict (no object). If subset, build map stream like Go.
  ToUnicode stream obj (compress=false) CMap: `/CIDInit /ProcSet findresource begin 12 dict begin begincmap /CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def /CMapName /Adobe-Identity-UCS def /CMapType 2 def 1 begincodespacerange <0000> <FFFF> endcodespacerange <n> beginbfchar <cid4hex> <cp4hex> ... endbfchar endcmap CMapName currentdict /CMap defineresource pop end end` (cid=gid).
  Descriptor dict: `/Type /Font /Subtype /FontDescriptor /FontName /<name> /Flags <n> /FontBBox [<xmin> <ymin> <xmax> <ymax>] (scaled to 1000) /ItalicAngle <n> /Ascent <n> /Descent <n> /CapHeight <n> /StemV <n> /FontFile2 <id> 0 R` (numbers scaled: value*1000/units_per_em integer math).
  CIDFont dict: `/Type /Font /Subtype /CIDFontType2 /BaseFont /<name> /CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) /Supplement 0 >> /CIDToGIDMap ... /DW 1000 /W [<cid> [<w> ...] ...] (group consecutive cids, widths width1000 for used cids sorted ascending) /FontDescriptor <id> 0 R`.
  Type0 dict: `/Type /Font /Subtype /Type0 /BaseFont /<name> /Encoding /Identity-H /DescendantFonts [<cidfont> 0 R] /ToUnicode <id> 0 R`.
  Subsetting: port Go subset.go if feasible (remap gids, rebuild loca/glyf + cmap/hmtx etc). It is the hardest item; full embed is acceptable for this pass — say so in your report and do NOT claim subset checklist items. If you attempt subset, tests must prove it (subset font still parses via your own font_from_bytes and used glyphs present).
- Tests: parse real LiberationSans-Regular.ttf via path in a test? Tests must not depend on Fs unless provided — blood tests run with host? If a test needs Fs declare `needs { std.sys.Fs }` on the test helper fn and try; if refused, test pure helpers (width1000/gid on a hand-built FontFace, fmt of ToUnicode via a pure helper you expose `tounicode_cmap(face, used) -> Vec<u8>`). Expose `tounicode_cmap` pub for testability.

### color.blood + meta.blood + pdfa.blood (S5, Phase 4)

- `rgb_black() -> RGB`, `rgb_white() -> RGB`
- `parse_hex(s: str) -> RGB fails { std.Malformed }` (#RRGGBB or RRGGBB, case-insensitive)
- `must_hex(s: str) -> RGB` (black on failure)
- `srgb_profile() -> Vec<u8>`, `gray_profile() -> Vec<u8>`: port Go buildSRGB/buildGray/buildICCProfile/buildHeader/buildDesc/buildXYZ/buildCurve byte-for-byte from engine/color/profiles.go (pure functions, no globals).
- `add_srgb_obj(mut d: PdfDoc) -> u64`, `add_gray_obj(mut d: PdfDoc) -> u64`: stream dict `/N 3 /Alternate /DeviceRGB` (gray: `/N 1 /Alternate /DeviceGray`), compress=false because Go profiles.go compress() already zlib-deflates the profile bytes before embedding — CHECK Go SRGBProfileDict: if dict has /Filter /FlateDecode and data already compressed, then emit data as `srgb_profile()` return value ALREADY compressed?? Decide in code by reading Go: make srgb_profile() return RAW profile bytes; dict objects compress=true. Tests: profile len > 1000, header bytes "lcms"/xref offsets plausible (first 4 bytes size, bytes 4..8 "lcms"? Go buildHeader sets signature... assert len only + N/A).
- `add_output_intent_obj(mut d: PdfDoc, icc_id: u64) -> u64`: `/Type /OutputIntent /S /GTS_PDFA1 /OutputConditionIdentifier (sRGB IEC61966-2.1) /RegistryName (http://www.color.org) /Info (sRGB IEC61966-2.1) /DestOutputProfile <icc> 0 R`
- `output_intents_entry(oi: u64) -> str`
- `page_colorspace_extra(srgb: u64, gray: u64) -> str`: `/ColorSpace << /DefaultRGB [/ICCBased <s> 0 R] /DefaultGray [/ICCBased <g> 0 R] >>`
- `pub struct XmpCfg { pub title: str, pub author: str, pub subject: str, pub keywords: str, pub creator: str, pub producer: str, pub pdfa: bool, pub pdfua: bool, pub date: str, pub document_id: str, pub instance_id: str }`
- `xmp_bytes(cfg: XmpCfg) -> Vec<u8>`: BOM + xpacket begin id W5M0MpCehiHzreSzNTczkc9d, rdf:Description with xmp dates = cfg.date, CreatorTool, dc:format, optional title/author/subject/keywords (XML-escaped), pdf:Producer, xmpMM IDs `uuid:<id>`, pdfaid part4/rev2020 if pdfa, pdfuaid part2/rev2024 + pdfaExtension schemas block if pdfua (port Go template structure from engine/meta/xmp.go exactly), padding spaces to ~1500 bytes then `<?xpacket end="w"?>`. Escape XML (& < > " ').
- `add_xmp_obj(mut d: PdfDoc, cfg: XmpCfg) -> u64`: dict `/Type /Metadata /Subtype /XML`, stream raw xmp bytes, compress=false.
- `now_iso8601() -> str needs { std.sys.Clock }`: `std.time.format_rfc3339(std.sys.Clock.wall()).clone()` — verify Clock.wall() sig in project via blood map; adjust.
- `uuid_from(seed: u64) -> str`: deterministic `xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx` hex from seed scrambled (splitmix64-ish in u64 overflow-wrap arithmetic; Blood u64 overflow traps? use `@overflow(wrap)` fn attribute if needed or wrapping ops from guide).

### structure.blood (S6, Phase 5)

Types: `StructElem{ty:str,parent:u64,kid_refs:Vec<u64>,mcids:Vec<u64>,objrs:Vec<u64>,page_id:u64,page_index:i64,alt:str,title:str}`,
`StructManager{enabled:bool,ns_id:u64,root_id:u64,pt_id:u64,doc_id:u64,next_id:u64,elems:Vec<StructElem>,elem_ids:Vec<u64>,page_mcids:Vec<Vec<u64>>,page_elems:Vec<Vec<u64>>}`.
Functions:
- `new_struct_manager(enabled: bool, mut d: PdfDoc) -> StructManager`: if enabled allocs ns,root,pt,doc ids from d in that order (next_id starts after doc's), else zeros. next_id tracks manager allocations after that (caller must alloc doc ids only via manager/add_element between creation and build — orchestrator sequence does fonts/metadata before creating manager... NOTE: to avoid collisions manager allocs at add_element time from `mut d` param instead of next_id: `add_element(mut m, mut d, elem) -> u64` uses alloc_id(mut d). Drop next_id reliance (keep field synced = d.next_id after each alloc for readability).
- `new_elem(ty: str, parent: u64) -> StructElem` (empty kids, page_index -1)
- `alloc_mcid(mut m: StructManager, page_index: u64) -> u64`: grows page_mcids to page_index+1, returns current len of that page vec (MCID from 0).
- `add_element(mut m: StructManager, mut d: PdfDoc, elem: StructElem) -> u64`: id=alloc_id(mut d); push elem+id; if elem.page_index>=0: grow page_mcids/page_elems; for each mcid in elem.mcids record page_elems[page][mcid]=id (ensure page_mcids len > mcid by pushing placeholder 0 elem refs first if needed).
- `build_structure_objects(m: StructManager) -> Vec<PdfObj>`: if !enabled return []. Objects: Namespace (`/Type /Namespace /NS (http://iso.org/pdf2/ssn)`), StructTreeRoot (`/Type /StructTreeRoot /K <doc> 0 R /ParentTree <pt> 0 R /Namespaces [<ns> 0 R]`), ParentTree (`/Nums [ <pageIdx> [<elem> 0 R ...] ... ]` only pages with mcids; placeholder entries for missing mcids must be the Document elem id to keep array index=MCID valid — orchestrator render creates Document elem owning mcid 0 on every page so arrays are dense), each elem dict:
  `/Type /StructElem /S /<ty> /P <parent> 0 R [/NS <ns> 0 R if ty=="/Document"] [/Pg <page_id> 0 R if page_id>0] [/Alt (...)] [/T (...)]` + `/K [...]` when mcids/kid_refs/objrs non-empty: mcids as bare numbers, kid_refs as `<id> 0 R`, objrs as `<< /Type /OBJR /Obj <a> 0 R /Pg <page_id> 0 R >>`.
- `catalog_ua_extra(m: StructManager) -> str`: "" if !enabled else `/MarkInfo << /Marked true >> /Lang (en-US) /ViewerPreferences << /DisplayDocTitle true >> /StructTreeRoot <root> 0 R `
- `page_struct_parents(page_index: u64) -> i64` = page_index as i64.
- Tests: build manager with a fresh PdfDoc, add Document+H1+Table/TR/TD elems with mcids, assert ParentTree dict text contains TD id at right index, root dict contains Namespaces.

### extra.blood (S7, Phase 7 bookmarks/links subset)

- `pub struct Bookmark { pub title: str, pub page_id: u64, pub y: f64 }`
- `add_outline(mut d: PdfDoc, items: Vec<Bookmark>) -> u64`: 0 if empty. Root obj `/Type /Outlines /Count <n>` allocated first, then item objs `/Title (...) /Parent <root> 0 R [/Prev ..] [/Next ..] /Dest [<page> 0 R /XYZ 0 <y> null]`. Link prev/next by allocating all item ids first (alloc_id x n in a Vec<u64>), then add_obj_at each.
- `outline_catalog_extra(root_id: u64) -> str`
- `add_link_annot(mut d: PdfDoc, page_id: u64, r: Rect, uri: str) -> u64`: `/Type /Annot /Subtype /Link /Rect [<x> <y> <x+w> <y+h>] /Border [0 0 0] /A << /S /URI /URI (...) >>`

### model.blood (S8, Phase 8 model)

Port `engine/model/contract_note.go` types + `sampledata/zerodha/*.json` keys.
`ContractNote{document_type, compliance, metadata, client, footer, digital_signature, trades:Vec<Trade>, financials}` (+ summary/audit optional structs if JSON has them).
`Compliance{pdf_standard,accessibility,icc_profile}`, `Metadata{title,author,subject,keywords:Vec<str>}`, `Client{name,code,pan}`, `Footer{font,text,link}`, `DigitalSig{enable:bool,reason,location,contact_info}`, `Trade{symbol,isin,action,qty:u64,price:f64,total:f64,currency:str}`, `Financials{net_obligation:f64,stt_tax:f64}`.
Functions:
- `note_from_json(txt: str) -> ContractNote fails { std.json.Bad, std.Malformed }` (derive std.Json if field names match JSON keys; Blood identifiers may allow snake_case field names — compile will tell. If derive rejects, use std.json.Cursor manual walk: check `blood map --sig 'std.json.Cursor*'`.)
- `load_note(path: str) -> ContractNote needs { std.sys.Fs } fails { std.sys.IoError, std.json.Bad, std.Malformed }`
- `expand_trades(mut n: ContractNote, count: u64, seed: i64)`: port Go ExpandTrades exactly (read it: cycles/base trade, qty/price jitter via its RNG; if trades empty do nothing). Go signature ExpandTrades(count int, seed int64) — semantics: expand TO count or BY count? read carefully.
- `clone_note(n: ContractNote) -> ContractNote` (try `n.clone()` first)
- `money(v: f64) -> str` port Go Money (check its format, likely Indian grouping or 2dp).
- `note_kind(n: ContractNote) -> str`: Go BuildTable chooses retail/active/hft by document_type? render checks note type — read engine/render/contract_note.go BuildTable first lines for the switch; mirror it here as helper render can call. Return "retail"/"active"/"hft".
- Tests: parse inline JSON (retail-shaped mini), expand to N, assert counts + first trade preserved.

### render.blood (S9, Phase 8 render)

- `pub struct RenderOpts { pub compliant: bool, pub watermark: str }`
- Palette consts (priv): section `#21618C`, header `#154360`, buy `#27AE60`, sell `#E74C3C`, alt row `#F8F9F9`, title band.
- `build_table(note: ContractNote) -> TableLayout`: port Go buildRetail/buildActive/buildHFT (read engine/render/contract_note.go fully). Colors via must_hex, fonts "Helvetica" names (logical names register_standard understands), sizes per Go.
- `render_note(note: ContractNote, opts: RenderOpts) -> Vec<u8> needs { std.sys.Fs, std.sys.Clock } fails { std.sys.IoError, std.Malformed }`:
  Sequence: mode = compliant ? MODE_PDF20|MODE_PDFA4|MODE_PDFUA2|MODE_EMBED_FONTS : MODE_PDF20.
  d=new_doc(mode). reg=new_registry(); for each logical in ["Helvetica","Helvetica-Bold"] register_standard(mut reg, logical) — on failure (catch) continue with empty reg (fallback F1 standard in emit). track title texts come via layout.
  fl=new_flow(595.28, 841.89, 36, 559.28, 36, 36) (A4, margins 36). flow_table(mut fl, mut reg, build_table(note), embed). footer=note.footer.text. pages=finish_flow_pages(mut fl, mut reg, footer, embed).
  watermark: if opts.watermark non-empty: pages[i]=add_watermark(pages[i], opts.watermark, resource_name_for(reg,"Helvetica") or "F1", 595.28, 841.89).
  fonts=emit_fonts(mut d, reg, mode) (emit BEFORE finish; font object ids allocated now).
  manager: m=new_struct_manager(compliant, mut d) AFTER fonts (allocs ns/root/pt/doc). If compliant: doc_elem=new_elem("Document", m.root_id); doc_elem.mcids=[0]; add_element(mut m, mut d, move doc_elem). (Single P-level MCID 0 per page owned by Document — same honesty level as Go zerodha path; TD-level BDC wiring is a later item, do not claim it.)
  A4 objects if compliant: meta=add_xmp_obj(mut d, XmpCfg{title:note.metadata.title, author:note.metadata.author, subject:note.metadata.subject, keywords:join keywords with ", ", creator:"gocorepdfengine (blood)", producer:"gocorepdfengine (blood)", pdfa:true, pdfua:true, date:now_iso8601(), document_id:uuid_from(1), instance_id:uuid_from(2)}); srgb=add_srgb_obj(mut d); gray=add_gray_obj(mut d); oi=add_output_intent_obj(mut d, srgb).
  struct objs: for o in build_structure_objects(m) { d.objects.push(move o) } — PdfObj move out of vec iteration: use index loop with get_cloned? PdfObj clone: `d.objects.push(m_objs[i].clone())` if clone works on PdfObj (str+Vec fields deep clone intrinsic — probe Obj clone worked with str field; assume works, compiler will tell in integration).
  catalog_extra = (compliant ? output_intents_entry(oi) : "") + catalog_ua_extra(m) + (compliant ? "/Metadata <meta> 0 R " : "").
  PageSpecs: for i,pages: spec=new_page_spec(595.28,841.89); spec.content = compliant ? "/P << /MCID 0 >> BDC\n" + page + "EMC\n" : page; spec.fonts=font_res_vec_clone(fonts); spec.colorspace_extra = compliant ? page_colorspace_extra(srgb,gray) : ""; spec.struct_parents = compliant ? page_struct_parents(i) : -1.
  `return finish_pdf(mut d, FinishOpts{mode:mode,title:note.metadata.title.clone(),author:note.metadata.author.clone(),lang:"en-US".clone()}, specs, catalog_extra)`
  NOTE struct literal field order/type for FinishOpts defined in engine.blood — fields as listed.
- `render_note_simple(note) -> Vec<u8>` convenience: RenderOpts{compliant:false,watermark:""} calling render_note. (Tests can use non-compliant path; compliant path test needs Fs for fonts — if font files missing register fails caught, still generates with fallback font but A4 mode with Type1 fallback would be invalid A4 — in tests only assert bytes start %PDF-2.0 and len>0, not compliance.)

### main.blood + bench.blood (S10, Phase 6 bench + CLI)

- `bench_generation(tier: str, iterations: u64, cache: bool, compliant: bool) -> u64 needs { std.sys.Fs, std.sys.Clock } fails { std.sys.IoError, std.Malformed, std.json.Bad }`
  tier paths (try `../sampledata/zerodha/<file>` first, fallback `sampledata/zerodha/<file>` via Fs.exists): retail_investor.json (as-is), active_trader.json expand 40 seed 42, hft_algo.json expand 2000 seed 42 (VERIFY counts/seeds in sampledata/zerodha/bench.go prepareNote/loadBaseNotes and mirror).
  cache=true: load+expand once, loop render_note(opts). cache=false: each iter clone_note(base)+expand+render (expand semantics per S8: clone then expand_to count — if expand adds trades, clone base each time).
  Accumulate checksum: sum over pdf bytes of len + byte[i] sample step 997 to keep cheap. Return checksum. No printing inside (main prints).
- `bench "name" {}` blocks: read `blood guide perf`; if a bench block syntax is clear, add `bench "corepdf-zerodha-retail" { let c = bench_generation("retail", 20, true, true) ... }` — bench blocks have effect constraints; if unclear skip and report.
- `pub fn main() -> u8 needs { std.sys.Fs, std.sys.Clock, std.sys.Stdio, std.sys.Env } fails { std.sys.IoError }` — instruction style: main in hello starter was `pub fn main() needs { std.sys.Stdio } fails { std.sys.IoError } { provide { std.sys.Host } { ... } }`. With entry in package.blood, returning u8: `pub fn main() -> u8 needs {...}`? Check starter file before overwriting (orchestrator stub shows working shape). Args: `std.os.args()` (args[0] is first user arg). Commands:
  - (none)|`minimal [out.pdf]`: generate_minimal_pdf("Hello from Blood corepdf", MODE_PDF20, 24, reg-empty) — reg needs register_standard Helvetica (Fs) for embed variant flag `minimal-a4`? Keep: `minimal` standard, `minimal-a4` compliant with fonts loaded.
  - `table [out.pdf]`: build a 3x3 table via layout + finish_pdf standard mode (reuse render? simplest: construct TableLayout manually with styled_cell, flow it, PageSpec, finish_pdf).
  - `pdf <tier> <out.pdf> [nocomply]`: load_note + expand + render_note, write file (Fs.write) or stdout bytes if out omitted/"-".
  - `bench <tier|all> <iters> [cache|nocache] [comply|nocomply]`: times bench_generation with std.perf.now_ns(), prints lines: tier, iterations, total ms, ops/sec, checksum, pdf bytes len of last (bench_generation returns checksum only; also print via separate render len? keep checksum + ms).
  Unknown command: write usage to stderr via Stdio.eprintln? (needs Host) and return 2.
  File writing failures fail main (IoError uncaught inside provide block with `?`... main fails clause handles).
- Keep main returning 0 on success (u8). Errors: catch at bench/pdf level print + return 1.

## Tick policy

Orchestrator ticks blood_plans items only for behavior proven by `blood test` and generated PDFs inspected (header, xref via build test, veraPDF if it passes). veraPDF is at `~/.local/bin/verapdf`. Go engine does NOT currently pass veraPDF on zerodha (glyph-width mismatch open) — do not claim passes you did not run.
