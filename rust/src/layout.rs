//! Layout primitives (Blood `layout.blood`): borders, cells, props
//! parsing, text metrics/wrapping, multi-page flow, watermark, footers.

use crate::content::ContentBuilder;
use crate::font::FontRegistry;
use crate::types::{Rgb, ALIGN_CENTER, ALIGN_LEFT, ALIGN_RIGHT};

#[derive(Debug, Clone, Default)]
pub struct BorderStyle {
    pub width: f64,
    pub color: Rgb,
    pub left: bool,
    pub right: bool,
    pub top: bool,
    pub bottom: bool,
}

#[derive(Debug, Clone, Default)]
pub struct Cell {
    pub text: String,
    pub font: String,
    pub size: f64,
    pub fg: Rgb,
    pub bg: Rgb,
    pub has_bg: bool,
    pub pad: f64,
    pub border: BorderStyle,
    pub width: f64,
    pub height: f64,
}

#[derive(Debug, Clone, Default)]
pub struct Row {
    pub cells: Vec<Cell>,
    pub height: f64,
}

#[derive(Debug, Clone, Default)]
pub struct TableLayout {
    pub rows: Vec<Row>,
}

#[derive(Debug, Clone)]
pub struct CellProps {
    pub font: String,
    pub size: f64,
    pub bold: bool,
    pub italic: bool,
    pub align: u64,
    pub bl: bool,
    pub br: bool,
    pub bt: bool,
    pub bb: bool,
}

#[derive(Debug, Clone)]
pub struct FlowState {
    pub pages: Vec<Vec<u8>>,
    pub y: f64,
    pub x: f64,
    pub right: f64,
    pub top: f64,
    pub bottom: f64,
    pub page_w: f64,
    pub page_h: f64,
}

/// Blood `layout_default_props`: Helvetica 10, left, all borders on.
fn default_props() -> CellProps {
    CellProps {
        font: "Helvetica".to_string(),
        size: 10.0,
        bold: false,
        italic: false,
        align: ALIGN_LEFT,
        bl: true,
        br: true,
        bt: true,
        bb: true,
    }
}

/// Strict f64 parse: anything unparseable or non-finite falls back to 10.
fn parse_size(s: &str) -> f64 {
    match s.parse::<f64>() {
        Ok(v) if v.is_finite() => v,
        _ => 10.0,
    }
}

fn border_on(part: &str) -> bool {
    part == "1" || part == "true"
}

#[allow(clippy::too_many_arguments)]
fn draw_text_line(
    cb: &mut ContentBuilder,
    res: &str,
    txt: &str,
    size: f64,
    color: Rgb,
    x: f64,
    y: f64,
    embed: bool,
) {
    cb.c_rg(color.r, color.g, color.b);
    cb.c_bt();
    cb.c_tf(res, size);
    cb.c_td(x, y);
    if embed {
        cb.c_tj_cid(txt);
    } else {
        cb.c_tj(txt);
    }
    cb.c_et();
}

fn draw_border_line(
    cb: &mut ContentBuilder,
    color: Rgb,
    width: f64,
    x1: f64,
    y1: f64,
    x2: f64,
    y2: f64,
) {
    cb.c_rg_stroke(color.r, color.g, color.b);
    cb.c_w(width);
    cb.c_m(x1, y1);
    cb.c_l(x2, y2);
    cb.c_stroke();
}

/// Resource name for a font, falling back to "F1" (Blood behavior when
/// the registry has no name for the font).
fn font_res_for(reg: &FontRegistry, font: &str) -> String {
    let res = reg.resource_name_for(font);
    if res.is_empty() {
        "F1".to_string()
    } else {
        res
    }
}

/// The one-line test `wrap_text` applies (Blood order: count * size * 0.52).
fn fits_one_line(text: &str, size: f64, max_width: f64) -> bool {
    max_width <= 0.0 || text_width(text, size) <= max_width
}

pub fn default_border() -> BorderStyle {
    BorderStyle {
        width: 0.5,
        color: Rgb {
            r: 0.0,
            g: 0.0,
            b: 0.0,
        },
        left: true,
        right: true,
        top: true,
        bottom: true,
    }
}

#[allow(clippy::too_many_arguments)]
pub fn styled_cell(
    text: &str,
    font: &str,
    size: f64,
    fg: Rgb,
    bg: Rgb,
    has_bg: bool,
    w: f64,
    h: f64,
) -> Cell {
    Cell {
        text: text.to_string(),
        font: font.to_string(),
        size,
        fg,
        bg,
        has_bg,
        pad: 4.0,
        border: default_border(),
        width: w,
        height: h,
    }
}

