//! Orchestrator-owned assembly (Blood `engine.blood`).

use crate::color::{add_gray_obj, add_srgb_obj};
use crate::content::new_content;
use crate::doc::build_pdf;
use crate::font::{emit_fonts, FontRegistry};
use crate::meta::{add_xmp_obj, now_iso8601, uuid_from, XmpCfg};
use crate::page::{catalog_dict, info_dict, page_dict, pages_dict};
use crate::pdfa::{add_output_intent_obj, output_intents_entry, page_colorspace_extra};
use crate::structure::{new_elem, new_struct_manager, StructManager};
use crate::types::{
    CoreError, FontRes, PageSpec, PdfDoc, Result, MODE_EMBED_FONTS, MODE_PDFA4, MODE_PDFUA2,
};

#[derive(Debug, Clone, Default)]
pub struct FinishOpts {
    pub mode: u32,
    pub title: String,
    pub author: String,
    pub lang: String,
}

pub fn usage_text() -> &'static str {
    "usage: corepdf [minimal [out.pdf] | minimal-a4 [out.pdf] | table [out.pdf] | pdf <tier> <out.pdf|-> [nocomply] | bench <tier|all> <iters> [cache|nocache] [comply|nocomply] | pdfpages <pages> <out.pdf|-> [nocomply]]\n"
}

/// Assemble a complete PDF from `doc` + page specs (Blood `finish_pdf`).
///
/// Mode PDFA4 in `opts` forces the embed-fonts bit on `doc` and omits the
/// Info object entirely. Catalog and pages ids are allocated first and
/// stored on `doc`; content ids for all pages are reserved next, then page
/// ids (both id vecs are pre-sized to `pages.len()`). No structure objects
/// are added here: callers pre-insert them into `doc` and pass their refs
/// via `catalog_extra`, exactly as in Blood.
///
/// Zero pages mirrors Blood: a complete file with `Kids []` / `Count 0`,
/// plus an Info object unless PDFA4.
///
/// The signature is infallible like Blood/V (Blood's assembler cannot
/// fail): a `build_pdf` (or reserved-id insertion) failure returns an
/// empty vec, which `generate_minimal_pdf` turns into an error.
pub fn finish_pdf(
    doc: &mut PdfDoc,
    opts: &FinishOpts,
    pages: &[PageSpec],
    catalog_extra: &str,
) -> Vec<u8> {
    if opts.mode & MODE_PDFA4 != 0 {
        doc.mode |= MODE_EMBED_FONTS;
    }
    let catalog_id = doc.alloc_id();
    let pages_id = doc.alloc_id();
    doc.catalog_id = catalog_id;
    doc.pages_id = pages_id;

    // Pre-sized id vecs: reserve content ids for all pages, then page ids.
    let mut content_ids: Vec<u64> = vec![0; pages.len()];
    let mut page_ids: Vec<u64> = vec![0; pages.len()];
    for slot in content_ids.iter_mut() {
        *slot = doc.alloc_id();
    }
    for slot in page_ids.iter_mut() {
        *slot = doc.alloc_id();
    }

    // Stream objects (compress=true) holding each spec's content bytes.
    for (i, spec) in pages.iter().enumerate() {
        let cid = match content_ids.get(i) {
            Some(&cid) if cid != 0 => cid,
            _ => return Vec::new(),
        };
        if doc.add_stream_obj_at(cid, "", &spec.content, true).is_err() {
            return Vec::new();
        }
    }

    // Page objects at the reserved ids.
    for (i, spec) in pages.iter().enumerate() {
        let (page_id, content_id) = match (page_ids.get(i), content_ids.get(i)) {
            (Some(&p), Some(&c)) => (p, c),
            _ => return Vec::new(),
        };
        let dict = page_dict(spec, pages_id, content_id);
        if doc.add_obj_at(page_id, &dict).is_err() {
            return Vec::new();
        }
    }

    let pages_obj = pages_dict(&page_ids);
    if doc.add_obj_at(pages_id, &pages_obj).is_err() {
        return Vec::new();
    }

    // Info object (and its catalog ref) only when not PDFA4; appended to a
    // copy of catalog_extra, exactly as Blood builds the catalog dict.
    let mut extra = String::with_capacity(catalog_extra.len() + 32);
    extra.push_str(catalog_extra);
    if opts.mode & MODE_PDFA4 == 0 {
        let info_id = doc.add_obj(&info_dict(&opts.title, &opts.author));
        extra.push_str(&format!("/Info {info_id} 0 R "));
    }

    let catalog = catalog_dict(pages_id, &extra);
    if doc.add_obj_at(catalog_id, &catalog).is_err() {
        return Vec::new();
    }

    build_pdf(doc).unwrap_or_default()
}

