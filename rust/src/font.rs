//! TTF parsing/subsetting + registry (Blood `font.blood`).
//!
//! Bounds/overflow-checked sfnt parser (format 12 cmap preferred, format 4
//! fallback) feeding a registry with parallel arrays that always stay the
//! same length, a register-standard reuse guard, hash-set glyph tracking,
//! and per-face compressed-font / CIDToGIDMap caches (Blood optimizations
//! B1-B7 from CONTRACT.md). Corrupt input returns `CoreError::Parse`.

use crate::types::{CoreError, PdfDoc, Result, MODE_EMBED_FONTS};
use flate2::write::ZlibEncoder;
use flate2::Compression;
use std::collections::{HashMap, HashSet};
use std::io::Write;
use std::path::Path;

#[derive(Debug, Clone, Default)]
pub struct FontFace {
    pub name: String,
    pub units_per_em: u64,
    pub ascent: i64,
    pub descent: i64,
    pub bbox_xmin: i64,
    pub bbox_ymin: i64,
    pub bbox_xmax: i64,
    pub bbox_ymax: i64,
    pub italic_angle: i64,
    pub cap_height: i64,
    pub stem_v: u64,
    pub flags: u64,
    pub num_glyphs: u64,
    /// Keyed by glyph id, values already scaled to a 1000-unit em.
    pub widths: HashMap<u32, u64>,
    /// Keyed by codepoint, values are glyph ids.
    pub cmap: HashMap<u32, u32>,
    pub raw: Vec<u8>,
}

/// Registry caches parsed faces, per-face compressed font bytes and
/// CIDToGIDMaps across documents (bench path reuses one registry;
/// `clear_used` resets only usage tracking). Parallel arrays stay the
/// same length as `faces` at all times.
#[derive(Debug, Default)]
pub struct FontRegistry {
    pub faces: Vec<FontFace>,
    pub res_names: Vec<String>,
    pub used: Vec<Vec<u32>>,
    pub used_sets: Vec<HashSet<u32>>,
    pub counter: u64,
    pub compressed: Vec<Vec<u8>>,
    pub cidmaps: Vec<Vec<u8>>,
}

/// Hard cap on expanded cmap entries (C port `MAX_CMAP_ENTRIES`): a mutated
/// group/segment count errors instead of looping or allocating without bound.
const MAX_CMAP_ENTRIES: u64 = 1_048_576;
/// Blood per-group span cap for cmap format 12.
const MAX_CMAP12_SPAN: u64 = 700_000;

const LIBERATION_DIRS: [&str; 7] = [
    "/usr/share/fonts/truetype/liberation/",
    "/usr/share/fonts/truetype/",
    "/usr/share/fonts/liberation/",
    "/usr/share/fonts/",
    "/usr/local/share/fonts/truetype/liberation/",
    "/usr/local/share/fonts/truetype/",
    "/usr/local/share/fonts/",
];

fn parse_err(msg: &str) -> CoreError {
    CoreError::Parse(msg.to_string())
}

fn checked_off(base: usize, add: usize) -> Result<usize> {
    base.checked_add(add)
        .ok_or_else(|| parse_err("table offset overflow"))
}

/// Big-endian u16 read; 0 when out of bounds (callers validate lengths).
fn rd16(data: &[u8], off: usize) -> u64 {
    if let (Some(&hi), Some(&lo)) = (data.get(off), off.checked_add(1).and_then(|o| data.get(o))) {
        (u64::from(hi) << 8) | u64::from(lo)
    } else {
        0
    }
}

/// Big-endian u32 read; 0 when out of bounds (callers validate lengths).
fn rd32(data: &[u8], off: usize) -> u64 {
    let byte = |i: usize| {
        off.checked_add(i)
            .and_then(|o| data.get(o))
            .copied()
            .unwrap_or(0)
    };
    if off.checked_add(4).is_none_or(|end| end > data.len()) {
        return 0;
    }
    (u64::from(byte(0)) << 24)
        | (u64::from(byte(1)) << 16)
        | (u64::from(byte(2)) << 8)
        | u64::from(byte(3))
}

fn rdi16(data: &[u8], off: usize) -> i64 {
    let v = rd16(data, off);
    if v >= 32768 {
        i64::try_from(v).unwrap_or(65535) - 65536
    } else {
        i64::try_from(v).unwrap_or(32767)
    }
}

/// Find a table in the sfnt directory. Returns None when absent, or when the
/// directory entry / declared extent runs past the end of the file.
fn find_table(data: &[u8], tag: &[u8; 4]) -> Option<(usize, usize)> {
    if data.len() < 12 {
        return None;
    }
    let num = usize::try_from(rd16(data, 4)).ok()?;
    for i in 0..num {
        let dir = i.checked_mul(16)?.checked_add(12)?;
        if dir > data.len() || data.len() - dir < 16 {
            return None;
        }
        if data.get(dir..dir + 4) == Some(tag.as_slice()) {
            let off = usize::try_from(rd32(data, dir + 8)).ok()?;
            let ln = usize::try_from(rd32(data, dir + 12)).ok()?;
            if off > data.len() || ln > data.len() - off {
                return None;
            }
            return Some((off, ln));
        }
    }
    None
}

/// (v * 1000) / upem, truncating toward zero, without overflow.
fn scale1000(v: i64, upe: u64) -> i64 {
    if upe == 0 {
        return v;
    }
    let r = (i128::from(v) * 1000) / i128::from(upe);
    i64::try_from(r.clamp(i128::from(i64::MIN), i128::from(i64::MAX))).unwrap_or(0)
}

fn mod65536_i64(g: i64) -> u32 {
    u32::try_from(g.rem_euclid(65536)).unwrap_or(0)
}

/// Push the low 16 bits as four uppercase hex digits (same output as
/// `format!("{:04X}", v & 0xFFFF)`) without a temporary String; the
/// ToUnicode loop calls this twice per used codepoint per document.
fn push_hex4(s: &mut String, v: u32) {
    const HEX: &[u8; 16] = b"0123456789ABCDEF";
    for shift in [12, 8, 4, 0] {
        let nibble = ((v >> shift) & 0xF) as usize;
        let digit = HEX.get(nibble).copied().unwrap_or(b'0');
        s.push(char::from(digit));
    }
}

fn sorted_used(used: &[u32]) -> Vec<u32> {
    let mut sorted = used.to_vec();
    sorted.sort_unstable();
    sorted.dedup();
    sorted
}

fn pdf_name(s: &str) -> String {
    if s.is_empty() {
        return "Helvetica".to_string();
    }
    let mut out = String::with_capacity(s.len());
    for b in s.bytes() {
        let bad = !(33..127).contains(&b)
            || matches!(
                b,
                b'#' | b'%' | b'(' | b')' | b'/' | b'<' | b'>' | b'[' | b']' | b'{' | b'}'
            );
        out.push(if bad { '_' } else { char::from(b) });
    }
    if out.is_empty() {
        "Helvetica".to_string()
    } else {
        out
    }
}