pub fn parse_props(s: &str) -> CellProps {
    if s.is_empty() {
        return default_props();
    }
    // Split on ':' keeping empty fields into a fixed buffer (no alloc);
    // Blood requires exactly 8 parts, otherwise defaults.
    let mut parts: [&str; 8] = [""; 8];
    let mut n_parts: usize = 0;
    for part in s.split(':') {
        if n_parts < 8 {
            if let Some(slot) = parts.get_mut(n_parts) {
                *slot = part;
            }
        }
        n_parts += 1;
    }
    if n_parts != 8 {
        return default_props();
    }
    let font_raw = parts.first().copied().unwrap_or("");
    let font_name = if font_raw.is_empty() {
        "Helvetica".to_string()
    } else {
        font_raw.to_string()
    };
    let style = parts.get(2).copied().unwrap_or("");
    let bold_word = style.contains("bold") || style.contains("Bold") || style.contains("BOLD");
    let italic_word = style.contains("italic")
        || style.contains("Italic")
        || style.contains("ITALIC")
        || style.contains("oblique")
        || style.contains("Oblique")
        || style.contains("OBLIQUE");
    // 3-char digit form "110": first char bold, second italic (bytes).
    let bold_digit = style.len() == 3 && style.as_bytes().first() == Some(&b'1');
    let italic_digit = style.len() == 3 && style.as_bytes().get(1) == Some(&b'1');
    let align_s = parts.get(3).copied().unwrap_or("");
    let align_v = if align_s == "center" || align_s == "centre" {
        ALIGN_CENTER
    } else if align_s == "right" {
        ALIGN_RIGHT
    } else {
        ALIGN_LEFT
    };
    CellProps {
        font: font_name,
        size: parse_size(parts.get(1).copied().unwrap_or("")),
        bold: bold_word || bold_digit,
        italic: italic_word || italic_digit,
        align: align_v,
        bl: border_on(parts.get(4).copied().unwrap_or("")),
        br: border_on(parts.get(5).copied().unwrap_or("")),
        bt: border_on(parts.get(6).copied().unwrap_or("")),
        bb: border_on(parts.get(7).copied().unwrap_or("")),
    }
}

pub fn text_width(text: &str, size: f64) -> f64 {
    // ASCII fast path: byte length == rune count (no alloc either way).
    let count = if text.is_ascii() {
        text.len()
    } else {
        text.chars().count()
    };
    count as f64 * size * 0.52
}

/// Blood wrap loop over rune indexes. `slice(a, b)` materializes runes
/// `a..b` and `is_space(i)` tests rune `i`; letting the caller pick the
/// backing store keeps one algorithm for both paths.
fn wrap_core<F, G>(
    total: usize,
    size: f64,
    max_width: f64,
    mut slice: F,
    mut is_space: G,
) -> Vec<String>
where
    F: FnMut(usize, usize) -> String,
    G: FnMut(usize) -> bool,
{
    let factor: f64 = 0.52;
    let mut lines: Vec<String> = Vec::new();
    let mut start: usize = 0;
    while start < total {
        if total - start == 1 {
            lines.push(slice(start, total));
            break;
        }
        let mut end: usize = start + 1;
        while end <= total && (end - start) as f64 * size * factor <= max_width {
            end += 1;
        }
        if end > total {
            lines.push(slice(start, total));
            break;
        }
        let mut break_at: usize = end - 1;
        let mut i: usize = end - 1;
        while i > start {
            if is_space(i) {
                break_at = i;
                break;
            }
            i -= 1;
        }
        if break_at <= start {
            break_at = start + 1;
        }
        lines.push(slice(start, break_at));
        start = break_at;
        while start < total && is_space(start) {
            start += 1;
        }
    }
    lines
}

pub fn wrap_text(text: &str, size: f64, max_width: f64) -> Vec<String> {
    if max_width <= 0.0 || text_width(text, size) <= max_width {
        return vec![text.to_string()];
    }
    if text.is_ascii() {
        // Fast path: byte indexes are rune indexes; slice the original.
        wrap_core(
            text.len(),
            size,
            max_width,
            |a, b| text.get(a..b).unwrap_or("").to_string(),
            |i| text.as_bytes().get(i) == Some(&b' '),
        )
    } else {
        // Rune path: identical semantics over char indexes; slices are
        // rebuilt from chars, so a line can never split a UTF-8 scalar.
        let chars: Vec<char> = text.chars().collect();
        wrap_core(
            chars.len(),
            size,
            max_width,
            |a, b| {
                chars
                    .get(a..b)
                    .map(|run| run.iter().collect::<String>())
                    .unwrap_or_default()
            },
            |i| chars.get(i) == Some(&' '),
        )
    }
}

pub fn new_flow(page_w: f64, page_h: f64, x: f64, right: f64, top: f64, bottom: f64) -> FlowState {
    FlowState {
        pages: vec![Vec::new()],
        y: top,
        x,
        right,
        top,
        bottom,
        page_w,
        page_h,
    }
}

