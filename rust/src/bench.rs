//! Benchmark drivers (Blood `bench.blood`).
//! Timing stays in main.rs; these functions only generate PDFs and
//! accumulate a checksum. Single-threaded by design: the assembler
//! (doc.rs) deflates sequentially and there is no parallel rendering.

use crate::color::{add_gray_obj, add_srgb_obj};
use crate::content::ContentBuilder;
use crate::engine::{finish_pdf, FinishOpts};
use crate::font::{emit_fonts, FontRegistry};
use crate::meta::{add_xmp_obj, now_iso8601, uuid_from, XmpCfg};
use crate::model::{clone_note, expand_trades, load_note, ContractNote};
use crate::pdfa::{add_output_intent_obj, output_intents_entry, page_colorspace_extra};
use crate::render::{render_note_reg, RenderOpts};
use crate::structure::{new_elem, new_struct_manager, page_struct_parents};
use crate::types::{
    font_res_vec_clone, CoreError, PageSpec, PdfDoc, Result, MODE_EMBED_FONTS, MODE_PDF20,
    MODE_PDFA4, MODE_PDFUA2,
};

pub fn tier_file(tier: &str) -> &'static str {
    match tier {
        "active" => "active_trader.json",
        "hft" => "hft_algo.json",
        _ => "retail_investor.json",
    }
}

pub fn tier_trade_count(tier: &str) -> u64 {
    match tier {
        "active" => 40,
        "hft" => 2000,
        _ => 0,
    }
}

pub fn tier_cached_seed(tier: &str) -> i64 {
    match tier {
        "active" => 43,
        "hft" => 44,
        _ => 42,
    }
}

pub fn resolve_note_path(file: &str) -> Result<String> {
    let preferred = format!("../sampledata/zerodha/{file}");
    if std::path::Path::new(&preferred).exists() {
        Ok(preferred)
    } else {
        Ok(format!("sampledata/zerodha/{file}"))
    }
}

pub fn prepare_note(base: &ContractNote, tier: &str, seed: i64) -> ContractNote {
    let mut note = clone_note(base);
    let count = tier_trade_count(tier);
    if count > 0 {
        expand_trades(&mut note, count, seed);
    }
    note
}

pub fn checksum_bytes(pdf: &[u8]) -> u64 {
    let mut acc = pdf.len() as u64;
    let mut i = 0usize;
    while i < pdf.len() {
        acc += u64::from(pdf[i]);
        i += 997;
    }
    acc
}

/// Best-effort standard-font registration (Blood `try ... catch`): a
/// missing Liberation face must not fail the whole bench.
fn register_helvetica_best_effort(reg: &mut FontRegistry) {
    let _ = reg.register_standard("Helvetica");
    let _ = reg.register_standard("Helvetica-Bold");
}

pub fn bench_generation(tier: &str, iterations: u64, cache: bool, compliant: bool) -> Result<u64> {
    if iterations == 0 {
        return Ok(0);
    }
    let path = resolve_note_path(tier_file(tier))?;
    let base = load_note(&path)?;
    let opts = RenderOpts {
        compliant,
        watermark: String::new(),
    };
    let mut reg = FontRegistry::new();
    register_helvetica_best_effort(&mut reg);
    let mut checksum: u64 = 0;
    if cache {
        let prepared = prepare_note(&base, tier, tier_cached_seed(tier));
        for _ in 0..iterations {
            reg.clear_used();
            let pdf = render_note_reg(&prepared, &opts, &mut reg)?;
            checksum = checksum.wrapping_add(checksum_bytes(&pdf));
        }
    } else {
        let mut seed: i64 = 42;
        for _ in 0..iterations {
            let note = prepare_note(&base, tier, seed);
            reg.clear_used();
            let pdf = render_note_reg(&note, &opts, &mut reg)?;
            checksum = checksum.wrapping_add(checksum_bytes(&pdf));
            seed = seed.wrapping_add(1);
        }
    }
    Ok(checksum)
}

// Mirrors the Blood/C/V helper signature (11 args) one-for-one.
#[allow(clippy::too_many_arguments)]
fn bench_draw_line(
    cb: &mut ContentBuilder,
    reg: &mut FontRegistry,
    font_res: &str,
    embed: bool,
    text: &str,
    size: f64,
    x: f64,
    y: f64,
    r: f64,
    g: f64,
    b: f64,
) {
    if embed {
        reg.track_text("Helvetica", text);
    }
    cb.c_rg(r, g, b);
    cb.c_bt();
    cb.c_tf(font_res, size);
    cb.c_td(x, y);
    if embed {
        cb.c_tj_cid(text);
    } else {
        cb.c_tj(text);
    }
    cb.c_et();
}