fn standard_basefont(name: &str) -> String {
    let serif = name.contains("Serif") || name.contains("Times");
    let mono = name.contains("Mono") || name.contains("Courier");
    let bold = name.contains("Bold");
    let ital = name.contains("Italic") || name.contains("Oblique");
    if serif {
        return match (bold, ital) {
            (true, true) => "Times-BoldItalic".to_string(),
            (true, false) => "Times-Bold".to_string(),
            (false, true) => "Times-Italic".to_string(),
            (false, false) => "Times-Roman".to_string(),
        };
    }
    let base = if mono { "Courier" } else { "Helvetica" };
    match (bold, ital) {
        (true, true) => format!("{base}-BoldOblique"),
        (true, false) => format!("{base}-Bold"),
        (false, true) => format!("{base}-Oblique"),
        (false, false) => base.to_string(),
    }
}

fn liberation_name(logical: &str) -> String {
    let fam = if logical.contains("Times") || logical.contains("Serif") {
        "Serif"
    } else if logical.contains("Courier") || logical.contains("Mono") {
        "Mono"
    } else {
        "Sans"
    };
    let bold = logical.contains("Bold");
    let ital = logical.contains("Italic") || logical.contains("Oblique");
    let suffix = match (bold, ital) {
        (true, true) => "BoldItalic",
        (true, false) => "Bold",
        (false, true) => "Italic",
        (false, false) => "Regular",
    };
    format!("Liberation{fam}-{suffix}")
}

fn is_standard_logical(s: &str) -> bool {
    s.starts_with("Helvetica") || s.starts_with("Times") || s.starts_with("Courier")
}

fn stem_v_for(name: &str, stem: u64) -> u64 {
    if stem != 0 {
        stem
    } else if name.contains("Bold") {
        85
    } else {
        50
    }
}

fn default_width(face: &FontFace) -> u64 {
    face.widths.get(&0).copied().unwrap_or(1000)
}

fn find_face(reg: &FontRegistry, font: &str) -> Option<usize> {
    let standard = is_standard_logical(font);
    let lib_name = if standard {
        Some(liberation_name(font))
    } else {
        None
    };
    for (i, face) in reg.faces.iter().enumerate() {
        let rname = reg.res_names.get(i).map(String::as_str).unwrap_or("");
        if face.name == font || rname == font {
            return Some(i);
        }
        if standard {
            if lib_name.as_deref() == Some(face.name.as_str()) {
                return Some(i);
            }
            if standard_basefont(&face.name) == font {
                return Some(i);
            }
        }
    }
    None
}

/// Pad every parallel array to at least `idx + 1` entries (hand-built
/// registries may be short); keeps the same-length invariant in emit paths.
fn pad_parallel(reg: &mut FontRegistry, idx: usize) {
    while reg.res_names.len() <= idx {
        let n = reg.res_names.len() + 1;
        reg.res_names.push(format!("F{n}"));
    }
    while reg.used.len() <= idx {
        reg.used.push(Vec::new());
    }
    while reg.used_sets.len() <= idx {
        reg.used_sets.push(HashSet::new());
    }
    while reg.compressed.len() <= idx {
        reg.compressed.push(Vec::new());
    }
    while reg.cidmaps.len() <= idx {
        reg.cidmaps.push(Vec::new());
    }
}

/// Locate the best cmap subtable of the wanted format (Blood scoring). A
/// record count that does not fit in the cmap table yields None outright
/// instead of being looped over.
fn cmap_subtable(
    data: &[u8],
    cmap_off: usize,
    cmap_len: usize,
    want_format: u64,
) -> Option<(usize, usize)> {
    if cmap_off > data.len() || cmap_len > data.len() - cmap_off {
        return None;
    }
    if cmap_len < 4 {
        return None;
    }
    let num = usize::try_from(rd16(data, cmap_off + 2)).ok()?;
    if num > (cmap_len - 4) / 8 {
        return None;
    }
    let mut best_score: u64 = 0;
    let mut best: Option<(usize, usize)> = None;
    for i in 0..num {
        let rel_rec = 4usize.checked_add(i.checked_mul(8)?)?;
        if rel_rec > cmap_len || cmap_len - rel_rec < 8 {
            break;
        }
        let rec = cmap_off + rel_rec;
        let plat = rd16(data, rec);
        let enc = rd16(data, rec + 2);
        let rel = usize::try_from(rd32(data, rec + 4)).ok()?;
        if rel > cmap_len || cmap_len - rel < 2 {
            continue;
        }
        let sub = cmap_off + rel;
        if rd16(data, sub) != want_format {
            continue;
        }
        let score: u64 = if plat == 3 && enc == 10 {
            40
        } else if plat == 3 && enc == 1 {
            35
        } else if plat == 0 {
            30
        } else if plat == 3 {
            20
        } else {
            10
        };
        if score <= best_score {
            continue;
        }
        best_score = score;
        let raw_len: usize = if want_format == 12 {
            if cmap_len - rel >= 8 {
                usize::try_from(rd32(data, sub + 4)).unwrap_or(0)
            } else {
                0
            }
        } else if cmap_len - rel >= 4 {
            usize::try_from(rd16(data, sub + 2)).unwrap_or(0)
        } else {
            0
        };
        let avail = cmap_len - rel;
        best = Some((sub, raw_len.min(avail)));
    }
    best.filter(|&(_, ln)| ln > 0)
}

fn parse_cmap12(data: &[u8], off: usize, ln: usize, cmap: &mut HashMap<u32, u32>) -> Result<bool> {
    if off > data.len() || ln > data.len() - off {
        return Err(parse_err("cmap12 subtable out of bounds"));
    }
    if ln < 16 {
        return Ok(false);
    }
    let groups = rd32(data, off + 12);
    // Entry-count cap: groups claiming more records than fit in the
    // subtable are a corrupt count; error instead of looping.
    if groups > u64::try_from((ln - 16) / 12).unwrap_or(u64::MAX) {
        return Err(parse_err("cmap12 group count exceeds subtable"));
    }
    let groups = usize::try_from(groups).map_err(|_| parse_err("cmap12 group count overflow"))?;
    let end = checked_off(off, ln)?;
    let mut inserted = false;
    let mut total: u64 = 0;
    for i in 0..groups {
        let rel = 16usize
            .checked_add(
                i.checked_mul(12)
                    .ok_or_else(|| parse_err("cmap12 offset overflow"))?,
            )
            .ok_or_else(|| parse_err("cmap12 offset overflow"))?;
        let goff = checked_off(off, rel)?;
        if goff > end || end - goff < 12 {
            break;
        }
        let start = rd32(data, goff);
        let endc = rd32(data, goff + 4);
        let sgid = rd32(data, goff + 8);
        if endc >= start && endc - start <= MAX_CMAP12_SPAN {
            let span = endc - start + 1;
            total = total
                .checked_add(span)
                .ok_or_else(|| parse_err("cmap12 entry count overflow"))?;
            if total > MAX_CMAP_ENTRIES {
                return Err(parse_err("cmap12 entry count exceeds cap"));
            }
            let mut c = start;
            loop {
                let gm = (sgid + (c - start)) & 0xFFFF;
                if gm != 0 {
                    let key =
                        u32::try_from(c).map_err(|_| parse_err("cmap12 codepoint overflow"))?;
                    let val = u32::try_from(gm).map_err(|_| parse_err("cmap12 glyph overflow"))?;
                    cmap.insert(key, val);
                    inserted = true;
                }
                if c == endc {
                    break;
                }
                c += 1;
            }
        }
    }
    Ok(inserted)
}