pub fn flow_table(fl: &mut FlowState, reg: &mut FontRegistry, tbl: &TableLayout, embed: bool) {
    let mut cb = ContentBuilder {
        buf: fl.pages.pop().unwrap_or_default(),
    };
    let two_f: f64 = 2.0;
    let lead_f: f64 = 1.3;
    let content_w: f64 = fl.right - fl.x;
    // Cache the last font lookup: consecutive cells usually share one
    // font, so resource_name_for runs once per font run, not per cell.
    // track_text still runs per cell.
    let mut cached_font: String = String::new();
    let mut cached_res: Option<String> = None;
    // Per-row scratch reused across rows: after the first row these
    // keep their capacity, so steady-state rows allocate neither vec.
    let mut widths: Vec<f64> = Vec::new();
    let mut cell_lines: Vec<Option<Vec<String>>> = Vec::new();
    for row in &tbl.rows {
        widths.clear();
        cell_lines.clear();
        let n_cells: usize = row.cells.len();
        let mut explicit_sum: f64 = 0.0;
        let mut explicit_count: usize = 0;
        for cell in &row.cells {
            if cell.width > 0.0 {
                explicit_sum += cell.width;
                explicit_count += 1;
            }
        }
        if n_cells > 0 {
            if explicit_count == n_cells && explicit_sum > 0.0 {
                let scale: f64 = content_w / explicit_sum;
                for cell in &row.cells {
                    widths.push(cell.width * scale);
                }
            } else if explicit_count > 0 {
                let remaining: f64 = content_w - explicit_sum;
                let implicit_count: usize = n_cells - explicit_count;
                let share: f64 = if implicit_count > 0 && remaining > 0.0 {
                    remaining / implicit_count as f64
                } else {
                    0.0
                };
                for cell in &row.cells {
                    widths.push(if cell.width > 0.0 { cell.width } else { share });
                }
            } else {
                let share2: f64 = content_w / n_cells as f64;
                for _ in 0..n_cells {
                    widths.push(share2);
                }
            }
        }
        // Single-line fast path: most cells fit one line; those draw
        // cell.text borrowed (None = the cell's own text, one line).
        let mut max_cell_h: f64 = 0.0;
        for (hi, cell0) in row.cells.iter().enumerate() {
            let cw0: f64 = widths.get(hi).copied().unwrap_or(0.0);
            let avail: f64 = cw0 - cell0.pad * two_f;
            let (lines0, n_lines0): (Option<Vec<String>>, usize) =
                if fits_one_line(&cell0.text, cell0.size, avail) {
                    (None, 1)
                } else {
                    let wrapped = wrap_text(&cell0.text, cell0.size, avail);
                    let n = wrapped.len();
                    (Some(wrapped), n)
                };
            let ch: f64 = if cell0.height > 0.0 {
                cell0.height
            } else {
                n_lines0 as f64 * cell0.size * lead_f + cell0.pad * two_f
            };
            cell_lines.push(lines0);
            if ch > max_cell_h {
                max_cell_h = ch;
            }
        }
        let row_h: f64 = if row.height > 0.0 {
            row.height
        } else {
            max_cell_h
        };
        if fl.y - row_h < fl.bottom && !cb.buf.is_empty() {
            fl.pages.push(std::mem::take(&mut cb.buf));
            fl.y = fl.top;
        }
        let cell_top: f64 = fl.y;
        let row_bottom: f64 = cell_top - row_h;
        let mut cell_x: f64 = fl.x;
        for (ci, cell) in row.cells.iter().enumerate() {
            let cw: f64 = widths.get(ci).copied().unwrap_or(0.0);
            reg.track_text(&cell.font, &cell.text);
            if cached_res.is_none() || cached_font != cell.font {
                cached_res = Some(font_res_for(reg, &cell.font));
                cached_font.clone_from(&cell.font);
            }
            let font_res: &str = cached_res.as_deref().unwrap_or("F1");
            if cell.has_bg {
                cb.c_rg(cell.bg.r, cell.bg.g, cell.bg.b);
                cb.c_re(cell_x, row_bottom, cw, row_h);
                cb.c_f();
            }
            match cell_lines.get(ci) {
                Some(Some(lines)) => {
                    for (line_index, line) in lines.iter().enumerate() {
                        if !line.is_empty() {
                            let step_v: f64 = cell.size * lead_f;
                            let baseline: f64 =
                                cell_top - cell.pad - cell.size - line_index as f64 * step_v;
                            let tx: f64 = cell_x + cell.pad;
                            draw_text_line(
                                &mut cb, font_res, line, cell.size, cell.fg, tx, baseline, embed,
                            );
                        }
                    }
                }
                // Single borrowed line (None), or defensive miss: the
                // cell's own text is the only line.
                _ => {
                    if !cell.text.is_empty() {
                        let baseline: f64 = cell_top - cell.pad - cell.size;
                        let tx: f64 = cell_x + cell.pad;
                        draw_text_line(
                            &mut cb, font_res, &cell.text, cell.size, cell.fg, tx, baseline, embed,
                        );
                    }
                }
            }
            if cell.border.left {
                draw_border_line(
                    &mut cb,
                    cell.border.color,
                    cell.border.width,
                    cell_x,
                    row_bottom,
                    cell_x,
                    cell_top,
                );
            }
            if cell.border.right {
                draw_border_line(
                    &mut cb,
                    cell.border.color,
                    cell.border.width,
                    cell_x + cw,
                    row_bottom,
                    cell_x + cw,
                    cell_top,
                );
            }
            if cell.border.top {
                draw_border_line(
                    &mut cb,
                    cell.border.color,
                    cell.border.width,
                    cell_x,
                    cell_top,
                    cell_x + cw,
                    cell_top,
                );
            }
            if cell.border.bottom {
                draw_border_line(
                    &mut cb,
                    cell.border.color,
                    cell.border.width,
                    cell_x,
                    row_bottom,
                    cell_x + cw,
                    row_bottom,
                );
            }
            cell_x += cw;
        }
        fl.y -= row_h;
    }
    fl.pages.push(cb.buf);
}