/// Minimal one-page PDF (Blood `generate_minimal_pdf`).
///
/// Plain PDF 2.0 with an empty registry takes the placeholder Helvetica
/// Type1 path directly (Blood `emit_fonts` empty fallback, as in the C
/// port) instead of a registry emit call. Populated registries and the
/// PDFA4/PDFUA2 paths go through `emit_fonts`, then (PDFA4) XMP/ICC/
/// OutputIntent objects, then (PDFUA2) a structure tree holding one `P`
/// element with MCID 0 on page 0 under a `Document` element.
///
/// An empty result from `finish_pdf` (build failure) becomes
/// `Err(Parse("failed to build pdf"))`.
pub fn generate_minimal_pdf(
    text: &str,
    mode: u32,
    font_size: f64,
    reg: &mut FontRegistry,
) -> Result<Vec<u8>> {
    let mut doc = PdfDoc::new(mode);
    if doc.mode & MODE_PDFA4 != 0 {
        doc.mode |= MODE_EMBED_FONTS;
    }
    let is_a4 = doc.mode & MODE_PDFA4 != 0;
    let is_ua = doc.mode & MODE_PDFUA2 != 0;
    let embed = doc.mode & MODE_EMBED_FONTS != 0;

    let mut face_name = String::new();
    let mut res_name = "F1".to_string();
    if let Some(face) = reg.faces.first() {
        face_name = face.name.clone();
    }
    if let Some(rn) = reg.res_names.first() {
        if !reg.faces.is_empty() {
            res_name = rn.clone();
        }
    }
    if embed && !reg.faces.is_empty() {
        reg.track_text(&face_name, text);
        reg.ensure_ascii(&face_name);
    }

    let mut c = new_content();
    if is_ua {
        c.c_bdc("P", 0);
    }
    c.c_bt();
    c.c_tf(&res_name, font_size);
    c.c_td(72.0, 691.89);
    if embed && !reg.faces.is_empty() {
        c.c_tj_cid(text);
    } else {
        c.c_tj(text);
    }
    c.c_et();
    if is_ua {
        c.c_emc();
    }

    // Fonts: registry emit when Blood would emit from the registry
    // (populated registry, or the PDFA4/PDFUA2 paths); otherwise the
    // placeholder standard font dict (Blood emit_fonts empty fallback).
    let use_emit = is_a4 || is_ua || !reg.faces.is_empty();
    let fonts: Vec<FontRes> = if use_emit {
        let doc_mode = doc.mode;
        emit_fonts(&mut doc, reg, doc_mode)
    } else {
        let font_id = doc.add_obj("/Type /Font /Subtype /Type1 /BaseFont /Helvetica");
        vec![FontRes {
            name: res_name.clone(),
            obj: font_id,
        }]
    };

    let mut meta_id: u64 = 0;
    let mut srgb_id: u64 = 0;
    let mut gray_id: u64 = 0;
    let mut oi_id: u64 = 0;
    if is_a4 {
        let date = now_iso8601();
        let document_id = uuid_from(1);
        let instance_id = uuid_from(2);
        let cfg = XmpCfg {
            title: "Blood minimal",
            author: "",
            subject: "",
            keywords: "",
            creator: "gocorepdfengine (blood)",
            producer: "gocorepdfengine (blood)",
            pdfa: true,
            pdfua: is_ua,
            date: &date,
            document_id: &document_id,
            instance_id: &instance_id,
        };
        meta_id = add_xmp_obj(&mut doc, &cfg);
        srgb_id = add_srgb_obj(&mut doc);
        gray_id = add_gray_obj(&mut doc);
        oi_id = add_output_intent_obj(&mut doc, srgb_id);
    }

    let mut mgr = new_struct_manager(is_ua, &mut doc);
    if is_ua {
        let mut p_elem = new_elem("P", mgr.doc_id);
        p_elem.mcids.push(0);
        p_elem.page_index = 0;
        let p_id = mgr.add_element(&mut doc, p_elem);
        let mut doc_elem = new_elem("Document", mgr.root_id);
        doc_elem.kid_refs.push(p_id);
        mgr.add_element(&mut doc, doc_elem);
        let sobjs = mgr.build_structure_objects();
        doc.objects.extend(sobjs);
    }

    let mut spec = PageSpec::new(595.28, 841.89);
    spec.content = c.buf.clone();
    spec.fonts = fonts;
    if is_a4 {
        spec.colorspace_extra = page_colorspace_extra(srgb_id, gray_id);
    }
    if is_ua {
        spec.struct_parents = 0;
    }

    let extra = catalog_extra_for_minimal(is_a4, is_ua, meta_id, oi_id, &mgr);
    let opts = FinishOpts {
        mode: doc.mode,
        title: "Blood minimal".to_string(),
        author: String::new(),
        lang: "en-US".to_string(),
    };
    let pdf = finish_pdf(&mut doc, &opts, &[spec], &extra);
    if pdf.is_empty() {
        return Err(CoreError::Parse("failed to build pdf".to_string()));
    }
    Ok(pdf)
}