fn parse_cmap4(data: &[u8], off: usize, ln: usize, cmap: &mut HashMap<u32, u32>) -> Result<bool> {
    if off > data.len() || ln > data.len() - off {
        return Err(parse_err("cmap4 subtable out of bounds"));
    }
    if ln < 14 {
        return Ok(false);
    }
    let seg = rd16(data, off + 6) / 2;
    if seg == 0 {
        return Ok(false);
    }
    // Segment-loop cap: the four segment arrays must fit in the subtable.
    let need = 16u64
        .checked_add(
            seg.checked_mul(8)
                .ok_or_else(|| parse_err("cmap4 size overflow"))?,
        )
        .ok_or_else(|| parse_err("cmap4 size overflow"))?;
    if u64::try_from(ln).unwrap_or(0) < need {
        return Err(parse_err("cmap4 segment count exceeds subtable"));
    }
    let seg = usize::try_from(seg).map_err(|_| parse_err("cmap4 segment count overflow"))?;
    let sub_end = checked_off(off, ln)?;
    let mut inserted = false;
    let mut total: u64 = 0;
    for si in 0..seg {
        let rel = |base: usize| -> Result<usize> {
            base.checked_add(
                si.checked_mul(2)
                    .ok_or_else(|| parse_err("cmap4 offset overflow"))?,
            )
            .ok_or_else(|| parse_err("cmap4 offset overflow"))
        };
        let end_off = checked_off(off, rel(14)?)?;
        let start_off = checked_off(off, rel(16 + seg * 2)?)?;
        let delta_off = checked_off(off, rel(16 + seg * 4)?)?;
        let range_entry = checked_off(off, rel(16 + seg * 6)?)?;
        let startc = rd16(data, start_off);
        let endc = rd16(data, end_off);
        let delta = rdi16(data, delta_off);
        let ro = rd16(data, range_entry);
        if startc != 65535 && endc != 65535 && startc <= endc {
            let span = endc - startc + 1;
            total = total
                .checked_add(span)
                .ok_or_else(|| parse_err("cmap4 entry count overflow"))?;
            if total > MAX_CMAP_ENTRIES {
                return Err(parse_err("cmap4 entry count exceeds cap"));
            }
            let mut c = startc;
            loop {
                let mut gid = mod65536_i64(i64::try_from(c).unwrap_or(0) + delta);
                if ro != 0 {
                    let goff64 = u64::try_from(range_entry)
                        .unwrap_or(0)
                        .checked_add(ro)
                        .and_then(|g| g.checked_add((c - startc) * 2));
                    let in_bounds = goff64
                        .and_then(|g| usize::try_from(g).ok())
                        .is_some_and(|goff| goff <= sub_end && sub_end - goff >= 2);
                    if in_bounds {
                        let goff = usize::try_from(goff64.unwrap_or(0)).unwrap_or(0);
                        let g0 = rd16(data, goff);
                        gid = if g0 != 0 {
                            mod65536_i64(i64::try_from(g0).unwrap_or(0) + delta)
                        } else {
                            0
                        };
                    } else {
                        gid = 0;
                    }
                }
                if gid != 0 {
                    let key =
                        u32::try_from(c).map_err(|_| parse_err("cmap4 codepoint overflow"))?;
                    cmap.insert(key, gid);
                    inserted = true;
                }
                if c == endc {
                    break;
                }
                c += 1;
            }
        }
    }
    Ok(inserted)
}

impl FontRegistry {
    pub fn new() -> Self {
        FontRegistry::default()
    }

    pub fn register_face(&mut self, face: FontFace) -> u64 {
        let idx = self.counter;
        self.counter = self.counter.wrapping_add(1);
        self.res_names.push(format!("F{}", self.counter));
        self.used.push(Vec::new());
        self.used_sets.push(HashSet::new());
        self.compressed.push(Vec::new());
        self.cidmaps.push(Vec::new());
        self.faces.push(face);
        idx
    }

    pub fn register_standard(&mut self, logical: &str) -> Result<u64> {
        let resolved = liberation_name(logical);
        // Reuse guard: an already-registered Liberation face is returned
        // without re-reading or re-parsing the TTF.
        for (i, face) in self.faces.iter().enumerate() {
            if face.name == resolved {
                return Ok(u64::try_from(i).unwrap_or(u64::MAX));
            }
        }
        let path = liberation_path(logical);
        let face = font_from_path(&resolved, &path)?;
        Ok(self.register_face(face))
    }

    pub fn track_text(&mut self, font: &str, text: &str) {
        let Some(idx) = find_face(self, font) else {
            return;
        };
        for ch in text.chars() {
            track_cp(self, idx, ch as u32);
        }
    }

    pub fn ensure_ascii(&mut self, font: &str) {
        let Some(idx) = find_face(self, font) else {
            return;
        };
        for cp in 32..=126u32 {
            track_cp(self, idx, cp);
        }
    }

    pub fn clear_used(&mut self) {
        // Resets ONLY usage; faces and compressed/cidmap caches persist.
        // Both arrays are cleared independently so a hand-truncated
        // `used` cannot leave stale membership in `used_sets` (which
        // would then suppress re-tracking after lengths are restored).
        for u in &mut self.used {
            u.clear();
        }
        for s in &mut self.used_sets {
            s.clear();
        }
    }

    pub fn resource_name_for(&self, font: &str) -> String {
        let Some(idx) = find_face(self, font) else {
            return String::new();
        };
        self.res_names.get(idx).cloned().unwrap_or_default()
    }

    pub fn face_count(&self) -> u64 {
        u64::try_from(self.faces.len()).unwrap_or(u64::MAX)
    }
}

/// Hash-set membership check before appending (insertion order preserved).
fn track_cp(reg: &mut FontRegistry, idx: usize, cp: u32) {
    if idx >= reg.used.len() {
        return;
    }
    if idx < reg.used_sets.len() {
        if reg.used_sets[idx].insert(cp) {
            reg.used[idx].push(cp);
        }
    } else if !reg.used[idx].contains(&cp) {
        reg.used[idx].push(cp);
    }
}