pub fn flow_text(
    fl: &mut FlowState,
    reg: &mut FontRegistry,
    text: &str,
    font: &str,
    size: f64,
    embed: bool,
) {
    let mut cb = ContentBuilder {
        buf: fl.pages.pop().unwrap_or_default(),
    };
    reg.track_text(font, text);
    let font_res: String = font_res_for(reg, font);
    let avail: f64 = fl.right - fl.x;
    // Single-line fast path: draw text borrowed, skip wrap allocation.
    let owned_lines: Option<Vec<String>> = if fits_one_line(text, size, avail) {
        None
    } else {
        Some(wrap_text(text, size, avail))
    };
    let lead_f: f64 = 1.3;
    let step_v: f64 = size * lead_f;
    let black = Rgb {
        r: 0.0,
        g: 0.0,
        b: 0.0,
    };
    let n_lines: usize = owned_lines.as_ref().map_or(1, |v| v.len());
    for li in 0..n_lines {
        if fl.y - step_v < fl.bottom && !cb.buf.is_empty() {
            fl.pages.push(std::mem::take(&mut cb.buf));
            fl.y = fl.top;
        }
        let line: &str = match owned_lines.as_ref() {
            Some(v) => v.get(li).map_or("", |s| s.as_str()),
            None => text,
        };
        if !line.is_empty() {
            let baseline: f64 = fl.y - size;
            draw_text_line(&mut cb, &font_res, line, size, black, fl.x, baseline, embed);
        }
        fl.y -= step_v;
    }
    fl.pages.push(cb.buf);
}

pub fn flow_spacer(fl: &mut FlowState, h: f64) {
    fl.y -= h;
    if fl.y < fl.bottom {
        fl.pages.push(Vec::new());
        fl.y = fl.top;
    }
}

fn watermark_with(
    content: &[u8],
    text: &str,
    font_name: &str,
    page_w: f64,
    page_h: f64,
    embed: bool,
) -> Vec<u8> {
    let fname: &str = if font_name.is_empty() {
        "F1"
    } else {
        font_name
    };
    let mut cb = ContentBuilder::new();
    cb.c_artifact_top();
    cb.c_q_save();
    let gray_v: f64 = 0.85;
    cb.c_rg(gray_v, gray_v, gray_v);
    cb.c_rg_stroke(gray_v, gray_v, gray_v);
    cb.c_bt();
    cb.c_tf(fname, 74.0);
    let cos_v: f64 = 0.71;
    let neg_v: f64 = 0.0 - cos_v;
    let tx_v: f64 = page_w * 0.2;
    let ty_v: f64 = page_h * 0.3;
    cb.c_tm(cos_v, cos_v, neg_v, cos_v, tx_v, ty_v);
    if embed {
        cb.c_tj_cid(text);
    } else {
        cb.c_tj(text);
    }
    cb.c_et();
    cb.c_q_restore();
    cb.c_emc();
    // Watermark ops first, then the original content (Blood order).
    let head: &[u8] = cb.content_bytes();
    let mut out: Vec<u8> = Vec::with_capacity(head.len().saturating_add(content.len()));
    out.extend_from_slice(head);
    out.extend_from_slice(content);
    out
}

pub fn add_watermark(
    content: &[u8],
    text: &str,
    font_name: &str,
    page_w: f64,
    page_h: f64,
) -> Vec<u8> {
    watermark_with(content, text, font_name, page_w, page_h, false)
}

pub fn add_watermark_embed(
    content: &[u8],
    text: &str,
    font_name: &str,
    page_w: f64,
    page_h: f64,
    embed: bool,
) -> Vec<u8> {
    watermark_with(content, text, font_name, page_w, page_h, embed)
}

/// Write `v` as decimal into `buf` at `pos`; returns bytes written.
fn push_u64_at(buf: &mut [u8; 64], pos: usize, mut v: u64) -> usize {
    let mut rev = [0u8; 20];
    let mut n = 0usize;
    loop {
        rev[n] = b'0' + (v % 10) as u8;
        n += 1;
        v /= 10;
        if v == 0 {
            break;
        }
    }
    let mut written = 0usize;
    while n > 0 {
        n -= 1;
        if let Some(slot) = buf.get_mut(pos + written) {
            *slot = rev[n];
        }
        written += 1;
    }
    written
}

/// `Page {n} of {total}` into a stack buffer (no String alloc per page).
/// 5 + 20 + 4 + 20 = 49 bytes max, so a 64-byte buffer always fits.
fn page_label(buf: &mut [u8; 64], n: u64, total: u64) -> &str {
    let mut pos = 0usize;
    if let Some(head) = buf.get_mut(..5) {
        head.copy_from_slice(b"Page ");
        pos = 5;
    }
    pos += push_u64_at(buf, pos, n);
    if let Some(mid) = buf.get_mut(pos..pos + 4) {
        mid.copy_from_slice(b" of ");
        pos += 4;
    }
    pos += push_u64_at(buf, pos, total);
    buf.get(..pos)
        .and_then(|b| std::str::from_utf8(b).ok())
        .unwrap_or("")
}

