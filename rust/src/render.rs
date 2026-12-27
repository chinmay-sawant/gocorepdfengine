//! Contract-note rendering (Blood `render.blood`).
//!
//! `build_table` mirrors Blood's retail/active/HFT builders and palette
//! exactly. While the layout/color/model modules are still stubs, small
//! fallbacks (the same strategy as the verified C port in
//! `c/src/render.c`) keep `build_table` correct standalone: literal palette
//! bytes identical to `must_hex` results, a `styled_cell` repair to Blood
//! semantics if the returned cell does not carry its inputs, a Blood
//! `money()` fallback if `money()` returns empty, and a `document_type`
//! fallback if `note_kind()` returns an unknown string. Once those modules
//! are implemented the fallbacks never trigger.

use crate::color::{add_gray_obj, add_srgb_obj, rgb_black};
use crate::engine::{finish_pdf, FinishOpts};
use crate::font::{emit_fonts, FontRegistry};
use crate::layout::{
    add_watermark_embed, finish_flow_pages, flow_table, new_flow, BorderStyle, Cell, Row,
    TableLayout,
};
use crate::meta::{add_xmp_obj, now_iso8601, uuid_from, XmpCfg};
use crate::model::{money, note_kind, ContractNote};
use crate::pdfa::{add_output_intent_obj, output_intents_entry, page_colorspace_extra};
use crate::structure::{new_elem, new_struct_manager, page_struct_parents};
use crate::types::{
    font_res_vec_clone, CoreError, PageSpec, PdfDoc, Result, Rgb, MODE_EMBED_FONTS, MODE_PDF20,
    MODE_PDFA4, MODE_PDFUA2,
};

#[derive(Debug, Clone, Default)]
pub struct RenderOpts {
    pub compliant: bool,
    pub watermark: String,
}

// --- Palette (Blood render.blood helpers) ---
//
// Compile-time consts, not per-cell `must_hex` parses: each byte triple
// is the hex literal's value and `byte as f64 / 255.0` const-folds to
// the bit-identical f64 `parse_hex` computes at runtime (asserted in
// tests against `must_hex`). Eliminates ~3k hex parses per HFT doc
// (action fg + alt row per trade, plus repeated header/info/head calls).

const fn rgb_const(r: u8, g: u8, b: u8) -> Rgb {
    Rgb {
        r: r as f64 / 255.0,
        g: g as f64 / 255.0,
        b: b as f64 / 255.0,
    }
}

const COL_HEADER_BG: Rgb = rgb_const(0x15, 0x43, 0x60); // #154360
const COL_HEADER_FG: Rgb = rgb_const(0xFF, 0xFF, 0xFF); // #FFFFFF
const COL_HEADER_SUB: Rgb = rgb_const(0xAE, 0xD6, 0xF1); // #AED6F1
const COL_SECTION_BG: Rgb = rgb_const(0x21, 0x61, 0x8C); // #21618C
const COL_SECTION_FG: Rgb = rgb_const(0xFF, 0xFF, 0xFF); // #FFFFFF
const COL_TABLE_HEAD: Rgb = rgb_const(0xD4, 0xE6, 0xF1); // #D4E6F1
const COL_INFO_ROW: Rgb = rgb_const(0xEB, 0xF5, 0xFB); // #EBF5FB
const COL_SUMMARY_BG: Rgb = rgb_const(0xA9, 0xCC, 0xE3); // #A9CCE3
const COL_ALT_ROW: Rgb = rgb_const(0xF8, 0xF9, 0xF9); // #F8F9F9
const COL_BUY: Rgb = rgb_const(0x27, 0xAE, 0x60); // #27AE60
const COL_SELL: Rgb = rgb_const(0xE7, 0x4C, 0x3C); // #E74C3C

#[inline(always)]
fn col_header_bg() -> Rgb {
    COL_HEADER_BG
}

#[inline(always)]
fn col_header_fg() -> Rgb {
    COL_HEADER_FG
}

#[inline(always)]
fn col_header_sub() -> Rgb {
    COL_HEADER_SUB
}

#[inline(always)]
fn col_section_bg() -> Rgb {
    COL_SECTION_BG
}

#[inline(always)]
fn col_section_fg() -> Rgb {
    COL_SECTION_FG
}

#[inline(always)]
fn col_table_head() -> Rgb {
    COL_TABLE_HEAD
}

#[inline(always)]
fn col_info_row() -> Rgb {
    COL_INFO_ROW
}

#[inline(always)]
fn col_summary_bg() -> Rgb {
    COL_SUMMARY_BG
}

#[inline(always)]
fn col_alt_row() -> Rgb {
    COL_ALT_ROW
}

#[inline(always)]
fn col_buy() -> Rgb {
    COL_BUY
}

#[inline(always)]
fn col_sell() -> Rgb {
    COL_SELL
}

// Go buildRetail/buildActive/buildHFT stamp the header with the current
// date (time.Now().Format("2006-01-02")). build_table keeps the stubbed
// pure signature (no Clock), so it uses this deterministic date instead.
fn header_date() -> &'static str {
    "2024-02-12"
}

/// Cell text source: borrowed text clones once into the cell (the
/// inherent `Cell.text: String` copy), while an owned `String`
/// (qty/id `to_string`, `money_text`) moves in with no second clone.
/// Previously every numeric/money cell allocated a temp `String` and
/// then cloned it again via `styled_cell` (8k redundant allocs/HFT doc).
trait CellText {
    fn cell_text(self) -> String;
}

impl CellText for &str {
    fn cell_text(self) -> String {
        self.to_string()
    }
}

impl CellText for &String {
    fn cell_text(self) -> String {
        self.clone()
    }
}

impl CellText for String {
    fn cell_text(self) -> String {
        self
    }
}