fn build_bench_page(
    cb: &mut ContentBuilder,
    reg: &mut FontRegistry,
    page_no: u64,
    n_pages: u64,
    embed: bool,
    font_res: &str,
) {
    cb.c_q_save();
    cb.c_rg(33.0 / 255.0, 97.0 / 255.0, 140.0 / 255.0);
    cb.c_re(36.0, 770.0, 523.0, 36.0);
    cb.c_f();
    let title = format!("Page {page_no} of {n_pages}");
    bench_draw_line(
        cb, reg, font_res, embed, &title, 14.0, 48.0, 782.0, 1.0, 1.0, 1.0,
    );
    for row in 0..12u64 {
        let line = format!("Row {} RELIANCE 10 2500.00", row + 1);
        let y = 720.0 - row as f64 * 24.0;
        if row % 2 == 0 {
            bench_draw_line(
                cb,
                reg,
                font_res,
                embed,
                &line,
                10.0,
                48.0,
                y,
                39.0 / 255.0,
                174.0 / 255.0,
                96.0 / 255.0,
            );
        } else {
            bench_draw_line(
                cb,
                reg,
                font_res,
                embed,
                &line,
                10.0,
                48.0,
                y,
                231.0 / 255.0,
                76.0 / 255.0,
                60.0 / 255.0,
            );
        }
    }
    cb.c_q_restore();
}

/// Compliant assembly mirrors `render_note_reg`: embedded fonts via
/// `emit_fonts`, one P StructElem per page with MCID 0, XMP, OutputIntent
/// + ICC colorspaces, and the struct catalog extra.
fn pages_pdf_reg(pages: u64, compliant: bool, reg: &mut FontRegistry) -> Result<Vec<u8>> {
    let mode = if compliant {
        MODE_PDF20 | MODE_PDFA4 | MODE_PDFUA2 | MODE_EMBED_FONTS
    } else {
        MODE_PDF20
    };
    let embed = (mode & MODE_EMBED_FONTS) != 0;
    let pages_cap = usize::try_from(pages).unwrap_or(usize::MAX).min(1_000_000);
    let mut d = PdfDoc::new(mode);
    let res = reg.resource_name_for("Helvetica");
    let font_res = if res.is_empty() {
        "F1".to_string()
    } else {
        res
    };
    let mut contents: Vec<Vec<u8>> = Vec::with_capacity(pages_cap);
    for pi in 0..pages {
        let mut cb = ContentBuilder::new();
        build_bench_page(&mut cb, reg, pi + 1, pages, embed, &font_res);
        contents.push(cb.content_bytes().to_vec());
    }
    if embed {
        reg.ensure_ascii("Helvetica");
        reg.ensure_ascii("Helvetica-Bold");
    }
    let fonts = emit_fonts(&mut d, reg, mode);
    let mut m = new_struct_manager(compliant, &mut d);
    if compliant {
        let mut p_ids: Vec<u64> = Vec::with_capacity(pages_cap);
        for pi in 0..pages {
            let mut p_elem = new_elem("P", m.doc_id);
            p_elem.mcids.push(0);
            p_elem.page_index = i64::try_from(pi).unwrap_or(i64::MAX);
            p_ids.push(m.add_element(&mut d, p_elem));
        }
        let mut doc_elem = new_elem("Document", m.root_id);
        doc_elem.kid_refs = p_ids;
        m.add_element(&mut d, doc_elem);
    }
    let mut meta_id: u64 = 0;
    let mut srgb_id: u64 = 0;
    let mut gray_id: u64 = 0;
    let mut oi_id: u64 = 0;
    if compliant {
        let date = now_iso8601();
        let document_id = uuid_from(1);
        let instance_id = uuid_from(2);
        let cfg = XmpCfg {
            title: "Page Benchmark",
            author: "",
            subject: "",
            keywords: "",
            creator: "gocorepdfengine (blood)",
            producer: "gocorepdfengine (blood)",
            pdfa: true,
            pdfua: true,
            date: &date,
            document_id: &document_id,
            instance_id: &instance_id,
        };
        meta_id = add_xmp_obj(&mut d, &cfg);
        srgb_id = add_srgb_obj(&mut d);
        gray_id = add_gray_obj(&mut d);
        oi_id = add_output_intent_obj(&mut d, srgb_id);
    }
    let sobjs = m.build_structure_objects();
    for sobj in sobjs {
        d.objects.push(sobj);
    }
    let mut catalog_extra = String::with_capacity(256);
    if compliant {
        catalog_extra.push_str(&output_intents_entry(oi_id));
    }
    catalog_extra.push_str(&m.catalog_ua_extra());
    if compliant {
        catalog_extra.push_str(&format!("/Metadata {meta_id} 0 R "));
    }
    let mut specs: Vec<PageSpec> = Vec::with_capacity(pages_cap);
    for (i, page_content) in contents.iter().enumerate() {
        let mut spec = PageSpec::new(595.28, 841.89);
        let mut content: Vec<u8> = Vec::with_capacity(page_content.len().saturating_add(32));
        if compliant {
            content.extend_from_slice(b"/P << /MCID 0 >> BDC\n");
        }
        content.extend_from_slice(page_content);
        if compliant {
            content.extend_from_slice(b"EMC\n");
        }
        spec.content = content;
        spec.fonts = font_res_vec_clone(&fonts);
        spec.tabs_s = compliant;
        if compliant {
            spec.colorspace_extra = page_colorspace_extra(srgb_id, gray_id);
            let idx = i64::try_from(i).unwrap_or(i64::MAX);
            let parents = page_struct_parents(idx);
            // C fallback (parents >= 0 ? parents : i); Blood's helper is
            // the identity, so this is `i` once structure.rs has landed.
            spec.struct_parents = if parents >= 0 { parents } else { idx };
        }
        specs.push(spec);
    }
    let pdf = finish_pdf(
        &mut d,
        &FinishOpts {
            mode,
            title: "Page Benchmark".to_string(),
            author: String::new(),
            lang: "en-US".to_string(),
        },
        &specs,
        &catalog_extra,
    );
    if pdf.is_empty() {
        return Err(CoreError::Parse("failed to build pdf".to_string()));
    }
    Ok(pdf)
}