pub fn finish_flow_pages(
    fl: &mut FlowState,
    reg: &mut FontRegistry,
    footer: &str,
    embed: bool,
) -> Vec<Vec<u8>> {
    // Drop a trailing empty page when there is more than one.
    if fl.pages.len() > 1 && fl.pages.last().is_some_and(|p| p.is_empty()) {
        let dropped: Vec<u8> = fl.pages.pop().unwrap_or_default();
        if !dropped.is_empty() {
            fl.pages.push(dropped);
        }
    }
    let total: usize = fl.pages.len();
    let font_res: String = font_res_for(reg, "Helvetica");
    let eight_f: f64 = 8.0;
    let two_f: f64 = 2.0;
    let footer_y: f64 = 24.0;
    let gray_rgb = Rgb {
        r: 0.5,
        g: 0.5,
        b: 0.5,
    };
    // Footer ops are page-independent: track, measure and build the
    // suffix once per document, not per page.
    let footer_suffix: Vec<u8> = if footer.is_empty() {
        Vec::new()
    } else {
        reg.track_text("Helvetica", footer);
        let fw: f64 = text_width(footer, eight_f);
        let center_x: f64 = (fl.x + fl.right) / two_f;
        let fx0: f64 = center_x - fw / two_f;
        let mut fb = ContentBuilder::new();
        draw_text_line(
            &mut fb, &font_res, footer, eight_f, gray_rgb, fx0, footer_y, embed,
        );
        fb.buf
    };
    let mut out: Vec<Vec<u8>> = Vec::with_capacity(total);
    for page_i in 0..total {
        let page_buf: Vec<u8> = match fl.pages.get_mut(page_i) {
            Some(slot) => std::mem::take(slot),
            None => Vec::new(),
        };
        let mut cb = ContentBuilder { buf: page_buf };
        cb.buf.extend_from_slice(&footer_suffix);
        let page_num: u64 = page_i as u64 + 1;
        let total_u64: u64 = u64::try_from(total).unwrap_or(u64::MAX);
        let mut label_buf = [0u8; 64];
        let page_str: &str = page_label(&mut label_buf, page_num, total_u64);
        reg.track_text("Helvetica", page_str);
        let pw: f64 = text_width(page_str, eight_f);
        let px0: f64 = fl.right - pw;
        draw_text_line(
            &mut cb, &font_res, page_str, eight_f, gray_rgb, px0, footer_y, embed,
        );
        out.push(cb.buf);
    }
    fl.pages = out.clone();
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    fn black() -> Rgb {
        Rgb {
            r: 0.0,
            g: 0.0,
            b: 0.0,
        }
    }

    fn white() -> Rgb {
        Rgb {
            r: 1.0,
            g: 1.0,
            b: 1.0,
        }
    }

    fn page_str(page: &[u8]) -> String {
        String::from_utf8_lossy(page).into_owned()
    }

    #[test]
    fn default_border_values() {
        let b = default_border();
        assert_eq!(b.width, 0.5);
        assert_eq!(b.color, black());
        assert!(b.left && b.right && b.top && b.bottom);
    }

    #[test]
    fn styled_cell_fields_and_cycle() {
        let cells = [
            styled_cell("A", "Helvetica", 10.0, black(), white(), true, 100.0, 20.0),
            styled_cell("B", "Times", 12.0, white(), black(), false, 50.0, 0.0),
            styled_cell("A", "Helvetica", 10.0, black(), white(), true, 100.0, 20.0),
        ];
        assert_eq!(cells.len(), 3);
        // First and third are independent clones of the same arguments;
        // the middle cell keeps its own values (no shared state).
        assert_eq!(cells[0].text, "A");
        assert_eq!(cells[0].font, "Helvetica");
        assert_eq!(cells[0].size, 10.0);
        assert_eq!(cells[0].fg, black());
        assert_eq!(cells[0].bg, white());
        assert!(cells[0].has_bg);
        assert_eq!(cells[0].pad, 4.0);
        assert_eq!(cells[0].width, 100.0);
        assert_eq!(cells[0].height, 20.0);
        assert_eq!(cells[0].border.width, 0.5);
        assert!(cells[0].border.left && cells[0].border.bottom);
        assert_eq!(cells[1].text, "B");
        assert_eq!(cells[1].font, "Times");
        assert_eq!(cells[1].size, 12.0);
        assert_eq!(cells[1].fg, white());
        assert!(!cells[1].has_bg);
        assert_eq!(cells[2].text, cells[0].text);
        assert_eq!(cells[2].width, cells[0].width);
    }

    #[test]
    fn parse_props_variants() {
        let p = parse_props("Helvetica:12:110:center:1:0:1:0");
        assert_eq!(p.font, "Helvetica");
        assert_eq!(p.size, 12.0);
        assert!(p.bold);
        assert!(p.italic);
        assert_eq!(p.align, ALIGN_CENTER);
        assert!(p.bl);
        assert!(!p.br);
        assert!(p.bt);
        assert!(!p.bb);

        let words = parse_props("Times:9:bold italic:right:0:0:0:0");
        assert_eq!(words.font, "Times");
        assert_eq!(words.size, 9.0);
        assert!(words.bold);
        assert!(words.italic);
        assert_eq!(words.align, ALIGN_RIGHT);
        assert!(!words.bl && !words.br && !words.bt && !words.bb);

        // Digit quirks: only the exact 3-char form counts.
        let bold_only = parse_props("Helvetica:10:100:left:1:1:1:1");
        assert!(bold_only.bold && !bold_only.italic);
        let italic_only = parse_props("Helvetica:10:010:left:1:1:1:1");
        assert!(!italic_only.bold && italic_only.italic);
        let short_digits = parse_props("Helvetica:10:11:left:1:1:1:1");
        assert!(!short_digits.bold && !short_digits.italic);
        let long_digits = parse_props("Helvetica:10:1000:left:1:1:1:1");
        assert!(!long_digits.bold && !long_digits.italic);

        // Case variants and oblique.
        let fancy = parse_props("Georgia:11:BOLD OBLIQUE:centre:true:true:true:true");
        assert!(fancy.bold && fancy.italic);
        assert_eq!(fancy.align, ALIGN_CENTER);
        assert!(fancy.bl && fancy.br && fancy.bt && fancy.bb);

        // Empty font field defaults; "true" borders on, others off.
        let no_font = parse_props(":12:000:left:1:true:0:false");
        assert_eq!(no_font.font, "Helvetica");
        assert!(no_font.bl && no_font.br && !no_font.bt && !no_font.bb);
        assert_eq!(no_font.align, ALIGN_LEFT);

        // Scientific size parses; negative finite size is kept (Blood).
        assert_eq!(parse_props("Helvetica:1e1:000:left:1:1:1:1").size, 10.0);
        assert_eq!(parse_props("Helvetica:-3.5:000:left:1:1:1:1").size, -3.5);
    }

    #[test]
    fn parse_props_malformed_defaults() {
        for bad in [
            "",
            "garbage",
            "Helvetica:12:bold:left:1:1:1",      // 7 parts
            "Helvetica:12:bold:left:1:1:1:1:99", // 9 parts
            "a:b:c",
        ] {
            let p = parse_props(bad);
            assert_eq!(p.font, "Helvetica", "input: {bad}");
            assert_eq!(p.size, 10.0, "input: {bad}");
            assert!(!p.bold && !p.italic, "input: {bad}");
            assert_eq!(p.align, ALIGN_LEFT, "input: {bad}");
            assert!(p.bl && p.br && p.bt && p.bb, "input: {bad}");
        }
        // Bad / non-finite size falls back to 10, rest still parsed.
        let bad_size = parse_props("Helvetica:abc:000:left:1:1:1:1");
        assert_eq!(bad_size.size, 10.0);
        assert!(bad_size.bl && bad_size.bb);
        assert_eq!(parse_props("Helvetica:inf:000:left:1:1:1:1").size, 10.0);
        assert_eq!(parse_props("Helvetica:NaN:000:left:1:1:1:1").size, 10.0);
        assert_eq!(parse_props("Helvetica::000:left:1:1:1:1").size, 10.0);
        assert_eq!(parse_props("Helvetica:12x:000:left:1:1:1:1").size, 10.0);
    }

    #[test]
    fn text_width_values() {
        let w = text_width("hello", 10.0);
        assert!(w > 25.9 && w < 26.1, "width was {w}");
        // Rune count, not bytes: "héllo" (é = 2 bytes) equals "hello".
        assert_eq!(text_width("héllo", 10.0), text_width("hello", 10.0));
        assert_eq!(text_width("", 10.0), 0.0);
        assert_eq!(text_width("a😀b", 10.0), text_width("abc", 10.0));
        assert_eq!(text_width("abc", 0.0), 0.0);
    }

    #[test]
    fn wrap_text_cases() {
        let fitted = wrap_text("hello world", 10.0, 1000.0);
        assert_eq!(fitted, vec!["hello world".to_string()]);

        let wrapped = wrap_text("hello world foo", 10.0, 60.0);
        assert_eq!(wrapped, vec!["hello world".to_string(), "foo".to_string()]);

        let long_word = wrap_text("abcdefgh", 10.0, 20.0);
        assert_eq!(
            long_word,
            vec!["abc".to_string(), "def".to_string(), "gh".to_string()]
        );

        let empty = wrap_text("", 10.0, 100.0);
        assert_eq!(empty.len(), 1);
        assert!(empty[0].is_empty());

        // Degenerate widths/sizes: always the whole text on one line.
        assert_eq!(
            wrap_text("hello world", 10.0, 0.0),
            vec!["hello world".to_string()]
        );
        assert_eq!(
            wrap_text("hello world", 10.0, -5.0),
            vec!["hello world".to_string()]
        );
        assert_eq!(wrap_text("abc", 0.0, 10.0), vec!["abc".to_string()]);
        assert_eq!(wrap_text("abc", -2.0, 10.0), vec!["abc".to_string()]);

        // Boundary just past fit wraps the last char onto its own line.
        let boundary = wrap_text("abcde", 10.0, 25.0);
        assert_eq!(boundary, vec!["abcd".to_string(), "e".to_string()]);

        // Huge text terminates with many lines, no line over width.
        let huge = "word ".repeat(2000);
        let lines = wrap_text(&huge, 10.0, 50.0);
        assert!(lines.len() > 100);
        for line in &lines {
            assert!(text_width(line, 10.0) <= 50.0 + 1e-9, "line: {line:?}");
        }
    }

    #[test]
    fn wrap_text_unicode() {
        // Same rune layout as the ASCII case -> identical breaks.
        let wrapped = wrap_text("héllo wörld foo", 10.0, 60.0);
        assert_eq!(wrapped, vec!["héllo wörld".to_string(), "foo".to_string()]);
        // Long unicode word hard-breaks between scalars, never inside one.
        let long_word = wrap_text("éééééééé", 10.0, 20.0);
        assert_eq!(
            long_word,
            vec!["ééé".to_string(), "ééé".to_string(), "éé".to_string()]
        );
        assert_eq!(long_word.concat(), "éééééééé");
        // Mixed scripts in one fit.
        let mixed = wrap_text("héllo😀 wörld", 10.0, 1000.0);
        assert_eq!(mixed, vec!["héllo😀 wörld".to_string()]);
    }

    #[test]
    fn new_flow_and_spacer() {
        let mut fl = new_flow(595.28, 841.89, 36.0, 559.28, 805.89, 36.0);
        assert_eq!(fl.pages.len(), 1);
        assert!(fl.pages[0].is_empty());
        assert_eq!(fl.y, 805.89);
        assert_eq!(fl.page_w, 595.28);
        assert_eq!(fl.page_h, 841.89);

        flow_spacer(&mut fl, 10.0);
        assert_eq!(fl.y, 805.89 - 10.0);
        assert_eq!(fl.pages.len(), 1);

        flow_spacer(&mut fl, 10000.0);
        assert_eq!(fl.pages.len(), 2);
        assert_eq!(fl.y, 805.89);
    }

    #[test]
    fn flow_table_single_page() {
        let mut fl = new_flow(595.28, 841.89, 36.0, 559.28, 805.89, 36.0);
        let mut reg = FontRegistry::new();
        let cell1 = styled_cell(
            "Hello",
            "Helvetica",
            10.0,
            black(),
            white(),
            true,
            100.0,
            20.0,
        );
        let cell2 = styled_cell(
            "World",
            "Helvetica",
            10.0,
            black(),
            white(),
            true,
            100.0,
            20.0,
        );
        let tbl = TableLayout {
            rows: vec![Row {
                cells: vec![cell1, cell2],
                height: 20.0,
            }],
        };
        flow_table(&mut fl, &mut reg, &tbl, false);
        assert_eq!(fl.pages.len(), 1);
        let page = page_str(&fl.pages[0]);
        assert!(page.contains("Tf"), "page: {page:.120}");
        assert!(page.contains("Tj"), "page: {page:.120}");
        assert!(page.contains(" re"), "page: {page:.120}");
        assert!(page.contains("Hello"), "page: {page:.120}");
        assert!(page.contains("World"), "page: {page:.120}");
    }

    #[test]
    fn flow_table_multipage_big_table() {
        let mut fl = new_flow(200.0, 200.0, 10.0, 190.0, 190.0, 10.0);
        let mut reg = FontRegistry::new();
        let mut rows: Vec<Row> = Vec::new();
        for _ in 0..120 {
            let cell = styled_cell(
                "Row",
                "Helvetica",
                10.0,
                black(),
                white(),
                true,
                180.0,
                60.0,
            );
            rows.push(Row {
                cells: vec![cell],
                height: 60.0,
            });
        }
        flow_table(&mut fl, &mut reg, &TableLayout { rows }, false);
        assert!(fl.pages.len() > 5, "pages: {}", fl.pages.len());
        let last = page_str(fl.pages.last().unwrap_or(&Vec::new()));
        assert!(last.contains("Row"), "last page: {last:.120}");
    }

    #[test]
    fn flow_text_single_and_wrap() {
        let mut fl = new_flow(595.28, 841.89, 36.0, 559.28, 805.89, 36.0);
        let mut reg = FontRegistry::new();
        flow_text(
            &mut fl,
            &mut reg,
            "Alpha beta gamma delta",
            "Helvetica",
            10.0,
            false,
        );
        assert_eq!(fl.pages.len(), 1);
        let page = page_str(&fl.pages[0]);
        assert!(page.contains("Alpha"), "page: {page:.120}");
        assert!(page.contains("Tf"), "page: {page:.120}");

        // Long text in a narrow flow wraps and breaks across pages.
        let mut fl2 = new_flow(200.0, 200.0, 10.0, 110.0, 190.0, 10.0);
        let mut reg2 = FontRegistry::new();
        let text = "word ".repeat(200);
        flow_text(&mut fl2, &mut reg2, &text, "Helvetica", 10.0, false);
        assert!(fl2.pages.len() > 1, "pages: {}", fl2.pages.len());
    }

    #[test]
    fn finish_flow_pages_footer_and_numbers() {
        let mut fl = new_flow(200.0, 200.0, 10.0, 190.0, 190.0, 10.0);
        let mut reg = FontRegistry::new();
        let mut rows: Vec<Row> = Vec::new();
        for _ in 0..4 {
            let cell = styled_cell(
                "Row",
                "Helvetica",
                10.0,
                black(),
                white(),
                true,
                180.0,
                60.0,
            );
            rows.push(Row {
                cells: vec![cell],
                height: 60.0,
            });
        }
        flow_table(&mut fl, &mut reg, &TableLayout { rows }, false);
        let pages = finish_flow_pages(&mut fl, &mut reg, "FooterTextTest", false);
        assert_eq!(pages.len(), 2);
        let p0 = page_str(&pages[0]);
        let p1 = page_str(&pages[1]);
        assert!(p0.contains("Page 1 of 2"), "page0: {p0:.160}");
        assert!(p1.contains("Page 2 of 2"), "page1: {p1:.160}");
        assert!(p0.contains("FooterTextTest"), "page0: {p0:.160}");

        // Trailing-empty-page rule: spacer-made empty page is dropped.
        let mut fl2 = new_flow(200.0, 200.0, 10.0, 190.0, 190.0, 10.0);
        let mut reg2 = FontRegistry::new();
        flow_spacer(&mut fl2, 1000.0);
        assert_eq!(fl2.pages.len(), 2);
        let pages2 = finish_flow_pages(&mut fl2, &mut reg2, "", false);
        assert_eq!(pages2.len(), 1);
        let only = page_str(&pages2[0]);
        assert!(only.contains("Page 1 of 1"), "page: {only:.160}");
    }

    #[test]
    fn watermark_prepended() {
        let out = add_watermark(b"ORIGINAL", "DRAFTME", "F1", 595.28, 841.89);
        let text = page_str(&out);
        assert!(text.contains("Tf"), "out: {text:.160}");
        assert!(text.contains("DRAFTME"), "out: {text:.160}");
        assert!(text.contains("ORIGINAL"), "out: {text:.160}");
        assert!(text.contains('Q'), "out: {text:.160}");
        // Watermark bytes precede the original content.
        assert!(out.ends_with(b"ORIGINAL"));

        // Embed path emits CID hex (c_tj_cid), not a literal string.
        let out_embed = add_watermark_embed(b"ORIGINAL", "DRAFTME", "", 595.28, 841.89, true);
        assert!(out_embed.ends_with(b"ORIGINAL"));
        assert!(out_embed.len() > b"ORIGINAL".len());
        assert!(page_str(&out_embed).contains("Tf"));
    }

    #[test]
    fn degenerate_inputs_do_not_panic() {
        // NaN / infinite sizes and widths: Blood formula outcome, no panic.
        assert!(wrap_text("", f64::NAN, f64::NAN).is_empty());
        let _ = wrap_text("abc", f64::NAN, f64::NAN);
        let _ = wrap_text("abc", f64::INFINITY, 10.0);
        let _ = wrap_text("héllo wörld", f64::NAN, 50.0);
        let _ = text_width("abc", f64::NAN);

        // Inverted margins and zero page size.
        let mut fl = new_flow(0.0, 0.0, 10.0, 5.0, 5.0, 10.0);
        let mut reg = FontRegistry::new();
        flow_table(&mut fl, &mut reg, &TableLayout { rows: Vec::new() }, false);
        assert_eq!(fl.pages.len(), 1);
        flow_text(&mut fl, &mut reg, "", "Helvetica", 0.0, false);
        flow_text(&mut fl, &mut reg, "x", "Helvetica", f64::NAN, false);
        flow_spacer(&mut fl, f64::NAN);
        let pages = finish_flow_pages(&mut fl, &mut reg, "", false);
        assert_eq!(pages.len(), 1);

        // Zero-size / empty-text / NaN-size cells in a table.
        let mut fl2 = new_flow(200.0, 200.0, 10.0, 190.0, 190.0, 10.0);
        let mut reg2 = FontRegistry::new();
        let nan_cell = styled_cell(
            "nan",
            "Helvetica",
            f64::NAN,
            black(),
            white(),
            false,
            0.0,
            0.0,
        );
        let empty_cell = styled_cell("", "", 0.0, black(), white(), true, 0.0, 0.0);
        let tbl = TableLayout {
            rows: vec![
                Row {
                    cells: vec![empty_cell, nan_cell],
                    height: 0.0,
                },
                Row {
                    cells: Vec::new(),
                    height: 0.0,
                },
            ],
        };
        flow_table(&mut fl2, &mut reg2, &tbl, true);
        let pages2 = finish_flow_pages(&mut fl2, &mut reg2, "foot", true);
        assert!(!pages2.is_empty());

        // Empty flow state finishes to zero pages without panicking.
        let mut empty_fl = FlowState {
            pages: Vec::new(),
            y: 0.0,
            x: 0.0,
            right: 0.0,
            top: 0.0,
            bottom: 0.0,
            page_w: 0.0,
            page_h: 0.0,
        };
        let mut reg3 = FontRegistry::new();
        assert!(finish_flow_pages(&mut empty_fl, &mut reg3, "f", false).is_empty());

        // Genuinely zero-height rows (size 0, pad 0): pagination must make
        // progress without spawning a page per row.
        let mut fl4 = new_flow(595.28, 841.89, 36.0, 559.28, 805.89, 36.0);
        let mut reg4 = FontRegistry::new();
        let zero_rows: Vec<Row> = (0..200)
            .map(|_| {
                let mut c = styled_cell("x", "Helvetica", 0.0, black(), white(), false, 0.0, 0.0);
                c.pad = 0.0;
                Row {
                    cells: vec![c],
                    height: 0.0,
                }
            })
            .collect();
        flow_table(&mut fl4, &mut reg4, &TableLayout { rows: zero_rows }, false);
        assert_eq!(fl4.pages.len(), 1);

        // Watermark degenerate inputs.
        assert!(add_watermark(b"", "", "", 0.0, -1.0).ends_with(b""));
        let wm = add_watermark_embed(b"abc", "x", "", f64::NAN, f64::NAN, true);
        assert!(wm.ends_with(b"abc"));
    }
}