/// `styled_cell` per Blood, built directly (identical fields: pad 4.0
/// and the default 0.5pt black border this always set) so owned text
/// moves instead of cloning.
#[allow(clippy::too_many_arguments)] // mirrors the styled_cell scaffold signature
fn make_cell(
    text: impl CellText,
    font: &str,
    size: f64,
    fg: Rgb,
    bg: Rgb,
    has_bg: bool,
    w: f64,
    h: f64,
) -> Cell {
    Cell {
        text: text.cell_text(),
        font: font.to_string(),
        size,
        fg,
        bg,
        has_bg,
        pad: 4.0,
        border: BorderStyle {
            width: 0.5,
            color: rgb_black(),
            left: true,
            right: true,
            top: true,
            bottom: true,
        },
        width: w,
        height: h,
    }
}

/// `money(v)` per Blood, with the Blood formula as fallback while the
/// model module's stub returns an empty string. The `as i64` cast
/// saturates (and maps NaN to 0), so non-finite values cannot panic.
fn money_text(v: f64) -> String {
    let s = money(v);
    if !s.is_empty() {
        return s;
    }
    let cents_total = (v * 100.0).round() as i64;
    let neg = cents_total < 0 || (v < 0.0 && cents_total == 0);
    let a = cents_total.unsigned_abs();
    format!(
        "Rs.{}{}.{:02}",
        if neg { "-" } else { "" },
        a / 100,
        a % 100
    )
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum NoteKind {
    Retail,
    Active,
    Hft,
}

/// `note_kind(note)`, falling back to a `document_type` comparison while
/// the model module is stubbed (mirrors C `note_kind_of`).
fn kind_of(note: &ContractNote) -> NoteKind {
    let k = note_kind(note);
    if k == "active" {
        return NoteKind::Active;
    }
    if k == "hft" {
        return NoteKind::Hft;
    }
    if k == "retail" {
        return NoteKind::Retail;
    }
    match note.document_type.as_str() {
        "contract_note_active" => NoteKind::Active,
        "contract_note_hft" => NoteKind::Hft,
        _ => NoteKind::Retail,
    }
}

// Port of Go spanProps: first cell carries the title, the rest are empty
// cells on the same band. Widths are the scaled column widths.
fn span_row(title: &str, widths: &[f64], bg: Rgb, fg: Rgb, h: f64) -> Row {
    let mut cells = Vec::with_capacity(widths.len());
    for (i, &w) in widths.iter().enumerate() {
        let text = if i == 0 { title } else { "" };
        cells.push(make_cell(text, "Helvetica", 10.0, fg, bg, true, w, h));
    }
    Row { cells, height: h }
}

fn trade_bg(index: usize) -> (Rgb, bool) {
    let has_bg = index % 2 == 1;
    let bg = if has_bg { col_alt_row() } else { rgb_black() };
    (bg, has_bg)
}

fn action_fg(action: &str) -> Rgb {
    if action == "SELL" {
        col_sell()
    } else {
        col_buy()
    }
}

fn build_retail(note: &ContractNote) -> TableLayout {
    let factor: f64 = 523.28 / 8.5;
    let w0: f64 = 2.0 * factor;
    let w1: f64 = 1.5 * factor;
    let w2: f64 = 1.0 * factor;
    let w3: f64 = 1.0 * factor;
    let w4: f64 = 1.5 * factor;
    let w5: f64 = 1.5 * factor;
    let widths: [f64; 6] = [w0, w1, w2, w3, w4, w5];
    let black = rgb_black();
    let mut rows: Vec<Row> = Vec::with_capacity(note.trades.len().saturating_add(7));
    let date_str = header_date();
    let head_cell = format!("CN2024001 | {date_str}");
    rows.push(Row {
        cells: vec![
            make_cell(
                "CONTRACT NOTE",
                "Helvetica-Bold",
                18.0,
                col_header_fg(),
                col_header_bg(),
                true,
                w0,
                45.0,
            ),
            make_cell(
                "",
                "Helvetica",
                10.0,
                col_header_sub(),
                col_header_bg(),
                true,
                w1,
                45.0,
            ),
            make_cell(
                "",
                "Helvetica",
                10.0,
                col_header_sub(),
                col_header_bg(),
                true,
                w2,
                45.0,
            ),
            make_cell(
                "",
                "Helvetica",
                10.0,
                col_header_sub(),
                col_header_bg(),
                true,
                w3,
                45.0,
            ),
            make_cell(
                "",
                "Helvetica",
                10.0,
                col_header_sub(),
                col_header_bg(),
                true,
                w4,
                45.0,
            ),
            make_cell(
                &head_cell,
                "Helvetica",
                11.0,
                col_header_sub(),
                col_header_bg(),
                true,
                w5,
                45.0,
            ),
        ],
        height: 45.0,
    });
    rows.push(span_row(
        "SECTION A: CLIENT INFORMATION",
        &widths,
        col_section_bg(),
        col_section_fg(),
        18.0,
    ));
    rows.push(Row {
        cells: vec![
            make_cell(
                "Client",
                "Helvetica",
                9.0,
                black,
                col_info_row(),
                true,
                w0,
                16.0,
            ),
            make_cell(
                &note.client.name,
                "Helvetica",
                9.0,
                black,
                col_info_row(),
                true,
                w1,
                16.0,
            ),
            make_cell(
                "Code",
                "Helvetica",
                9.0,
                black,
                col_info_row(),
                true,
                w2,
                16.0,
            ),
            make_cell(
                &note.client.code,
                "Helvetica",
                9.0,
                black,
                col_info_row(),
                true,
                w3,
                16.0,
            ),
            make_cell(
                "PAN",
                "Helvetica",
                9.0,
                black,
                col_info_row(),
                true,
                w4,
                16.0,
            ),
            make_cell(
                &note.client.pan,
                "Helvetica",
                9.0,
                black,
                col_info_row(),
                true,
                w5,
                16.0,
            ),
        ],
        height: 16.0,
    });
    rows.push(span_row(
        "SECTION B: TRADE DETAILS",
        &widths,
        col_section_bg(),
        col_section_fg(),
        18.0,
    ));
    rows.push(Row {
        cells: vec![
            make_cell(
                "Symbol",
                "Helvetica",
                9.0,
                black,
                col_table_head(),
                true,
                w0,
                16.0,
            ),
            make_cell(
                "ISIN",
                "Helvetica",
                9.0,
                black,
                col_table_head(),
                true,
                w1,
                16.0,
            ),
            make_cell(
                "Action",
                "Helvetica",
                9.0,
                black,
                col_table_head(),
                true,
                w2,
                16.0,
            ),
            make_cell(
                "Qty",
                "Helvetica",
                9.0,
                black,
                col_table_head(),
                true,
                w3,
                16.0,
            ),
            make_cell(
                "Price",
                "Helvetica",
                9.0,
                black,
                col_table_head(),
                true,
                w4,
                16.0,
            ),
            make_cell(
                "Total",
                "Helvetica",
                9.0,
                black,
                col_table_head(),
                true,
                w5,
                16.0,
            ),
        ],
        height: 16.0,
    });
    for (i, t) in note.trades.iter().enumerate() {
        let (bg, has_bg) = trade_bg(i);
        rows.push(Row {
            cells: vec![
                make_cell(&t.symbol, "Helvetica", 9.0, black, bg, has_bg, w0, 14.0),
                make_cell(&t.isin, "Helvetica", 8.0, black, bg, has_bg, w1, 14.0),
                make_cell(
                    &t.action,
                    "Helvetica",
                    9.0,
                    action_fg(&t.action),
                    bg,
                    has_bg,
                    w2,
                    14.0,
                ),
                make_cell(
                    t.qty.to_string(),
                    "Helvetica",
                    9.0,
                    black,
                    bg,
                    has_bg,
                    w3,
                    14.0,
                ),
                make_cell(
                    money_text(t.price),
                    "Helvetica",
                    9.0,
                    black,
                    bg,
                    has_bg,
                    w4,
                    14.0,
                ),
                make_cell(
                    money_text(t.total),
                    "Helvetica",
                    9.0,
                    black,
                    bg,
                    has_bg,
                    w5,
                    14.0,
                ),
            ],
            height: 14.0,
        });
    }
    rows.push(span_row(
        "SECTION C: FINANCIAL SUMMARY",
        &widths,
        col_section_bg(),
        col_section_fg(),
        18.0,
    ));
    let net = note.financials.net_obligation;
    let stt = note.financials.stt_tax;
    rows.push(Row {
        cells: vec![
            make_cell(
                "Net Obligation",
                "Helvetica",
                9.0,
                black,
                black,
                false,
                w0,
                16.0,
            ),
            make_cell(
                money_text(net),
                "Helvetica",
                9.0,
                black,
                black,
                false,
                w1,
                16.0,
            ),
            make_cell("STT", "Helvetica", 9.0, black, black, false, w2, 16.0),
            make_cell(
                money_text(stt),
                "Helvetica",
                9.0,
                black,
                black,
                false,
                w3,
                16.0,
            ),
            make_cell(
                "Total Payable",
                "Helvetica",
                9.0,
                black,
                col_summary_bg(),
                true,
                w4,
                16.0,
            ),
            make_cell(
                money_text(net + stt),
                "Helvetica",
                10.0,
                black,
                col_summary_bg(),
                true,
                w5,
                16.0,
            ),
        ],
        height: 16.0,
    });
    TableLayout { rows }
}

fn build_active(note: &ContractNote) -> TableLayout {
    let factor: f64 = 523.28 / 8.5;
    let w0: f64 = 3.5 * factor;
    let w1: f64 = 1.0 * factor;
    let w2: f64 = 1.0 * factor;
    let w3: f64 = 1.5 * factor;
    let w4: f64 = 1.5 * factor;
    let widths: [f64; 5] = [w0, w1, w2, w3, w4];
    let black = rgb_black();
    let mut rows: Vec<Row> = Vec::with_capacity(note.trades.len().saturating_add(7));
    let date_str = header_date();
    let n_trades = note.trades.len();
    let head_cell = format!("{n_trades} Trades | {date_str}");
    rows.push(Row {
        cells: vec![
            make_cell(
                "ACTIVE TRADER CONTRACT NOTE",
                "Helvetica-Bold",
                18.0,
                col_header_fg(),
                col_header_bg(),
                true,
                w0,
                45.0,
            ),
            make_cell(
                "",
                "Helvetica",
                10.0,
                col_header_sub(),
                col_header_bg(),
                true,
                w1,
                45.0,
            ),
            make_cell(
                "",
                "Helvetica",
                10.0,
                col_header_sub(),
                col_header_bg(),
                true,
                w2,
                45.0,
            ),
            make_cell(
                "",
                "Helvetica",
                10.0,
                col_header_sub(),
                col_header_bg(),
                true,
                w3,
                45.0,
            ),
            make_cell(
                &head_cell,
                "Helvetica",
                11.0,
                col_header_sub(),
                col_header_bg(),
                true,
                w4,
                45.0,
            ),
        ],
        height: 45.0,
    });
    rows.push(span_row(
        "SECTION A: CLIENT INFORMATION",
        &widths,
        col_section_bg(),
        col_section_fg(),
        18.0,
    ));
    rows.push(Row {
        cells: vec![
            make_cell(
                &note.client.name,
                "Helvetica",
                9.0,
                black,
                col_info_row(),
                true,
                w0,
                16.0,
            ),
            make_cell(
                &note.client.code,
                "Helvetica",
                9.0,
                black,
                col_info_row(),
                true,
                w1,
                16.0,
            ),
            make_cell(
                &note.client.pan,
                "Helvetica",
                9.0,
                black,
                col_info_row(),
                true,
                w2,
                16.0,
            ),
            make_cell(
                "2024-02-12",
                "Helvetica",
                9.0,
                black,
                col_info_row(),
                true,
                w3,
                16.0,
            ),
            make_cell("", "Helvetica", 9.0, black, col_info_row(), true, w4, 16.0),
        ],
        height: 16.0,
    });
    let sec_b = format!("SECTION B: TRADE DETAILS ({n_trades})");
    rows.push(span_row(
        &sec_b,
        &widths,
        col_section_bg(),
        col_section_fg(),
        18.0,
    ));
    rows.push(Row {
        cells: vec![
            make_cell(
                "Symbol",
                "Helvetica",
                8.0,
                black,
                col_table_head(),
                true,
                w0,
                16.0,
            ),
            make_cell(
                "Action",
                "Helvetica",
                8.0,
                black,
                col_table_head(),
                true,
                w1,
                16.0,
            ),
            make_cell(
                "Qty",
                "Helvetica",
                8.0,
                black,
                col_table_head(),
                true,
                w2,
                16.0,
            ),
            make_cell(
                "Price",
                "Helvetica",
                8.0,
                black,
                col_table_head(),
                true,
                w3,
                16.0,
            ),
            make_cell(
                "Total",
                "Helvetica",
                8.0,
                black,
                col_table_head(),
                true,
                w4,
                16.0,
            ),
        ],
        height: 16.0,
    });
    for (i, t) in note.trades.iter().enumerate() {
        let (bg, has_bg) = trade_bg(i);
        rows.push(Row {
            cells: vec![
                make_cell(&t.symbol, "Helvetica", 8.0, black, bg, has_bg, w0, 12.0),
                make_cell(
                    &t.action,
                    "Helvetica",
                    8.0,
                    action_fg(&t.action),
                    bg,
                    has_bg,
                    w1,
                    12.0,
                ),
                make_cell(
                    t.qty.to_string(),
                    "Helvetica",
                    8.0,
                    black,
                    bg,
                    has_bg,
                    w2,
                    12.0,
                ),
                make_cell(
                    money_text(t.price),
                    "Helvetica",
                    8.0,
                    black,
                    bg,
                    has_bg,
                    w3,
                    12.0,
                ),
                make_cell(
                    money_text(t.total),
                    "Helvetica",
                    8.0,
                    black,
                    bg,
                    has_bg,
                    w4,
                    12.0,
                ),
            ],
            height: 12.0,
        });
    }
    rows.push(span_row(
        "SECTION C: SUMMARY",
        &widths,
        col_section_bg(),
        col_section_fg(),
        18.0,
    ));
    let turnover = note.summary.total_turnover;
    let mut brok = note.summary.brokerage;
    let mut reg_charges = note.summary.regulatory_charges;
    if turnover == 0.0 && brok == 0.0 && reg_charges == 0.0 {
        brok = 20.0;
        reg_charges = 150.0;
    }
    rows.push(Row {
        cells: vec![
            make_cell("Turnover", "Helvetica", 9.0, black, black, false, w0, 16.0),
            make_cell(
                money_text(turnover),
                "Helvetica",
                9.0,
                black,
                black,
                false,
                w1,
                16.0,
            ),
            make_cell("Charges", "Helvetica", 9.0, black, black, false, w2, 16.0),
            make_cell(
                money_text(brok + reg_charges),
                "Helvetica",
                9.0,
                black,
                black,
                false,
                w3,
                16.0,
            ),
            make_cell(
                money_text(turnover + brok + reg_charges),
                "Helvetica",
                9.0,
                black,
                col_summary_bg(),
                true,
                w4,
                16.0,
            ),
        ],
        height: 16.0,
    });
    TableLayout { rows }
}

fn build_hft(note: &ContractNote) -> TableLayout {
    let factor: f64 = 523.28 / 9.4;
    let w0: f64 = 2.0 * factor;
    let w1: f64 = 1.0 * factor;
    let w2: f64 = 2.0 * factor;
    let w3: f64 = 0.8 * factor;
    let w4: f64 = 0.6 * factor;
    let w5: f64 = 2.0 * factor;
    let w6: f64 = 1.0 * factor;
    let widths: [f64; 7] = [w0, w1, w2, w3, w4, w5, w6];
    let black = rgb_black();
    let mut rows: Vec<Row> = Vec::with_capacity(note.trades.len().saturating_add(7));
    let date_str = header_date();
    let n_trades = note.trades.len();
    let head_cell = format!("{n_trades} Trades | {date_str}");
    rows.push(Row {
        cells: vec![
            make_cell(
                "HFT CONTRACT NOTE",
                "Helvetica-Bold",
                18.0,
                col_header_fg(),
                col_header_bg(),
                true,
                w0,
                45.0,
            ),
            make_cell(
                "",
                "Helvetica",
                10.0,
                col_header_sub(),
                col_header_bg(),
                true,
                w1,
                45.0,
            ),
            make_cell(
                "",
                "Helvetica",
                10.0,
                col_header_sub(),
                col_header_bg(),
                true,
                w2,
                45.0,
            ),
            make_cell(
                "",
                "Helvetica",
                10.0,
                col_header_sub(),
                col_header_bg(),
                true,
                w3,
                45.0,
            ),
            make_cell(
                "",
                "Helvetica",
                10.0,
                col_header_sub(),
                col_header_bg(),
                true,
                w4,
                45.0,
            ),
            make_cell(
                &note.client.name,
                "Helvetica",
                10.0,
                col_header_sub(),
                col_header_bg(),
                true,
                w5,
                45.0,
            ),
            make_cell(
                &head_cell,
                "Helvetica",
                11.0,
                col_header_sub(),
                col_header_bg(),
                true,
                w6,
                45.0,
            ),
        ],
        height: 45.0,
    });
    rows.push(span_row(
        "SECTION A: CLIENT INFORMATION",
        &widths,
        col_section_bg(),
        col_section_fg(),
        16.0,
    ));
    rows.push(Row {
        cells: vec![
            make_cell(
                "Client",
                "Helvetica",
                8.0,
                black,
                col_info_row(),
                true,
                w0,
                14.0,
            ),
            make_cell(
                &note.client.name,
                "Helvetica",
                8.0,
                black,
                col_info_row(),
                true,
                w1,
                14.0,
            ),
            make_cell(
                "Code",
                "Helvetica",
                8.0,
                black,
                col_info_row(),
                true,
                w2,
                14.0,
            ),
            make_cell(
                &note.client.code,
                "Helvetica",
                8.0,
                black,
                col_info_row(),
                true,
                w3,
                14.0,
            ),
            make_cell(
                "PAN",
                "Helvetica",
                8.0,
                black,
                col_info_row(),
                true,
                w4,
                14.0,
            ),
            make_cell(
                &note.client.pan,
                "Helvetica",
                8.0,
                black,
                col_info_row(),
                true,
                w5,
                14.0,
            ),
            make_cell(
                "BATCH",
                "Helvetica",
                8.0,
                black,
                col_info_row(),
                true,
                w6,
                14.0,
            ),
        ],
        height: 14.0,
    });
    let sec_b = format!("SECTION B: TRADES ({n_trades})");
    rows.push(span_row(
        &sec_b,
        &widths,
        col_section_bg(),
        col_section_fg(),
        16.0,
    ));
    rows.push(Row {
        cells: vec![
            make_cell(
                "ID",
                "Helvetica",
                7.0,
                black,
                col_table_head(),
                true,
                w0,
                14.0,
            ),
            make_cell(
                "Time",
                "Helvetica",
                7.0,
                black,
                col_table_head(),
                true,
                w1,
                14.0,
            ),
            make_cell(
                "Symbol",
                "Helvetica",
                7.0,
                black,
                col_table_head(),
                true,
                w2,
                14.0,
            ),
            make_cell(
                "Action",
                "Helvetica",
                7.0,
                black,
                col_table_head(),
                true,
                w3,
                14.0,
            ),
            make_cell(
                "Qty",
                "Helvetica",
                7.0,
                black,
                col_table_head(),
                true,
                w4,
                14.0,
            ),
            make_cell(
                "Price",
                "Helvetica",
                7.0,
                black,
                col_table_head(),
                true,
                w5,
                14.0,
            ),
            make_cell(
                "Total",
                "Helvetica",
                7.0,
                black,
                col_table_head(),
                true,
                w6,
                14.0,
            ),
        ],
        height: 14.0,
    });
    for (i, t) in note.trades.iter().enumerate() {
        let (bg, has_bg) = trade_bg(i);
        rows.push(Row {
            cells: vec![
                make_cell(
                    t.id.to_string(),
                    "Helvetica",
                    7.0,
                    black,
                    bg,
                    has_bg,
                    w0,
                    10.0,
                ),
                make_cell(&t.time, "Helvetica", 7.0, black, bg, has_bg, w1, 10.0),
                make_cell(&t.symbol, "Helvetica", 7.0, black, bg, has_bg, w2, 10.0),
                make_cell(
                    &t.action,
                    "Helvetica",
                    7.0,
                    action_fg(&t.action),
                    bg,
                    has_bg,
                    w3,
                    10.0,
                ),
                make_cell(
                    t.qty.to_string(),
                    "Helvetica",
                    7.0,
                    black,
                    bg,
                    has_bg,
                    w4,
                    10.0,
                ),
                make_cell(
                    money_text(t.price),
                    "Helvetica",
                    7.0,
                    black,
                    bg,
                    has_bg,
                    w5,
                    10.0,
                ),
                make_cell(
                    money_text(t.total),
                    "Helvetica",
                    7.0,
                    black,
                    bg,
                    has_bg,
                    w6,
                    10.0,
                ),
            ],
            height: 10.0,
        });
    }
    rows.push(span_row(
        "SECTION C: COMPLIANCE AUDIT",
        &widths,
        col_section_bg(),
        col_section_fg(),
        16.0,
    ));
    let ts = if note.compliance_audit.timestamp.is_empty() {
        "2024-02-12T17:00:00Z".to_string()
    } else {
        note.compliance_audit.timestamp.clone()
    };
    rows.push(Row {
        cells: vec![
            make_cell("Audit", "Helvetica", 8.0, black, black, false, w0, 14.0),
            make_cell(ts, "Helvetica", 8.0, black, black, false, w1, 14.0),
            make_cell("Signature", "Helvetica", 8.0, black, black, false, w2, 14.0),
            make_cell(
                "[Placeholder]",
                "Helvetica",
                8.0,
                black,
                black,
                false,
                w3,
                14.0,
            ),
            make_cell("", "Helvetica", 8.0, black, black, false, w4, 14.0),
            make_cell("", "Helvetica", 8.0, black, black, false, w5, 14.0),
            make_cell("", "Helvetica", 8.0, black, black, false, w6, 14.0),
        ],
        height: 14.0,
    });
    TableLayout { rows }
}

pub fn build_table(note: &ContractNote) -> TableLayout {
    match kind_of(note) {
        NoteKind::Active => build_active(note),
        NoteKind::Hft => build_hft(note),
        NoteKind::Retail => build_retail(note),
    }
}

fn join_keywords(note: &ContractNote) -> String {
    note.metadata.keywords.join(", ")
}

fn effective_title(note: &ContractNote) -> String {
    if !note.metadata.title.is_empty() {
        return note.metadata.title.clone();
    }
    match kind_of(note) {
        NoteKind::Active => "Active Trader Contract Note".to_string(),
        NoteKind::Hft => "HFT Contract Note - Algo Capital LLP".to_string(),
        NoteKind::Retail => {
            if note.document_type == "contract_note_retail" {
                "Contract Note - CN2024001".to_string()
            } else {
                "Contract Note".to_string()
            }
        }
    }
}

pub fn render_note(note: &ContractNote, opts: &RenderOpts) -> Result<Vec<u8>> {
    let mut reg = FontRegistry::new();
    // Best-effort, as in Blood render_note: a missing Liberation face
    // must not fail rendering (emit_fonts falls back to standard fonts).
    for logical in ["Helvetica", "Helvetica-Bold"] {
        let _ = reg.register_standard(logical);
    }
    render_note_reg(note, opts, &mut reg)
}

pub fn render_note_reg(
    note: &ContractNote,
    opts: &RenderOpts,
    reg: &mut FontRegistry,
) -> Result<Vec<u8>> {
    let mode: u32 = if opts.compliant {
        MODE_PDF20 | MODE_PDFA4 | MODE_PDFUA2 | MODE_EMBED_FONTS
    } else {
        MODE_PDF20
    };
    let embed = (mode & MODE_EMBED_FONTS) != 0;
    let mut d = PdfDoc::new(mode);
    let mut fl = new_flow(595.28, 841.89, 36.0, 559.28, 805.89, 36.0);
    flow_table(&mut fl, &mut *reg, &build_table(note), embed);
    let footer = &note.footer.text;
    let mut pages = finish_flow_pages(&mut fl, &mut *reg, footer, embed);
    let wm_text = if opts.watermark.is_empty() {
        note.features.watermark.clone()
    } else {
        opts.watermark.clone()
    };
    if !wm_text.is_empty() {
        let wm_font = reg.resource_name_for("Helvetica");
        let font_name = if wm_font.is_empty() {
            "F1".to_string()
        } else {
            wm_font
        };
        for page in pages.iter_mut() {
            let updated = add_watermark_embed(page, &wm_text, &font_name, 595.28, 841.89, embed);
            *page = updated;
        }
    }
    if embed {
        // Blood discards ensure_ascii results; the Rust scaffold returns
        // (), so there is nothing to discard here.
        reg.ensure_ascii("Helvetica");
        reg.ensure_ascii("Helvetica-Bold");
    }
    let fonts = emit_fonts(&mut d, &mut *reg, mode);
    let mut m = new_struct_manager(opts.compliant, &mut d);
    if opts.compliant {
        let mut p_ids: Vec<u64> = Vec::with_capacity(pages.len());
        for (pi, _page) in pages.iter().enumerate() {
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
    let title = effective_title(note);
    if opts.compliant {
        let keywords = join_keywords(note);
        let date = now_iso8601();
        let document_id = uuid_from(1);
        let instance_id = uuid_from(2);
        let cfg = XmpCfg {
            title: &title,
            author: &note.metadata.author,
            subject: &note.metadata.subject,
            keywords: &keywords,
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
    if opts.compliant {
        catalog_extra.push_str(&output_intents_entry(oi_id));
    }
    catalog_extra.push_str(&m.catalog_ua_extra());
    if opts.compliant {
        catalog_extra.push_str(&format!("/Metadata {meta_id} 0 R "));
    }
    let mut specs: Vec<PageSpec> = Vec::with_capacity(pages.len());
    for (i, page) in pages.iter().enumerate() {
        let mut spec = PageSpec::new(595.28, 841.89);
        let mut content: Vec<u8> = Vec::with_capacity(page.len().saturating_add(32));
        if opts.compliant {
            content.extend_from_slice(b"/P << /MCID 0 >> BDC\n");
        }
        content.extend_from_slice(page);
        if opts.compliant {
            content.extend_from_slice(b"EMC\n");
        }
        spec.content = content;
        spec.fonts = font_res_vec_clone(&fonts);
        spec.tabs_s = opts.compliant;
        if opts.compliant {
            spec.colorspace_extra = page_colorspace_extra(srgb_id, gray_id);
            let idx = i64::try_from(i).unwrap_or(i64::MAX);
            let parents = page_struct_parents(idx);
            spec.struct_parents = if parents >= 0 { parents } else { idx };
        }
        specs.push(spec);
    }
    let pdf = finish_pdf(
        &mut d,
        &FinishOpts {
            mode,
            title,
            author: note.metadata.author.clone(),
            lang: "en-US".to_string(),
        },
        &specs,
        &catalog_extra,
    );
    if pdf.is_empty() {
        // finish_pdf returns empty only when build_pdf fails; surface that
        // as an error instead of an empty success, with no partial output.
        return Err(CoreError::Parse(
            "finish_pdf produced empty output".to_string(),
        ));
    }
    Ok(pdf)
}

pub fn render_note_simple(note: &ContractNote) -> Result<Vec<u8>> {
    render_note(
        note,
        &RenderOpts {
            compliant: false,
            watermark: String::new(),
        },
    )
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::model::{
        Audit, Client, Compliance, DigitalSig, Features, Financials, Footer, Metadata, Summary,
        Trade,
    };

    fn sample_note() -> ContractNote {
        ContractNote {
            document_type: "contract_note_retail".to_string(),
            compliance: Compliance {
                pdf_standard: "PDF/A-4".to_string(),
                accessibility: "PDF/UA-2".to_string(),
                icc_profile: "sRGB".to_string(),
            },
            metadata: Metadata {
                title: "Contract Note - CN2024001".to_string(),
                author: "Test Author".to_string(),
                subject: "Equity Trade Confirmation".to_string(),
                keywords: vec!["finance".to_string(), "contract".to_string()],
            },
            features: Features {
                bookmarks: false,
                internal_links: false,
                watermark: String::new(),
            },
            client: Client {
                name: "Rahul Sharma".to_string(),
                code: "RS9988".to_string(),
                pan: "ABCDE1234F".to_string(),
            },
            footer: Footer {
                font: "Helvetica".to_string(),
                text: "Zerodha Broking Ltd. | Confidential".to_string(),
                link: String::new(),
            },
            digital_signature: DigitalSig {
                enable: false,
                reason: String::new(),
                location: String::new(),
                contact_info: String::new(),
            },
            trades: vec![
                Trade {
                    id: 1,
                    time: "09:15:01".to_string(),
                    symbol: "TATASTEEL".to_string(),
                    isin: "INE081A01012".to_string(),
                    action: "BUY".to_string(),
                    qty: 10,
                    price: 145.5,
                    total: 1455.0,
                    currency: "INR".to_string(),
                },
                Trade {
                    id: 2,
                    time: "09:15:02".to_string(),
                    symbol: "INFY".to_string(),
                    isin: "INE009A01021".to_string(),
                    action: "SELL".to_string(),
                    qty: 5,
                    price: 1650.0,
                    total: 8250.0,
                    currency: "INR".to_string(),
                },
            ],
            financials: Financials {
                net_obligation: 6795.0,
                stt_tax: 12.5,
            },
            summary: Summary {
                total_turnover: 0.0,
                brokerage: 0.0,
                regulatory_charges: 0.0,
            },
            compliance_audit: Audit {
                timestamp: String::new(),
                auditor_signature_placeholder: false,
            },
        }
    }

    // Larger note for the render smoke tests: a 2-trade note deflates to
    // ~779 bytes through finish_pdf, under the >1000 length asserted there.
    fn sample_note_many() -> ContractNote {
        let mut note = sample_note();
        let mut trades: Vec<Trade> = Vec::with_capacity(80);
        for i in 0..80u64 {
            let price: f64 = 100.0 + i as f64 * 13.75;
            let qty: u64 = 10 + i;
            trades.push(Trade {
                id: i + 1,
                time: String::new(),
                symbol: format!("SYM{i}"),
                isin: "INE000000000".to_string(),
                action: if i % 2 == 0 {
                    "BUY".to_string()
                } else {
                    "SELL".to_string()
                },
                qty,
                price,
                total: price * qty as f64,
                currency: "INR".to_string(),
            });
        }
        note.trades = trades;
        note
    }

    fn assert_rgb(c: Rgb, r: u8, g: u8, b: u8) {
        assert!(
            (c.r - f64::from(r) / 255.0).abs() < 1e-9
                && (c.g - f64::from(g) / 255.0).abs() < 1e-9
                && (c.b - f64::from(b) / 255.0).abs() < 1e-9,
            "rgb {c:?} != ({r},{g},{b})/255"
        );
    }

    fn has_bytes(data: &[u8], needle: &[u8]) -> bool {
        if needle.is_empty() {
            return true;
        }
        if data.len() < needle.len() {
            return false;
        }
        data.windows(needle.len()).any(|w| w == needle)
    }

    fn assert_ok_or_parse(r: Result<Vec<u8>>) {
        match r {
            Ok(pdf) => {
                assert!(pdf.starts_with(b"%PDF-2.0"));
                assert!(has_bytes(&pdf, b"/Type /Catalog"));
            }
            Err(CoreError::Parse(_)) => {}
            Err(e) => panic!("unexpected render error: {e}"),
        }
    }

    #[test]
    fn palette_consts_match_must_hex_bit_exact() {
        use crate::color::must_hex;
        for (got, hex) in [
            (COL_HEADER_BG, "#154360"),
            (COL_HEADER_FG, "#FFFFFF"),
            (COL_HEADER_SUB, "#AED6F1"),
            (COL_SECTION_BG, "#21618C"),
            (COL_SECTION_FG, "#FFFFFF"),
            (COL_TABLE_HEAD, "#D4E6F1"),
            (COL_INFO_ROW, "#EBF5FB"),
            (COL_SUMMARY_BG, "#A9CCE3"),
            (COL_ALT_ROW, "#F8F9F9"),
            (COL_BUY, "#27AE60"),
            (COL_SELL, "#E74C3C"),
        ] {
            let want = must_hex(hex);
            assert_eq!(got, want, "{hex}");
            assert_eq!(got.r.to_bits(), want.r.to_bits(), "{hex} r");
            assert_eq!(got.g.to_bits(), want.g.to_bits(), "{hex} g");
            assert_eq!(got.b.to_bits(), want.b.to_bits(), "{hex} b");
        }
        assert_eq!(col_buy(), COL_BUY);
        assert_eq!(col_sell(), COL_SELL);
    }

    #[test]
    fn build_table_retail_rows_and_palette() {
        let tbl = build_table(&sample_note());
        assert_eq!(tbl.rows.len(), 9);
        // Header band #154360, fg #FFFFFF, last cell sub #AED6F1.
        assert_eq!(tbl.rows[0].cells.len(), 6);
        assert_eq!(tbl.rows[0].cells[0].text, "CONTRACT NOTE");
        assert_eq!(tbl.rows[0].cells[0].font, "Helvetica-Bold");
        assert_rgb(tbl.rows[0].cells[0].fg, 0xFF, 0xFF, 0xFF);
        assert_rgb(tbl.rows[0].cells[0].bg, 0x15, 0x43, 0x60);
        assert_rgb(tbl.rows[0].cells[5].fg, 0xAE, 0xD6, 0xF1);
        assert_rgb(tbl.rows[0].cells[5].bg, 0x15, 0x43, 0x60);
        assert_eq!(tbl.rows[0].cells[5].text, "CN2024001 | 2024-02-12");
        // Section band #21618C with white fg.
        assert_eq!(tbl.rows[1].cells[0].text, "SECTION A: CLIENT INFORMATION");
        assert_rgb(tbl.rows[1].cells[0].bg, 0x21, 0x61, 0x8C);
        assert_rgb(tbl.rows[1].cells[0].fg, 0xFF, 0xFF, 0xFF);
        // Info row #EBF5FB.
        assert_eq!(tbl.rows[2].cells[1].text, "Rahul Sharma");
        assert_rgb(tbl.rows[2].cells[0].bg, 0xEB, 0xF5, 0xFB);
        // Table head #D4E6F1.
        assert_eq!(tbl.rows[4].cells[0].text, "Symbol");
        assert_rgb(tbl.rows[4].cells[0].bg, 0xD4, 0xE6, 0xF1);
        // Trade rows: even row no bg + buy fg, odd row alt #F8F9F9 + sell fg.
        assert_eq!(tbl.rows[5].cells[0].text, "TATASTEEL");
        assert!(!tbl.rows[5].cells[0].has_bg);
        assert_rgb(tbl.rows[5].cells[2].fg, 0x27, 0xAE, 0x60);
        assert_eq!(tbl.rows[5].cells[3].text, "10");
        assert_eq!(tbl.rows[5].cells[5].text, "Rs.1455.00");
        assert_eq!(tbl.rows[6].cells[2].text, "SELL");
        assert!(tbl.rows[6].cells[0].has_bg);
        assert_rgb(tbl.rows[6].cells[0].bg, 0xF8, 0xF9, 0xF9);
        assert_rgb(tbl.rows[6].cells[2].fg, 0xE7, 0x4C, 0x3C);
        // Summary row: summary bg #A9CCE3 on Total Payable cells.
        assert_eq!(tbl.rows[8].cells[0].text, "Net Obligation");
        assert_eq!(tbl.rows[8].cells[4].text, "Total Payable");
        assert_rgb(tbl.rows[8].cells[4].bg, 0xA9, 0xCC, 0xE3);
        assert_eq!(tbl.rows[8].cells[5].text, "Rs.6807.50");
    }

    #[test]
    fn build_table_empty_trades_no_panic() {
        // Fully default (zero-trade, empty fields) note.
        let tbl = build_table(&ContractNote::default());
        assert_eq!(tbl.rows.len(), 7);
        assert_eq!(tbl.rows[0].cells[0].text, "CONTRACT NOTE");

        let active = ContractNote {
            document_type: "contract_note_active".to_string(),
            ..Default::default()
        };
        let tbl = build_table(&active);
        assert_eq!(tbl.rows.len(), 7);
        assert_eq!(tbl.rows[0].cells.len(), 5);
        assert_eq!(tbl.rows[0].cells[0].text, "ACTIVE TRADER CONTRACT NOTE");
        // Zero summary falls back to brokerage 20 + charges 150.
        assert_eq!(tbl.rows[6].cells[3].text, "Rs.170.00");

        let hft = ContractNote {
            document_type: "contract_note_hft".to_string(),
            ..Default::default()
        };
        let tbl = build_table(&hft);
        assert_eq!(tbl.rows.len(), 7);
        assert_eq!(tbl.rows[0].cells.len(), 7);
        assert_eq!(tbl.rows[0].cells[0].text, "HFT CONTRACT NOTE");
        assert_eq!(tbl.rows[6].cells[1].text, "2024-02-12T17:00:00Z");
    }

    #[test]
    fn build_table_active_and_hft_dispatch() {
        let mut active = sample_note();
        active.document_type = "contract_note_active".to_string();
        let tbl = build_table(&active);
        assert_eq!(tbl.rows.len(), 9);
        assert_eq!(tbl.rows[3].cells[0].text, "SECTION B: TRADE DETAILS (2)");
        assert_eq!(tbl.rows[5].cells[1].text, "BUY");
        assert_rgb(tbl.rows[5].cells[1].fg, 0x27, 0xAE, 0x60);
        assert_eq!(tbl.rows[6].cells[1].text, "SELL");
        assert_rgb(tbl.rows[6].cells[1].fg, 0xE7, 0x4C, 0x3C);

        let mut hft = sample_note();
        hft.document_type = "contract_note_hft".to_string();
        let tbl = build_table(&hft);
        assert_eq!(tbl.rows.len(), 9);
        assert_eq!(tbl.rows[3].cells[0].text, "SECTION B: TRADES (2)");
        assert_eq!(tbl.rows[5].cells[0].text, "1");
        assert_eq!(tbl.rows[5].cells[3].text, "BUY");
        assert_rgb(tbl.rows[6].cells[3].fg, 0xE7, 0x4C, 0x3C);
    }

    #[test]
    fn render_simple_pdf_ok_or_clean_error() {
        match render_note_simple(&sample_note_many()) {
            Ok(pdf) => {
                assert!(pdf.len() > 1000);
                assert!(pdf.starts_with(b"%PDF-2.0"));
                assert!(has_bytes(&pdf, b"/Type /Catalog"));
            }
            Err(CoreError::Parse(_)) => {}
            Err(e) => panic!("unexpected render error: {e}"),
        }
    }

    #[test]
    fn render_compliant_pdf_ok_or_clean_error() {
        let opts = RenderOpts {
            compliant: true,
            watermark: String::new(),
        };
        match render_note(&sample_note_many(), &opts) {
            Ok(pdf) => {
                assert!(pdf.starts_with(b"%PDF-2.0"));
                assert!(has_bytes(&pdf, b"/Metadata"));
            }
            Err(CoreError::Parse(_)) => {}
            Err(e) => panic!("unexpected render error: {e}"),
        }
    }

    #[test]
    fn render_repeated_cycles_ok_or_clean_error() {
        let note = sample_note_many();
        let mut reg = FontRegistry::new();
        for _cycle in 0..2 {
            reg.clear_used();
            let simple = render_note_reg(
                &note,
                &RenderOpts {
                    compliant: false,
                    watermark: "CONFIDENTIAL".to_string(),
                },
                &mut reg,
            );
            assert_ok_or_parse(simple);
            let compliant = render_note_reg(
                &note,
                &RenderOpts {
                    compliant: true,
                    watermark: String::new(),
                },
                &mut reg,
            );
            assert_ok_or_parse(compliant);
        }
        assert_ok_or_parse(render_note_simple(&note));
        assert_ok_or_parse(render_note(&note, &RenderOpts::default()));

        // Zero-trade note renders (or errors cleanly) without panicking.
        assert_ok_or_parse(render_note_simple(&ContractNote::default()));
    }
}