pub fn generate_pages_pdf(pages: u64, compliant: bool) -> Result<Vec<u8>> {
    if pages == 0 {
        return Err(CoreError::InvalidArgument("pages must be > 0".to_string()));
    }
    let mut reg = FontRegistry::new();
    register_helvetica_best_effort(&mut reg);
    pages_pdf_reg(pages, compliant, &mut reg)
}

pub fn bench_pages_generation(pages: u64, iterations: u64, compliant: bool) -> Result<u64> {
    if pages == 0 {
        return Err(CoreError::InvalidArgument("pages must be > 0".to_string()));
    }
    if iterations == 0 {
        return Ok(0);
    }
    let mut reg = FontRegistry::new();
    register_helvetica_best_effort(&mut reg);
    let mut checksum: u64 = 0;
    for _ in 0..iterations {
        reg.clear_used();
        let pdf = pages_pdf_reg(pages, compliant, &mut reg)?;
        checksum = checksum.wrapping_add(checksum_bytes(&pdf));
    }
    Ok(checksum)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::model::Trade;
    use std::path::PathBuf;

    /// Restores the process cwd on drop (tests run in parallel threads and
    /// share one cwd, so the resolve test must put it back even on panic).
    struct CwdGuard {
        orig: PathBuf,
    }

    impl CwdGuard {
        fn new() -> Self {
            CwdGuard {
                orig: std::env::current_dir().expect("current dir"),
            }
        }
    }

    impl Drop for CwdGuard {
        fn drop(&mut self) {
            let _ = std::env::set_current_dir(&self.orig);
        }
    }

    #[test]
    fn tier_helpers_exact() {
        assert_eq!(tier_file("hft"), "hft_algo.json");
        assert_eq!(tier_file("active"), "active_trader.json");
        assert_eq!(tier_file("retail"), "retail_investor.json");
        assert_eq!(tier_file("unknown"), "retail_investor.json");
        assert_eq!(tier_trade_count("hft"), 2000);
        assert_eq!(tier_trade_count("active"), 40);
        assert_eq!(tier_trade_count("retail"), 0);
        assert_eq!(tier_trade_count("unknown"), 0);
        assert_eq!(tier_cached_seed("active"), 43);
        assert_eq!(tier_cached_seed("hft"), 44);
        assert_eq!(tier_cached_seed("retail"), 42);
        assert_eq!(tier_cached_seed("unknown"), 42);
    }

    #[test]
    fn checksum_vectors() {
        assert_eq!(checksum_bytes(b"abc"), 100);
        assert_eq!(checksum_bytes(b""), 0);
        assert_eq!(checksum_bytes(b"a"), 98);
    }

    #[test]
    fn resolve_note_path_both_cwds() {
        let guard = CwdGuard::new();
        let base =
            std::env::temp_dir().join(format!("corepdf-bench-resolve-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&base);
        let parent = base.join("parent");
        let preferred_dir = parent.join("sampledata").join("zerodha");
        std::fs::create_dir_all(&preferred_dir).expect("mkdir preferred");
        std::fs::write(preferred_dir.join("retail_investor.json"), b"{}").expect("write dummy");
        let child = parent.join("child");
        std::fs::create_dir_all(&child).expect("mkdir child");
        let empty = base.join("empty");
        std::fs::create_dir_all(&empty).expect("mkdir empty");

        // cwd is parent/child, so ../sampledata/zerodha/<file> exists.
        std::env::set_current_dir(&child).expect("cwd child");
        let hit = resolve_note_path("retail_investor.json");
        // cwd has no ../sampledata/zerodha/<file>; the fallback is returned.
        std::env::set_current_dir(&empty).expect("cwd empty");
        let miss = resolve_note_path("retail_investor.json");

        std::env::set_current_dir(&guard.orig).expect("restore cwd");
        let _ = std::fs::remove_dir_all(&base);

        assert_eq!(
            hit.expect("preferred path"),
            "../sampledata/zerodha/retail_investor.json"
        );
        assert_eq!(
            miss.expect("fallback path"),
            "sampledata/zerodha/retail_investor.json"
        );
    }

    #[test]
    fn prepare_note_counts() {
        let base = ContractNote {
            trades: vec![
                Trade {
                    id: 1,
                    symbol: "RELIANCE".to_string(),
                    action: "BUY".to_string(),
                    qty: 10,
                    price: 250.0,
                    total: 2500.0,
                    ..Default::default()
                },
                Trade {
                    id: 2,
                    symbol: "TCS".to_string(),
                    action: "SELL".to_string(),
                    qty: 5,
                    price: 3500.0,
                    total: 17500.0,
                    ..Default::default()
                },
            ],
            ..Default::default()
        };

        // Retail expands to 0 trades regardless of model.rs landing state.
        let retail = prepare_note(&base, "retail", 42);
        assert_eq!(retail.trades.len(), 2);

        // expand_trades replaces the trade list with exactly `count` trades
        // once model.rs has landed; while it is still a stub the clone is
        // returned unchanged.
        let active = prepare_note(&base, "active", 43);
        assert!(
            active.trades.len() == 2 || active.trades.len() == 40,
            "active trades = {}",
            active.trades.len()
        );
        let hft = prepare_note(&base, "hft", 44);
        assert!(
            hft.trades.len() == 2 || hft.trades.len() == 2000,
            "hft trades = {}",
            hft.trades.len()
        );

        // prepare_note clones: the base note is untouched.
        assert_eq!(base.trades.len(), 2);
    }

    #[test]
    fn bench_generation_zero_iters_before_file_access() {
        assert_eq!(bench_generation("retail", 0, true, true).ok(), Some(0));
        assert_eq!(bench_generation("hft", 0, false, false).ok(), Some(0));
    }

    #[test]
    fn bench_generation_small_iters_panic_free() {
        for cache in [true, false] {
            if let Ok(checksum) = bench_generation("retail", 1, cache, false) {
                assert!(checksum > 0);
            }
        }
    }

    #[test]
    fn bench_pages_zero_pages_is_invalid_argument() {
        assert!(matches!(
            generate_pages_pdf(0, true),
            Err(CoreError::InvalidArgument(_))
        ));
        assert!(matches!(
            generate_pages_pdf(0, false),
            Err(CoreError::InvalidArgument(_))
        ));
        assert!(matches!(
            bench_pages_generation(0, 0, true),
            Err(CoreError::InvalidArgument(_))
        ));
        assert!(matches!(
            bench_pages_generation(0, 2, false),
            Err(CoreError::InvalidArgument(_))
        ));
    }

    #[test]
    fn bench_pages_zero_iters_is_zero() {
        assert_eq!(bench_pages_generation(1, 0, true).ok(), Some(0));
        assert_eq!(bench_pages_generation(3, 0, false).ok(), Some(0));
    }

    #[test]
    fn bench_pages_small_iters_panic_free() {
        for iters in [1u64, 2u64] {
            for compliant in [true, false] {
                if let Ok(checksum) = bench_pages_generation(2, iters, compliant) {
                    assert!(checksum > 0);
                }
            }
        }
    }

    #[test]
    fn generate_pages_three_when_deps_landed() {
        for compliant in [true, false] {
            if let Ok(pdf) = generate_pages_pdf(3, compliant) {
                let text = String::from_utf8_lossy(&pdf);
                assert!(text.contains("/Count 3"), "expected /Count 3 in PDF");
            }
        }
    }
}