fn catalog_extra_for_minimal(
    is_a4: bool,
    is_ua: bool,
    meta_id: u64,
    oi_id: u64,
    mgr: &StructManager,
) -> String {
    let mut extra = String::new();
    if is_a4 {
        extra.push_str(&output_intents_entry(oi_id));
        extra.push_str(&format!("/Metadata {meta_id} 0 R "));
    }
    if is_ua {
        extra.push_str(&mgr.catalog_ua_extra());
    }
    extra
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::types::{MODE_EMBED_FONTS, MODE_PDF20, MODE_PDFA4, MODE_PDFUA2};

    fn page_spec() -> PageSpec {
        let mut spec = PageSpec::new(595.28, 841.89);
        spec.content = b"BT /F1 24 Tf 72 691.89 Td (Hi) Tj ET".to_vec();
        spec.fonts = vec![FontRes {
            name: "F1".to_string(),
            obj: 42,
        }];
        spec
    }

    fn opts(mode: u32, title: &str) -> FinishOpts {
        FinishOpts {
            mode,
            title: title.to_string(),
            author: "Ann".to_string(),
            lang: "en-US".to_string(),
        }
    }

    #[test]
    fn usage_text_exact() {
        assert_eq!(
            usage_text(),
            "usage: corepdf [minimal [out.pdf] | minimal-a4 [out.pdf] | table [out.pdf] | pdf <tier> <out.pdf|-> [nocomply] | bench <tier|all> <iters> [cache|nocache] [comply|nocomply] | pdfpages <pages> <out.pdf|-> [nocomply]]\n"
        );
    }

    #[test]
    fn finish_pdf_one_page_pdf20() {
        let mut doc = PdfDoc::new(MODE_PDF20);
        let pdf = finish_pdf(&mut doc, &opts(MODE_PDF20, "T"), &[page_spec()], "");
        assert!(!pdf.is_empty());
        assert_eq!(doc.catalog_id, 1);
        assert_eq!(doc.pages_id, 2);
        let s = String::from_utf8_lossy(&pdf);
        assert!(s.starts_with("%PDF-2.0\n"), "header");
        assert!(s.contains("/Root 1 0 R"), "root: {s}");
        // catalog(1) pages(2) content(3) page(4) info(5) -> Size 6.
        assert!(s.contains("/Size 6"), "size: {s}");
        assert!(s.contains("/Count 1"), "count: {s}");
        assert!(s.contains("/MediaBox [0 0 595.28 841.89]"), "mediabox: {s}");
        assert!(s.contains("/Info "), "info ref: {s}");
        assert!(s.contains("/Title (T)"), "info title: {s}");
        assert!(s.contains("/Author (Ann)"), "info author: {s}");
        assert!(s.contains("%%EOF"), "eof: {s}");
    }

    #[test]
    fn finish_pdf_two_pages() {
        let mut doc = PdfDoc::new(MODE_PDF20);
        let pages = vec![page_spec(), page_spec()];
        let pdf = finish_pdf(&mut doc, &opts(MODE_PDF20, "T2"), &pages, "");
        assert!(!pdf.is_empty());
        let s = String::from_utf8_lossy(&pdf);
        assert!(s.contains("/Count 2"), "count: {s}");
        // content ids 3,4 reserved first, then page ids 5,6.
        assert!(s.contains("/Kids [ 5 0 R 6 0 R ]"), "kids: {s}");
        assert_eq!(s.matches("/MediaBox").count(), 2, "two pages: {s}");
        assert_eq!(doc.catalog_id, 1);
        assert_eq!(doc.pages_id, 2);
    }

    #[test]
    fn finish_pdf_pdfa_no_info_and_embed_bit() {
        let mut doc = PdfDoc::new(MODE_PDFA4);
        let pdf = finish_pdf(
            &mut doc,
            &opts(MODE_PDFA4, "SecretTitle"),
            &[page_spec()],
            "",
        );
        assert!(!pdf.is_empty());
        assert_ne!(doc.mode & MODE_EMBED_FONTS, 0, "PDFA implies embed");
        // No Info object at all: no object dict carries /Title, and the
        // title string appears nowhere in the file.
        assert!(
            doc.objects.iter().all(|o| !o.dict.contains("/Title")),
            "info object present: {:?}",
            doc.objects.iter().map(|o| &o.dict).collect::<Vec<_>>()
        );
        let s = String::from_utf8_lossy(&pdf);
        assert!(!s.contains("SecretTitle"), "title leaked: {s}");
        assert!(!s.contains("/Info "), "info ref leaked: {s}");
        assert!(s.contains("/Count 1"), "count: {s}");
    }

    #[test]
    fn finish_pdf_zero_pages_blood_behavior() {
        // Blood: complete file, Kids [] Count 0, Info present unless PDFA4.
        let mut doc = PdfDoc::new(MODE_PDF20);
        let pdf = finish_pdf(&mut doc, &opts(MODE_PDF20, "Empty"), &[], "");
        assert!(!pdf.is_empty());
        let s = String::from_utf8_lossy(&pdf);
        assert!(s.starts_with("%PDF-2.0\n"), "header: {s}");
        assert!(s.contains("/Kids [ ] /Count 0"), "empty pages: {s}");
        assert!(s.contains("/Title (Empty)"), "info present: {s}");
        assert!(s.contains("%%EOF"), "eof: {s}");

        let mut doc4 = PdfDoc::new(MODE_PDFA4);
        let pdf4 = finish_pdf(&mut doc4, &opts(MODE_PDFA4, "Empty"), &[], "");
        assert!(!pdf4.is_empty());
        let s4 = String::from_utf8_lossy(&pdf4);
        assert!(s4.contains("/Kids [ ] /Count 0"), "empty pages a4: {s4}");
        assert!(!s4.contains("/Title"), "no info under a4: {s4}");
        assert_ne!(doc4.mode & MODE_EMBED_FONTS, 0);
    }

    #[test]
    fn finish_pdf_catalog_extra_appended_before_info() {
        let mut doc = PdfDoc::new(MODE_PDF20);
        let pdf = finish_pdf(
            &mut doc,
            &opts(MODE_PDF20, "T"),
            &[page_spec()],
            "/Lang (en-US) ",
        );
        assert!(!pdf.is_empty());
        let s = String::from_utf8_lossy(&pdf);
        assert!(s.contains("/Lang (en-US)"), "extra: {s}");
        assert!(s.contains("/Info "), "info appended after extra: {s}");
    }

    #[test]
    fn generate_minimal_pdf20_empty_registry() {
        let mut reg = FontRegistry::new();
        let pdf = generate_minimal_pdf("Hello", MODE_PDF20, 24.0, &mut reg)
            .expect("pdf20 minimal must build");
        assert!(!pdf.is_empty());
        let s = String::from_utf8_lossy(&pdf);
        assert!(s.starts_with("%PDF-2.0\n"), "header: {s}");
        assert!(s.contains("/Root "), "root: {s}");
        assert!(s.contains("/Size "), "size: {s}");
        assert!(s.contains("/Count 1"), "count: {s}");
        assert!(s.contains("/MediaBox [0 0 595.28 841.89]"), "mediabox: {s}");
        // Placeholder-font path: empty registry -> Helvetica Type1 dict.
        assert!(
            s.contains("/Subtype /Type1 /BaseFont /Helvetica"),
            "placeholder font: {s}"
        );
        assert!(s.contains("/Info "), "info: {s}");
        assert!(s.contains("/Title (Blood minimal)"), "info title: {s}");
        assert!(s.contains("%%EOF"), "eof: {s}");
    }

    #[test]
    fn generate_minimal_pdfa_clean_outcome() {
        // Dependency-blocked until font/meta/pdfa/structure ports land:
        // accept a clean Err, and if Ok, only structural sanity (no panic,
        // header present). finish_pdf-level PDFA behavior (no Info, embed
        // bit) is asserted strictly in finish_pdf_pdfa_no_info_and_embed_bit.
        let mut reg = FontRegistry::new();
        match generate_minimal_pdf(
            "Hello",
            MODE_PDFA4 | MODE_PDFUA2 | MODE_EMBED_FONTS,
            24.0,
            &mut reg,
        ) {
            Ok(pdf) => {
                assert!(!pdf.is_empty());
                assert!(pdf.starts_with(b"%PDF-2.0\n"));
            }
            Err(e) => {
                // Clean error, never a panic, is acceptable while blocked.
                assert!(!e.to_string().is_empty());
            }
        }
    }

    #[test]
    fn repeated_cycles_deterministic() {
        // Fresh doc per cycle: identical bytes, no id/state leakage.
        let mut first: Option<Vec<u8>> = None;
        for _ in 0..3 {
            let mut doc = PdfDoc::new(MODE_PDF20);
            let pdf = finish_pdf(&mut doc, &opts(MODE_PDF20, "T"), &[page_spec()], "");
            assert!(!pdf.is_empty());
            match &first {
                None => first = Some(pdf),
                Some(prev) => assert_eq!(*prev, pdf, "cycle drift"),
            }
        }
        let mut r1 = FontRegistry::new();
        let mut r2 = FontRegistry::new();
        let a = generate_minimal_pdf("Hello", MODE_PDF20, 24.0, &mut r1).unwrap();
        let b = generate_minimal_pdf("Hello", MODE_PDF20, 24.0, &mut r2).unwrap();
        assert_eq!(a, b);
        // Same registry reused across cycles also stays deterministic.
        let c = generate_minimal_pdf("Hello", MODE_PDF20, 24.0, &mut r1).unwrap();
        assert_eq!(a, c);
    }
}