pub fn font_from_bytes(name: &str, data: &[u8]) -> Result<FontFace> {
    if data.len() < 12 {
        return Err(parse_err("font data too short"));
    }
    let sfv = rd32(data, 0);
    if sfv != 0x0001_0000 && sfv != 0x4F54_544F {
        return Err(parse_err("unsupported sfnt version"));
    }
    // Table directory validation: the directory itself must fit.
    let num_tables = rd16(data, 4);
    if num_tables > u64::try_from((data.len() - 12) / 16).unwrap_or(0) {
        return Err(parse_err("truncated table directory"));
    }
    let (head_off, head_len) =
        find_table(data, b"head").ok_or_else(|| parse_err("missing or short head table"))?;
    if head_len < 54 {
        return Err(parse_err("missing or short head table"));
    }
    let units_per_em = rd16(data, checked_off(head_off, 18)?);
    if units_per_em == 0 {
        return Err(parse_err("zero units_per_em"));
    }
    let bbox_xmin = rdi16(data, checked_off(head_off, 36)?);
    let bbox_ymin = rdi16(data, checked_off(head_off, 38)?);
    let bbox_xmax = rdi16(data, checked_off(head_off, 40)?);
    let bbox_ymax = rdi16(data, checked_off(head_off, 42)?);

    let (maxp_off, maxp_len) =
        find_table(data, b"maxp").ok_or_else(|| parse_err("missing or short maxp table"))?;
    if maxp_len < 6 {
        return Err(parse_err("missing or short maxp table"));
    }
    let num_glyphs = rd16(data, checked_off(maxp_off, 4)?);

    let (hhea_off, hhea_len) =
        find_table(data, b"hhea").ok_or_else(|| parse_err("missing or short hhea table"))?;
    if hhea_len < 36 {
        return Err(parse_err("missing or short hhea table"));
    }
    let ascent = rdi16(data, checked_off(hhea_off, 4)?);
    let descent = rdi16(data, checked_off(hhea_off, 6)?);
    let num_h_metrics = rd16(data, checked_off(hhea_off, 34)?);

    let (hmtx_off, hmtx_len) =
        find_table(data, b"hmtx").ok_or_else(|| parse_err("missing or short hmtx table"))?;
    if hmtx_len < 2 {
        return Err(parse_err("missing or short hmtx table"));
    }

    let num_glyphs_usize =
        usize::try_from(num_glyphs).map_err(|_| parse_err("num_glyphs overflow"))?;
    let mut widths: HashMap<u32, u64> = HashMap::with_capacity(num_glyphs_usize);
    let num_h = if num_h_metrics == 0 {
        num_glyphs
    } else {
        num_h_metrics
    };
    let hmtx_end = checked_off(hmtx_off, hmtx_len)?;
    let mut last_adv: u64 = 0;
    for gi in 0..num_glyphs_usize {
        let mut adv = last_adv;
        if u64::try_from(gi).unwrap_or(0) < num_h {
            let rel = gi
                .checked_mul(4)
                .ok_or_else(|| parse_err("hmtx offset overflow"))?;
            let o = checked_off(hmtx_off, rel)?;
            if o <= hmtx_end && hmtx_end - o >= 2 {
                adv = rd16(data, o);
                last_adv = adv;
            }
        }
        let scaled = (adv * 1000 + units_per_em / 2) / units_per_em;
        let key = u32::try_from(gi).map_err(|_| parse_err("glyph id overflow"))?;
        widths.insert(key, scaled);
    }

    let (cmap_off, cmap_len) =
        find_table(data, b"cmap").ok_or_else(|| parse_err("missing or short cmap table"))?;
    if cmap_len < 4 {
        return Err(parse_err("missing or short cmap table"));
    }
    let mut cmap: HashMap<u32, u32> = HashMap::new();
    let mut got_cmap = false;
    if let Some((sub_off, sub_len)) = cmap_subtable(data, cmap_off, cmap_len, 12) {
        got_cmap = parse_cmap12(data, sub_off, sub_len, &mut cmap)?;
    }
    if !got_cmap {
        if let Some((sub_off, sub_len)) = cmap_subtable(data, cmap_off, cmap_len, 4) {
            let _ = parse_cmap4(data, sub_off, sub_len, &mut cmap)?;
        }
    }
    if cmap.is_empty() {
        return Err(parse_err("empty cmap"));
    }

    let mut cap_height: i64 = ascent.saturating_mul(7) / 10;
    let mut flags: u64 = 0;
    if let Some((os2_off, os2_len)) = find_table(data, b"OS/2") {
        if os2_len >= 86 {
            flags |= 4;
            let fssel = rd16(data, checked_off(os2_off, 62)?);
            if fssel & 1 != 0 {
                flags |= 1;
            }
            if fssel & 8 != 0 {
                flags |= 2;
            }
            if fssel & 32 != 0 {
                flags |= 32;
            }
            let ver = rd16(data, os2_off);
            if ver >= 2 && os2_len >= 90 {
                let capv = rdi16(data, checked_off(os2_off, 88)?);
                if capv > 0 {
                    cap_height = capv;
                }
            }
        }
    }
    let mut italic_angle: i64 = 0;
    if let Some((post_off, post_len)) = find_table(data, b"post") {
        if post_len >= 8 {
            italic_angle = rdi16(data, checked_off(post_off, 4)?);
        }
    }
    let stem_v = stem_v_for(name, 0);

    Ok(FontFace {
        name: name.to_string(),
        units_per_em,
        ascent,
        descent,
        bbox_xmin,
        bbox_ymin,
        bbox_xmax,
        bbox_ymax,
        italic_angle,
        cap_height,
        stem_v,
        flags,
        num_glyphs,
        widths,
        cmap,
        raw: data.to_vec(),
    })
}

pub fn font_from_path(name: &str, path: &str) -> Result<FontFace> {
    let data = std::fs::read(path)?;
    font_from_bytes(name, &data)
}

pub fn liberation_path(logical: &str) -> String {
    let file = format!("{}.ttf", liberation_name(logical));
    for dir in LIBERATION_DIRS {
        let candidate = format!("{dir}{file}");
        if Path::new(&candidate).exists() {
            return candidate;
        }
    }
    format!("{}{file}", LIBERATION_DIRS[0])
}

pub fn gid_for(face: &FontFace, cp: u64) -> u32 {
    match u32::try_from(cp) {
        Ok(k) => face.cmap.get(&k).copied().unwrap_or(0),
        Err(_) => 0,
    }
}

pub fn width1000(face: &FontFace, cp: u64) -> u64 {
    let gid = gid_for(face, cp);
    if let Some(&w) = face.widths.get(&gid) {
        return w;
    }
    if let Ok(k) = u32::try_from(cp) {
        if let Some(&w) = face.widths.get(&k) {
            return w;
        }
    }
    face.widths.get(&0).copied().unwrap_or(1000)
}

// Content streams emit codepoints as CIDs, so ToUnicode maps CID (=codepoint)
// to the same Unicode codepoint. Full embed uses a CIDToGIDMap stream below.
pub fn tounicode_cmap(_face: &FontFace, used: &[u32]) -> Vec<u8> {
    tounicode_cmap_bytes(used)
}

fn tounicode_cmap_bytes(used: &[u32]) -> Vec<u8> {
    let entries = sorted_used(used);
    let cap = entries
        .len()
        .saturating_mul(12)
        .saturating_add(256)
        .min(1_048_576);
    let mut s = String::with_capacity(cap);
    s.push_str("/CIDInit /ProcSet findresource begin\n");
    s.push_str("12 dict begin\n");
    s.push_str("begincmap\n");
    s.push_str("/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def\n");
    s.push_str("/CMapName /Adobe-Identity-UCS def\n");
    s.push_str("/CMapType 2 def\n");
    s.push_str("1 begincodespacerange\n");
    s.push_str("<0000> <FFFF>\n");
    s.push_str("endcodespacerange\n");
    let n = entries.iter().filter(|&&cp| cp <= 65535).count();
    if n > 0 {
        s.push_str(&format!("{n} beginbfchar\n"));
        for &cp in &entries {
            if cp <= 65535 {
                s.push('<');
                push_hex4(&mut s, cp);
                s.push_str("> <");
                push_hex4(&mut s, cp);
                s.push_str(">\n");
            }
        }
        s.push_str("endbfchar\n");
    }
    s.push_str("endcmap\n");
    s.push_str("CMapName currentdict /CMap defineresource pop\n");
    s.push_str("end\n");
    s.push_str("end\n");
    s.into_bytes()
}

pub fn cidtogidmap_bytes(face: &FontFace, max_cp: u64) -> Vec<u8> {
    build_cidmap(&face.cmap, max_cp)
}

/// One big-endian u16 per CID from 0 through max_cp inclusive. max_cp is
/// clamped to U+10FFFF so a huge max_cp cannot loop/allocate without bound.
fn build_cidmap(cmap: &HashMap<u32, u32>, max_cp: u64) -> Vec<u8> {
    let effective = max_cp.min(0x10FFFF);
    let total = usize::try_from(effective.saturating_add(1).saturating_mul(2)).unwrap_or(0);
    let mut b = vec![0u8; total];
    for (&cp, &gid) in cmap {
        if u64::from(cp) <= effective {
            if let Some(at) = usize::try_from(cp).ok().and_then(|c| c.checked_mul(2)) {
                if at + 1 < b.len() {
                    // at+1 cannot overflow: cp <= 0x10FFFF bounds at.
                    b[at] = u8::try_from((gid >> 8) & 0xFF).unwrap_or(0);
                    b[at + 1] = u8::try_from(gid & 0xFF).unwrap_or(0);
                }
            }
        }
    }
    b
}

/// Zlib at level 1 (Compression::fast); falls back to raw bytes on the
/// (practically unreachable) encoder error, mirroring the V port.
fn deflate_fast(data: &[u8]) -> Vec<u8> {
    // Vec::new(), not pre-sized: see deflate_level1 in doc.rs (measured).
    let mut enc = ZlibEncoder::new(Vec::new(), Compression::fast());
    if enc.write_all(data).is_err() {
        return data.to_vec();
    }
    enc.finish().unwrap_or_else(|_| data.to_vec())
}

/// Populate the per-face compressed-font cache if needed. Callers lend
/// `reg.compressed[idx]` by reference to the single owning copy made by
/// `PdfDoc::add_stream_obj_at`, instead of cloning the cache (~99 KB for a
/// Liberation face) into a local Vec only for it to be cloned again into
/// the `PdfObj`. On a miss the raw face bytes are borrowed for the deflate
/// (no 140 KB clone) and the result is moved straight into the cache.
fn ensure_compressed(reg: &mut FontRegistry, idx: usize) {
    if reg.compressed.get(idx).is_some_and(|c| !c.is_empty()) {
        return;
    }
    pad_parallel(reg, idx);
    let z = match reg.faces.get(idx) {
        Some(face) => deflate_fast(&face.raw),
        None => deflate_fast(&[]),
    };
    if let Some(slot) = reg.compressed.get_mut(idx) {
        *slot = z;
    }
}

/// Populate the per-face CIDToGIDMap cache if its coverage is too small
/// for `used`. Same lending rationale as `ensure_compressed`; on a miss
/// the face cmap is borrowed, not cloned.
fn ensure_cidmap(reg: &mut FontRegistry, idx: usize, used: &[u32]) {
    let need: u64 = used
        .iter()
        .map(|&c| u64::from(c))
        .max()
        .unwrap_or(0)
        .max(127);
    if reg
        .cidmaps
        .get(idx)
        .is_some_and(|c| u64::try_from(c.len()).unwrap_or(u64::MAX) > need.saturating_mul(2))
    {
        return;
    }
    pad_parallel(reg, idx);
    let m = match reg.faces.get(idx) {
        Some(face) => build_cidmap(&face.cmap, need),
        None => build_cidmap(&HashMap::new(), need),
    };
    if let Some(slot) = reg.cidmaps.get_mut(idx) {
        *slot = m;
    }
}

fn widths_entry(face: &FontFace, used: &[u32]) -> String {
    use std::fmt::Write as _;
    let entries = sorted_used(used);
    let mut out = String::with_capacity(entries.len().min(4096).saturating_mul(16));
    let mut group_widths = String::new();
    let mut group_start: u64 = 0;
    let mut has_group = false;
    let mut next_cp: u64 = 0;
    for &cp in &entries {
        if cp <= 65535 {
            let w = width1000(face, u64::from(cp));
            if !has_group || u64::from(cp) != next_cp {
                if has_group {
                    let _ = write!(out, " {group_start} [{group_widths}]");
                }
                group_start = u64::from(cp);
                group_widths = w.to_string();
                has_group = true;
            } else {
                // write! into the existing buffer: no per-width temporary.
                let _ = write!(group_widths, " {w}");
            }
            next_cp = u64::from(cp) + 1;
        }
    }
    if has_group {
        let _ = write!(out, " {group_start} [{group_widths}]");
    }
    if out.is_empty() {
        String::new()
    } else {
        format!("/W [{out} ]")
    }
}

pub fn emit_fonts(
    doc: &mut PdfDoc,
    reg: &mut FontRegistry,
    mode: u32,
) -> Vec<crate::types::FontRes> {
    let mut out: Vec<crate::types::FontRes> = Vec::with_capacity(reg.faces.len().max(1));
    if reg.faces.is_empty() {
        let fallback_id = doc.add_obj("/Type /Font /Subtype /Type1 /BaseFont /Helvetica");
        out.push(crate::types::FontRes {
            name: "F1".to_string(),
            obj: fallback_id,
        });
        return out;
    }
    let embed = (mode & MODE_EMBED_FONTS) != 0;
    let n_faces = reg.faces.len();
    for idx in 0..n_faces {
        let res = reg
            .res_names
            .get(idx)
            .cloned()
            .unwrap_or_else(|| format!("F{}", idx + 1));
        let used: Vec<u32> = reg.used.get(idx).cloned().unwrap_or_default();
        if embed {
            // Allocation order matches Blood exactly: type0, cidfont,
            // descriptor, fontfile, tounicode, cidtogidmap.
            let type0_id = doc.alloc_id();
            let cidfont_id = doc.alloc_id();
            let desc_id = doc.alloc_id();
            let fontfile_id = doc.alloc_id();
            let tu_id = doc.alloc_id();
            let map_id = doc.alloc_id();
            let (desc_s, cid_s, t0_s, raw_len) = {
                let face = &reg.faces[idx];
                let safe_name = pdf_name(&face.name);
                let flags_v = if face.flags == 0 { 32 } else { face.flags };
                let stem_v = stem_v_for(&face.name, face.stem_v);
                let cap_raw = if face.cap_height == 0 {
                    face.ascent.saturating_mul(7) / 10
                } else {
                    face.cap_height
                };
                let desc_s = format!(
                    "/Type /Font /Subtype /FontDescriptor /FontName /{safe_name} /Flags {flags_v} \
                     /FontBBox [{} {} {} {}] /ItalicAngle {} /Ascent {} /Descent {} /CapHeight {} \
                     /StemV {stem_v} /FontFile2 {fontfile_id} 0 R",
                    scale1000(face.bbox_xmin, face.units_per_em),
                    scale1000(face.bbox_ymin, face.units_per_em),
                    scale1000(face.bbox_xmax, face.units_per_em),
                    scale1000(face.bbox_ymax, face.units_per_em),
                    face.italic_angle,
                    scale1000(face.ascent, face.units_per_em),
                    scale1000(face.descent, face.units_per_em),
                    scale1000(cap_raw, face.units_per_em),
                );
                let w_str = widths_entry(face, &used);
                let dw = default_width(face);
                let mut cid_s = format!(
                    "/Type /Font /Subtype /CIDFontType2 /BaseFont /{safe_name} \
                     /CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) /Supplement 0 >> \
                     /CIDToGIDMap {map_id} 0 R /DW {dw}"
                );
                if !w_str.is_empty() {
                    cid_s.push_str(&w_str);
                }
                cid_s.push_str(&format!(" /FontDescriptor {desc_id} 0 R"));
                let t0_s = format!(
                    "/Type /Font /Subtype /Type0 /BaseFont /{safe_name} /Encoding /Identity-H \
                     /DescendantFonts [{cidfont_id} 0 R] /ToUnicode {tu_id} 0 R"
                );
                (desc_s, cid_s, t0_s, face.raw.len())
            };
            ensure_compressed(reg, idx);
            ensure_cidmap(reg, idx, &used);
            let ff_dict = format!("/Length1 {raw_len} /Filter /FlateDecode");
            let tu = tounicode_cmap_bytes(&used);
            // Lend the cache slices: add_stream_obj_at makes the single
            // owning copy into the PdfObj, so the cache stays reusable and
            // later mutation of either side cannot affect the other (the
            // slice loan ends when the call returns). Insertion order
            // (fontfile, tounicode, cidtogidmap) is unchanged.
            let ff_bytes: &[u8] = reg.compressed.get(idx).map(Vec::as_slice).unwrap_or(&[]);
            let _ = doc.add_stream_obj_at(fontfile_id, &ff_dict, ff_bytes, false);
            let _ = doc.add_stream_obj_at(tu_id, "", &tu, false);
            let mp: &[u8] = reg.cidmaps.get(idx).map(Vec::as_slice).unwrap_or(&[]);
            let _ = doc.add_stream_obj_at(map_id, "", mp, true);
            let _ = doc.add_obj_at(desc_id, &desc_s);
            let _ = doc.add_obj_at(cidfont_id, &cid_s);
            let _ = doc.add_obj_at(type0_id, &t0_s);
            out.push(crate::types::FontRes {
                name: res,
                obj: type0_id,
            });
        } else {
            let base = {
                let face = &reg.faces[idx];
                standard_basefont(&face.name)
            };
            let id = doc.add_obj(&format!("/Type /Font /Subtype /Type1 /BaseFont /{base}"));
            out.push(crate::types::FontRes { name: res, obj: id });
        }
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::types::{MODE_EMBED_FONTS, MODE_PDF20};
    use std::io::Read as _;

    const REAL_PATH: &str = "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf";

    fn sample_face() -> FontFace {
        let mut widths: HashMap<u32, u64> = HashMap::new();
        widths.insert(0, 500);
        widths.insert(3, 278);
        widths.insert(36, 667);
        widths.insert(37, 722);
        let mut cmap: HashMap<u32, u32> = HashMap::new();
        cmap.insert(32, 3);
        cmap.insert(65, 36);
        cmap.insert(66, 37);
        FontFace {
            name: "LiberationSans".to_string(),
            units_per_em: 2048,
            ascent: 1854,
            descent: -434,
            bbox_xmin: -514,
            bbox_ymin: -228,
            bbox_xmax: 1886,
            bbox_ymax: 1499,
            italic_angle: 0,
            cap_height: 1409,
            stem_v: 80,
            flags: 4,
            num_glyphs: 38,
            widths,
            cmap,
            raw: b"sample-font-bytes".to_vec(),
        }
    }

    fn assert_parallel(reg: &FontRegistry) {
        let n = reg.faces.len();
        assert_eq!(reg.res_names.len(), n, "res_names length");
        assert_eq!(reg.used.len(), n, "used length");
        assert_eq!(reg.used_sets.len(), n, "used_sets length");
        assert_eq!(reg.compressed.len(), n, "compressed length");
        assert_eq!(reg.cidmaps.len(), n, "cidmaps length");
    }

    fn inflate(data: &[u8]) -> Vec<u8> {
        let mut dec = flate2::read::ZlibDecoder::new(data);
        let mut out = Vec::new();
        dec.read_to_end(&mut out).expect("zlib stream inflates");
        out
    }

    fn real_bytes() -> Vec<u8> {
        std::fs::read(REAL_PATH).expect("LiberationSans-Regular.ttf installed")
    }

    #[test]
    fn sample_gid_and_widths() {
        let f = sample_face();
        assert_eq!(gid_for(&f, 65), 36);
        assert_eq!(gid_for(&f, 9999), 0);
        assert_eq!(gid_for(&f, u64::MAX), 0);
        assert_eq!(width1000(&f, 65), 667);
        assert_eq!(width1000(&f, 66), 722);
        assert_eq!(width1000(&f, 9999), 500);
    }

    #[test]
    fn tounicode_bfchar_sorted_dedup() {
        let f = sample_face();
        let tu = tounicode_cmap(&f, &[66, 32, 65, 65]);
        let s = String::from_utf8_lossy(&tu);
        assert!(s.contains("3 beginbfchar"));
        assert!(s.contains("<0020> <0020>"));
        assert!(s.contains("<0041> <0041>"));
        assert!(s.contains("<0042> <0042>"));
        assert!(s.contains("endbfchar"));
        let a_pos = s.find("<0041>").expect("A entry");
        let b_pos = s.find("<0042>").expect("B entry");
        assert!(a_pos < b_pos, "entries sorted");
    }

    #[test]
    fn cidtogidmap_bytes_content_and_clamp() {
        let f = sample_face();
        let m = cidtogidmap_bytes(&f, 127);
        assert_eq!(m.len(), 256);
        assert_eq!(&m[65 * 2..65 * 2 + 2], &[0, 36]);
        assert_eq!(&m[66 * 2..66 * 2 + 2], &[0, 37]);
        assert_eq!(&m[32 * 2..32 * 2 + 2], &[0, 3]);
        assert_eq!(&m[0..2], &[0, 0]);
        let huge = cidtogidmap_bytes(&f, u64::MAX);
        assert_eq!(huge.len(), (0x10FFFF + 1) * 2);
    }

    #[test]
    fn registry_track_ensure_clear_and_cache_persistence() {
        let mut reg = FontRegistry::new();
        assert_eq!(reg.register_face(sample_face()), 0);
        assert_parallel(&reg);
        assert_eq!(reg.face_count(), 1);
        assert_eq!(reg.resource_name_for("LiberationSans"), "F1");
        assert_eq!(reg.resource_name_for("F1"), "F1");
        assert_eq!(reg.resource_name_for("Helvetica"), "F1");
        assert_eq!(reg.resource_name_for("Nope"), "");

        reg.track_text("LiberationSans", "ABA");
        assert_eq!(reg.used[0], vec![65, 66]);
        assert!(reg.used_sets[0].contains(&65));
        reg.track_text("Helvetica", "C");
        assert_eq!(reg.used[0], vec![65, 66, 67]);
        reg.ensure_ascii("LiberationSans");
        assert_eq!(reg.used[0].len(), 95);
        assert_eq!(&reg.used[0][..3], &[65, 66, 67]);
        reg.track_text("Nope", "XYZ");
        assert_eq!(reg.used[0].len(), 95);

        // Populate caches via an embed emit, then clear_used must keep them.
        let mut d = PdfDoc::new(MODE_PDF20 | MODE_EMBED_FONTS);
        let fonts = emit_fonts(&mut d, &mut reg, MODE_PDF20 | MODE_EMBED_FONTS);
        assert_eq!(fonts.len(), 1);
        let comp_before = reg.compressed[0].clone();
        let cid_before = reg.cidmaps[0].clone();
        assert!(!comp_before.is_empty());
        assert_eq!(cid_before.len(), (127 + 1) * 2); // need = max(127, 126)
        assert_parallel(&reg);

        reg.clear_used();
        assert!(reg.used[0].is_empty());
        assert!(reg.used_sets[0].is_empty());
        assert_eq!(reg.faces.len(), 1);
        assert_eq!(reg.compressed[0], comp_before, "compressed cache persists");
        assert_eq!(reg.cidmaps[0], cid_before, "cidmap cache persists");
        assert_parallel(&reg);

        reg.track_text("LiberationSans", "A");
        assert_eq!(reg.used[0], vec![65]);
        let mut d2 = PdfDoc::new(MODE_PDF20 | MODE_EMBED_FONTS);
        emit_fonts(&mut d2, &mut reg, MODE_PDF20 | MODE_EMBED_FONTS);
        assert_eq!(reg.compressed[0], comp_before, "compressed not regenerated");
        assert_eq!(reg.cidmaps[0], cid_before, "cidmap covered max is enough");

        // Exceeding cached coverage regenerates only the cidmap.
        reg.track_text("LiberationSans", "é"); // U+00E9
        assert_eq!(reg.used[0], vec![65, 233]);
        let mut d3 = PdfDoc::new(MODE_PDF20 | MODE_EMBED_FONTS);
        emit_fonts(&mut d3, &mut reg, MODE_PDF20 | MODE_EMBED_FONTS);
        assert_eq!(reg.cidmaps[0].len(), (233 + 1) * 2);
        assert_eq!(reg.compressed[0], comp_before);
        assert_parallel(&reg);
    }

    #[test]
    fn register_standard_twice_reuses_face() {
        let mut reg = FontRegistry::new();
        let first = reg.register_standard("Helvetica").unwrap();
        let second = reg.register_standard("Helvetica").unwrap();
        assert_eq!(first, second);
        assert_eq!(reg.face_count(), 1);
        assert_eq!(reg.faces[0].name, "LiberationSans-Regular");
        assert_parallel(&reg);
        // Different logical faces still register separately.
        let serif = reg.register_standard("Times-Roman").unwrap();
        assert_eq!(serif, 1);
        assert_eq!(reg.face_count(), 2);
        assert_eq!(reg.faces[1].name, "LiberationSerif-Regular");
        assert_parallel(&reg);
    }

    #[test]
    fn liberation_path_mapping() {
        for (logical, file) in [
            ("Helvetica", "LiberationSans-Regular.ttf"),
            ("Helvetica-Bold", "LiberationSans-Bold.ttf"),
            ("Helvetica-Oblique", "LiberationSans-Italic.ttf"),
            ("Helvetica-BoldOblique", "LiberationSans-BoldItalic.ttf"),
            ("Times-Roman", "LiberationSerif-Regular.ttf"),
            ("Times-BoldItalic", "LiberationSerif-BoldItalic.ttf"),
            ("Courier", "LiberationMono-Regular.ttf"),
            ("Courier-Oblique", "LiberationMono-Italic.ttf"),
        ] {
            let p = liberation_path(logical);
            assert!(p.ends_with(file), "{logical} -> {p}");
        }
    }

    #[test]
    fn real_liberation_parse() {
        let f = font_from_path("LiberationSans-Regular", REAL_PATH).unwrap();
        assert_eq!(f.units_per_em, 2048);
        assert!(f.num_glyphs > 600);
        assert_eq!(gid_for(&f, 65), 36);
        assert_eq!(width1000(&f, 72), 722);
        assert_eq!(width1000(&f, 45), 333);
        assert_eq!(width1000(&f, 32), 278);
        assert_eq!(f.raw.len(), 139_512);
    }

    #[test]
    fn emit_non_embed_and_empty_fallback() {
        // Empty registry: Helvetica Type1 fallback named F1.
        let mut d = PdfDoc::new(MODE_PDF20);
        let mut reg = FontRegistry::new();
        let fonts = emit_fonts(&mut d, &mut reg, MODE_PDF20);
        assert_eq!(fonts.len(), 1);
        assert_eq!(fonts[0].name, "F1");
        assert_eq!(d.objects.len(), 1);
        assert!(d.objects[0].dict.contains("/Subtype /Type1"));
        assert!(d.objects[0].dict.contains("/BaseFont /Helvetica"));
        assert_eq!(fonts[0].obj, d.objects[0].id);

        // Non-embed sample face: Type1 placeholder, no FontFile2.
        let mut d = PdfDoc::new(MODE_PDF20);
        let mut reg = FontRegistry::new();
        reg.register_face(sample_face());
        let fonts = emit_fonts(&mut d, &mut reg, MODE_PDF20);
        assert_eq!(d.objects.len(), 1);
        assert!(d.objects[0].dict.contains("/Subtype /Type1"));
        assert!(d.objects[0].dict.contains("/BaseFont /Helvetica"));
        assert_eq!(fonts[0].obj, d.objects[0].id);

        // Serif+bold+italic face name maps to Times-BoldItalic.
        let mut serif = sample_face();
        serif.name = "LiberationSerif-BoldItalic".to_string();
        let mut d = PdfDoc::new(MODE_PDF20);
        let mut reg = FontRegistry::new();
        reg.register_face(serif);
        emit_fonts(&mut d, &mut reg, MODE_PDF20);
        assert!(d.objects[0].dict.contains("/BaseFont /Times-BoldItalic"));
    }

    #[test]
    fn emit_embed_chain_sample() {
        let mut d = PdfDoc::new(MODE_PDF20 | MODE_EMBED_FONTS);
        let mut reg = FontRegistry::new();
        reg.register_face(sample_face());
        reg.track_text("LiberationSans", "AB");
        let fonts = emit_fonts(&mut d, &mut reg, MODE_PDF20 | MODE_EMBED_FONTS);
        assert_eq!(fonts.len(), 1);
        assert_eq!(fonts[0].name, "F1");
        assert_eq!(d.objects.len(), 6);
        assert_eq!(fonts[0].obj, d.objects[5].id);

        let all: String = d.objects.iter().map(|o| format!("{}\n", o.dict)).collect();
        assert!(all.contains("/Subtype /Type0"));
        assert!(all.contains("/Subtype /CIDFontType2"));
        assert!(all.contains("/Subtype /FontDescriptor"));
        assert!(all.contains("/FontFile2"));
        assert!(all.contains("/Identity-H"));
        assert!(all.contains("/CIDToGIDMap"));
        assert!(all.contains("/W ["));
        assert!(all.contains("65 [667 722]"));
        assert!(all.contains("/DW 500"));
        assert!(all.contains("/Flags 4"));
        assert!(all.contains("/StemV 80"));

        // objects[0] is FontFile2: /Length1 raw length, stream inflates to raw.
        let ff = &d.objects[0];
        assert!(ff.dict.contains("/Filter /FlateDecode"));
        assert!(ff.dict.contains("/Length1 17"));
        assert_eq!(inflate(&ff.stream), b"sample-font-bytes".to_vec());

        // objects[1] ToUnicode, objects[2] CIDToGIDMap (need = 127).
        let tu = String::from_utf8_lossy(&d.objects[1].stream);
        assert!(tu.contains("<0041> <0041>"));
        assert!(tu.contains("<0042> <0042>"));
        let map = &d.objects[2].stream;
        assert_eq!(map.len(), 128 * 2);
        assert_eq!(&map[65 * 2..65 * 2 + 2], &[0, 36]);
        assert_eq!(&map[66 * 2..66 * 2 + 2], &[0, 37]);
        assert_parallel(&reg);
        assert!(!reg.compressed[0].is_empty());
    }

    #[test]
    fn emit_cache_lending_mutation_isolation() {
        // The cache lends slices to add_stream_obj_at (one owning copy into
        // the PdfObj). Mutating a PdfObj stream must not touch the cache or
        // a second document's stream, and mutating the cache afterwards
        // must not touch an already-emitted PdfObj stream.
        let mut reg = FontRegistry::new();
        reg.register_face(sample_face());
        reg.track_text("LiberationSans", "AB");
        let mut d1 = PdfDoc::new(MODE_PDF20 | MODE_EMBED_FONTS);
        emit_fonts(&mut d1, &mut reg, MODE_PDF20 | MODE_EMBED_FONTS);
        let cache_before = reg.compressed[0].clone();
        let cidmap_before = reg.cidmaps[0].clone();
        assert!(!cache_before.is_empty());
        let ff1_before = d1.objects[0].stream.clone();
        let map1_before = d1.objects[2].stream.clone();
        assert_eq!(ff1_before, cache_before);
        assert_eq!(map1_before, cidmap_before);

        // Mutate doc1's streams; cache must be unaffected.
        d1.objects[0].stream[0] ^= 0xFF;
        d1.objects[2].stream[0] ^= 0xFF;
        assert_eq!(reg.compressed[0], cache_before);
        assert_eq!(reg.cidmaps[0], cidmap_before);

        // Second emit from the same cache reproduces the pristine bytes.
        let mut d2 = PdfDoc::new(MODE_PDF20 | MODE_EMBED_FONTS);
        emit_fonts(&mut d2, &mut reg, MODE_PDF20 | MODE_EMBED_FONTS);
        assert_eq!(d2.objects[0].stream, ff1_before);
        assert_eq!(d2.objects[2].stream, map1_before);

        // Mutating the cache afterwards must not leak into emitted docs.
        reg.compressed[0][0] ^= 0xFF;
        reg.cidmaps[0][0] ^= 0xFF;
        assert_eq!(d2.objects[0].stream, ff1_before);
        assert_eq!(d2.objects[2].stream, map1_before);
        assert_parallel(&reg);
    }

    #[test]
    fn emit_real_liberation_embed() {
        let mut d = PdfDoc::new(MODE_PDF20 | MODE_EMBED_FONTS);
        let mut reg = FontRegistry::new();
        reg.register_standard("Helvetica").unwrap();
        reg.track_text("LiberationSans-Regular", "AH-");
        let fonts = emit_fonts(&mut d, &mut reg, MODE_PDF20 | MODE_EMBED_FONTS);
        assert_eq!(fonts.len(), 1);
        assert_eq!(d.objects.len(), 6);
        let raw_back = inflate(&d.objects[0].stream);
        assert_eq!(raw_back.len(), 139_512);
        assert!(d.objects[0].dict.contains("/Filter /FlateDecode"));
        let all: String = d.objects.iter().map(|o| format!("{}\n", o.dict)).collect();
        assert!(all.contains("/BaseFont /LiberationSans-Regular"));
        assert!(all.contains("/Length1 139512"));
        assert!(all.contains("/DW 365"));
        assert!(all.contains("45 [333]"));
        assert!(all.contains("65 [667]"));
        assert!(all.contains("72 [722]"));
    }

    #[test]
    fn robustness_truncations_flips_and_offsets() {
        let data = real_bytes();
        // Every truncation shorter than the head table end (316+54=370) must
        // be a clean Parse error: directory or head extent cannot fit.
        for len in 0..370usize {
            assert!(
                font_from_bytes("X", &data[..len]).is_err(),
                "truncation at {len} must error"
            );
        }
        // Header flips: sfnt version bytes (0..4) and numTables high byte.
        for pos in 0..5usize {
            let mut m = data.clone();
            m[pos] ^= 0xFF;
            assert!(
                font_from_bytes("X", &m).is_err(),
                "header flip at byte {pos} must error"
            );
        }
        // 0xFFFFFFFF table offset/length for every required table must error.
        let num = u16::from_be_bytes([data[4], data[5]]) as usize;
        let required: [&[u8; 4]; 5] = [b"head", b"maxp", b"hhea", b"hmtx", b"cmap"];
        for i in 0..num {
            let dir = 12 + i * 16;
            let tag: &[u8; 4] = data[dir..dir + 4].try_into().unwrap();
            if required.contains(&tag) {
                for field in [8usize, 12usize] {
                    let mut m = data.clone();
                    m[dir + field..dir + field + 4].copy_from_slice(&[0xFF; 4]);
                    assert!(
                        font_from_bytes("X", &m).is_err(),
                        "0xFFFFFFFF {} field for {} must error",
                        if field == 8 { "offset" } else { "length" },
                        String::from_utf8_lossy(tag)
                    );
                }
            }
        }
        // Deterministic single-byte mutations anywhere in the file: the
        // parser must return (Ok or Err) without panicking or hanging.
        let mut state: u32 = 0x1234_5678;
        for _ in 0..100 {
            state = state.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
            let pos = (state as usize) % data.len();
            let mut m = data.clone();
            m[pos] ^= 0xFF;
            let _ = font_from_bytes("M", &m);
        }
    }

    #[test]
    fn clear_used_clears_sets_after_used_truncation() {
        // Regression: clear_used used to iterate only `used` indices, so a
        // truncated `used` left stale membership in `used_sets` that later
        // suppressed re-tracking of the same codepoint.
        let mut reg = FontRegistry::new();
        reg.register_face(sample_face());
        reg.track_text("LiberationSans", "A");
        assert_eq!(reg.used[0], vec![65]);
        reg.used.truncate(0);
        reg.clear_used();
        reg.used.push(Vec::new());
        reg.track_text("LiberationSans", "A");
        assert_eq!(reg.used[0], vec![65]);
    }

    #[test]
    fn emit_handbuilt_face_extremes_no_panic() {
        // Regression: emit computed `ascent * 7 / 10` on a pub-field face,
        // which panics (debug) / wraps (release) for ascent near i64::MAX.
        let mut face = sample_face();
        face.ascent = i64::MAX;
        face.descent = i64::MIN;
        face.bbox_xmin = i64::MIN;
        face.bbox_ymax = i64::MAX;
        face.cap_height = 0;
        face.units_per_em = 0;
        face.italic_angle = i64::MIN;
        let mut reg = FontRegistry::new();
        reg.register_face(face);
        reg.track_text("LiberationSans", "AB");
        let mut d = PdfDoc::new(MODE_PDF20 | MODE_EMBED_FONTS);
        let fonts = emit_fonts(&mut d, &mut reg, MODE_PDF20 | MODE_EMBED_FONTS);
        assert_eq!(fonts.len(), 1);
    }

    #[test]
    fn invalid_short_bytes_rejected() {
        assert!(font_from_bytes("Nope", &[0, 0, 0, 0]).is_err());
        assert!(font_from_bytes("Nope", &[]).is_err());
        let mut m = real_bytes();
        m[0] = 0xFF;
        assert!(font_from_bytes("Nope", &m).is_err());
    }
}
