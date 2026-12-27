module main

import math
import strconv

pub struct BorderStyle {
pub mut:
	width  f64
	color  RGB
	left   bool
	right  bool
	top    bool
	bottom bool
}

pub struct Cell {
pub mut:
	text   string
	font   string
	size   f64
	fg     RGB
	bg     RGB
	has_bg bool
	pad    f64
	border BorderStyle
	width  f64
	height f64
}

pub struct Row {
pub mut:
	cells  []Cell
	height f64
}

pub struct TableLayout {
pub mut:
	rows []Row
}

pub struct CellProps {
pub mut:
	font   string
	size   f64
	bold   bool
	italic bool
	align  u64
	bl     bool
	br     bool
	bt     bool
	bb     bool
}

pub struct FlowState {
pub mut:
	pages  []string
	y      f64
	x      f64
	right  f64
	top    f64
	bottom f64
	page_w f64
	page_h f64
}

fn layout_default_props() CellProps {
	return CellProps{
		font:   'Helvetica'
		size:   10.0
		bold:   false
		italic: false
		align:  align_left
		bl:     true
		br:     true
		bt:     true
		bb:     true
	}
}

fn layout_part_or(parts []string, i int) string {
	if i >= 0 && i < parts.len {
		return parts[i]
	}
	return ''
}

fn layout_style_digit(s string, idx int) bool {
	if idx >= 0 && idx < s.len {
		return s[idx] == u8(49)
	}
	return false
}

fn layout_border_on(parts []string, i int) bool {
	v := layout_part_or(parts, i)
	return v == '1' || v == 'true'
}

// layout_is_ascii reports whether every byte is < 128, so byte
// indexes equal rune indexes (fast path for wrap_text/text_width).
fn layout_is_ascii(s string) bool {
	for i in 0 .. s.len {
		if s[i] >= 128 {
			return false
		}
	}
	return true
}

// layout_rune_count counts runes without allocating a []rune array
// (text.runes() allocated len+1 slots per call). ASCII is just
// s.len. Non-ASCII uses runes_iterator(), the same V UTF-8 decoder
// as runes(), so invalid sequences count exactly as before (each
// stray byte of an overlong/invalid sequence is one U+FFFD — e.g.
// [0xC1,0xA1] counts 2, not the 1 a non-continuation-byte count
// would give).
fn layout_rune_count(s string) int {
	if layout_is_ascii(s) {
		return s.len
	}
	mut n := 0
	for _ in s.runes_iterator() {
		n += 1
	}
	return n
}

fn layout_slice_runes(runes []rune, from int, to int) string {
	mut lo := from
	mut hi := to
	if lo < 0 {
		lo = 0
	}
	if hi > runes.len {
		hi = runes.len
	}
	if lo >= hi {
		return ''
	}
	return runes[lo..hi].string()
}

fn layout_draw_text_line(mut cb ContentBuilder, res string, txt string, size f64, color RGB, x f64, y f64, embed bool) {
	cb.c_rg(color.r, color.g, color.b)
	cb.c_bt()
	cb.c_tf(res, size)
	cb.c_td(x, y)
	if embed {
		cb.c_tj_cid(txt)
	} else {
		cb.c_tj(txt)
	}
	cb.c_et()
}

fn layout_border_line(mut cb ContentBuilder, color RGB, width f64, x1 f64, y1 f64, x2 f64,
	y2 f64) {
	cb.c_rg_stroke(color.r, color.g, color.b)
	cb.c_w(width)
	cb.c_m(x1, y1)
	cb.c_l(x2, y2)
	cb.c_stroke()
}

// default_border returns the Blood default border style: 0.5pt black, all sides on.
pub fn default_border() BorderStyle {
	return BorderStyle{
		width:  0.5
		color:  RGB{ r: 0.0, g: 0.0, b: 0.0 }
		left:   true
		right:  true
		top:    true
		bottom: true
	}
}

// styled_cell builds a cell with Blood defaults: pad 4.0 and default_border().
pub fn styled_cell(text string, font string, size f64, fg RGB, bg RGB, has_bg bool, w f64, h f64) Cell {
	return Cell{
		text:   text
		font:   font
		size:   size
		fg:     fg
		bg:     bg
		has_bg: has_bg
		pad:    4.0
		border: default_border()
		width:  w
		height: h
	}
}

// parse_props parses `font:size:style:align:L:R:T:B`; malformed input yields defaults.
pub fn parse_props(s string) CellProps {
	if s == '' {
		return layout_default_props()
	}
	parts := s.split(':')
	if parts.len != 8 {
		return layout_default_props()
	}
	font_raw := layout_part_or(parts, 0)
	font_name := if font_raw.len > 0 { font_raw } else { 'Helvetica' }
	mut parsed_size := strconv.atof64(layout_part_or(parts, 1)) or { 10.0 }
	if math.is_nan(parsed_size) || math.is_inf(parsed_size, 0) {
		parsed_size = 10.0
	}
	style := layout_part_or(parts, 2)
	bold_word := style.contains('bold') || style.contains('Bold') || style.contains('BOLD')
	italic_word := style.contains('italic') || style.contains('Italic')
		|| style.contains('ITALIC') || style.contains('oblique') || style.contains('Oblique')
		|| style.contains('OBLIQUE')
	bold_digit := style.len == 3 && layout_style_digit(style, 0)
	italic_digit := style.len == 3 && layout_style_digit(style, 1)
	bold := bold_word || bold_digit
	italic := italic_word || italic_digit
	align_s := layout_part_or(parts, 3)
	align_v := if align_s == 'center' || align_s == 'centre' {
		align_center
	} else if align_s == 'right' {
		align_right
	} else {
		align_left
	}
	return CellProps{
		font:   font_name
		size:   parsed_size
		bold:   bold
		italic: italic
		align:  align_v
		bl:     layout_border_on(parts, 4)
		br:     layout_border_on(parts, 5)
		bt:     layout_border_on(parts, 6)
		bb:     layout_border_on(parts, 7)
	}
}

// text_width estimates width as rune_count * size * 0.52 (Blood metric).
pub fn text_width(text string, size f64) f64 {
	factor := 0.52
	return f64(layout_rune_count(text)) * size * factor
}

// layout_wrap_ascii is wrap_text for all-ASCII text: byte indexes are
// rune indexes, so lines slice the original string directly — no
// []rune array (text.runes()) and no per-line []rune->string convert.
fn layout_wrap_ascii(text string, size f64, max_width f64) []string {
	total := text.len
	mut lines := []string{}
	mut start := 0
	factor := 0.52
	for start < total {
		if total - start == 1 {
			lines << text[start..total]
			break
		}
		mut end := start + 1
		for end <= total && f64(end - start) * size * factor <= max_width {
			end += 1
		}
		if end > total {
			lines << text[start..total]
			break
		}
		mut break_at := end - 1
		mut i := end - 1
		for i > start && i < total {
			if text[i] == u8(32) {
				break_at = i
				break
			}
			i -= 1
		}
		if break_at <= start {
			break_at = start + 1
		}
		lines << text[start..break_at]
		start = break_at
		for start < total && text[start] == u8(32) {
			start += 1
		}
	}
	return lines
}

// wrap_text wraps text to max_width on rune boundaries (Blood algorithm).
pub fn wrap_text(text string, size f64, max_width f64) []string {
	if max_width <= 0.0 || text_width(text, size) <= max_width {
		return [text]
	}
	if layout_is_ascii(text) {
		return layout_wrap_ascii(text, size, max_width)
	}
	runes := text.runes()
	total := runes.len
	mut lines := []string{}
	mut start := 0
	factor := 0.52
	for start < total {
		if total - start == 1 {
			lines << layout_slice_runes(runes, start, total)
			break
		}
		mut end := start + 1
		for end <= total && f64(end - start) * size * factor <= max_width {
			end += 1
		}
		if end > total {
			lines << layout_slice_runes(runes, start, total)
			break
		}
		mut break_at := end - 1
		mut i := end - 1
		for i > start && i < runes.len {
			if runes[i] == ` ` {
				break_at = i
				break
			}
			i -= 1
		}
		if break_at <= start {
			break_at = start + 1
		}
		lines << layout_slice_runes(runes, start, break_at)
		start = break_at
		for start < total && runes[start] == ` ` {
			start += 1
		}
	}
	return lines
}

// new_flow starts a flow with one empty page and the cursor at the top margin.
pub fn new_flow(page_w f64, page_h f64, x f64, right f64, top f64, bottom f64) FlowState {
	return FlowState{
		pages:  ['']
		y:      top
		x:      x
		right:  right
		top:    top
		bottom: bottom
		page_w: page_w
		page_h: page_h
	}
}

// flow_table draws a table into the flow, breaking pages between rows.
pub fn flow_table(mut fl FlowState, mut reg FontRegistry, tbl TableLayout, embed bool) {
	mut current_page := ''
	if fl.pages.len > 0 {
		current_page = fl.pages.pop()
	}
	mut cb := content_from_string(current_page)
	content_w := fl.right - fl.x
	// Font resource name for a repeated cell font (every cell in a
	// bench table is Helvetica): cache the last lookup instead of
	// rescanning the registry per cell. track_text stays per cell.
	mut cached_font := ''
	mut cached_res := ''
	mut have_cached_res := false
	for row in tbl.rows {
		n_cells := row.cells.len
		mut explicit_sum := 0.0
		mut explicit_count := 0
		for cell in row.cells {
			if cell.width > 0.0 {
				explicit_sum += cell.width
				explicit_count += 1
			}
		}
		mut widths := []f64{}
		if n_cells > 0 {
			if explicit_count == n_cells && explicit_sum > 0.0 {
				scale := content_w / explicit_sum
				for cell in row.cells {
					widths << cell.width * scale
				}
			} else if explicit_count > 0 {
				remaining := content_w - explicit_sum
				implicit_count := n_cells - explicit_count
				share := if implicit_count > 0 && remaining > 0.0 {
					remaining / f64(implicit_count)
				} else {
					0.0
				}
				for cell in row.cells {
					w := if cell.width > 0.0 { cell.width } else { share }
					widths << w
				}
			} else {
				share2 := content_w / f64(n_cells)
				for _ in 0 .. n_cells {
					widths << share2
				}
			}
		}
		mut cell_lines := [][]string{}
		mut max_cell_h := 0.0
		for hi in 0 .. n_cells {
			cell0 := row.cells[hi]
			cw0 := if hi < widths.len { widths[hi] } else { 0.0 }
			avail := cw0 - cell0.pad * 2.0
			lines0 := wrap_text(cell0.text, cell0.size, avail)
			ch := if cell0.height > 0.0 {
				cell0.height
			} else {
				f64(lines0.len) * cell0.size * 1.3 + cell0.pad * 2.0
			}
			cell_lines << lines0
			if ch > max_cell_h {
				max_cell_h = ch
			}
		}
		row_h := if row.height > 0.0 { row.height } else { max_cell_h }
		if fl.y - row_h < fl.bottom && cb.buf.len > 0 {
			fl.pages << cb.buf.bytestr()
			cb.buf.clear()
			fl.y = fl.top
		}
		cell_top := fl.y
		row_bottom := cell_top - row_h
		mut cell_x := fl.x
		for ci in 0 .. n_cells {
			cell := row.cells[ci]
			cw := if ci < widths.len { widths[ci] } else { 0.0 }
			track_text(mut reg, cell.font, cell.text)
			mut font_res := ''
			if have_cached_res && cell.font == cached_font {
				font_res = cached_res
			} else {
				res := resource_name_for(reg, cell.font)
				font_res = if res.len == 0 { 'F1' } else { res }
				cached_font = cell.font
				cached_res = font_res
				have_cached_res = true
			}
			if cell.has_bg {
				cb.c_rg(cell.bg.r, cell.bg.g, cell.bg.b)
				cb.c_re(cell_x, row_bottom, cw, row_h)
				cb.c_f()
			}
			lines := if ci < cell_lines.len { cell_lines[ci] } else { []string{} }
			mut line_index := 0
			for line in lines {
				if line.len > 0 {
					step_v := cell.size * 1.3
					baseline := cell_top - cell.pad - cell.size - f64(line_index) * step_v
					tx := cell_x + cell.pad
					layout_draw_text_line(mut cb, font_res, line, cell.size, cell.fg, tx,
						baseline, embed)
				}
				line_index += 1
			}
			if cell.border.left {
				layout_border_line(mut cb, cell.border.color, cell.border.width, cell_x,
					row_bottom, cell_x, cell_top)
			}
			if cell.border.right {
				layout_border_line(mut cb, cell.border.color, cell.border.width, cell_x + cw,
					row_bottom, cell_x + cw, cell_top)
			}
			if cell.border.top {
				layout_border_line(mut cb, cell.border.color, cell.border.width, cell_x,
					cell_top, cell_x + cw, cell_top)
			}
			if cell.border.bottom {
				layout_border_line(mut cb, cell.border.color, cell.border.width, cell_x,
					row_bottom, cell_x + cw, row_bottom)
			}
			cell_x += cw
		}
		fl.y = fl.y - row_h
	}
	fl.pages << cb.buf.bytestr()
}

// flow_text draws wrapped text lines into the flow, breaking pages as needed.
pub fn flow_text(mut fl FlowState, mut reg FontRegistry, text string, font string, size f64, embed bool) {
	mut current_page := ''
	if fl.pages.len > 0 {
		current_page = fl.pages.pop()
	}
	mut cb := content_from_string(current_page)
	track_text(mut reg, font, text)
	res := resource_name_for(reg, font)
	font_res := if res.len == 0 { 'F1' } else { res }
	avail := fl.right - fl.x
	lines := wrap_text(text, size, avail)
	step_v := size * 1.3
	black := RGB{ r: 0.0, g: 0.0, b: 0.0 }
	for line in lines {
		if fl.y - step_v < fl.bottom && cb.buf.len > 0 {
			fl.pages << cb.buf.bytestr()
			cb.buf.clear()
			fl.y = fl.top
		}
		if line.len > 0 {
			baseline := fl.y - size
			layout_draw_text_line(mut cb, font_res, line, size, black, fl.x, baseline, embed)
		}
		fl.y = fl.y - step_v
	}
	fl.pages << cb.buf.bytestr()
}

// flow_spacer advances the cursor by h, starting a fresh page past the bottom margin.
pub fn flow_spacer(mut fl FlowState, h f64) {
	fl.y = fl.y - h
	if fl.y < fl.bottom {
		fl.pages << ''
		fl.y = fl.top
	}
}

fn layout_watermark_with(content string, text string, font_name string, page_w f64, page_h f64, embed bool) string {
	fname := if font_name == '' { 'F1' } else { font_name }
	mut cb := new_content()
	cb.c_artifact_top()
	cb.c_q_save()
	gray_v := 0.85
	cb.c_rg(gray_v, gray_v, gray_v)
	cb.c_rg_stroke(gray_v, gray_v, gray_v)
	cb.c_bt()
	cb.c_tf(fname, 74.0)
	cos_v := 0.71
	neg_v := 0.0 - cos_v
	tx_v := page_w * 0.2
	ty_v := page_h * 0.3
	cb.c_tm(cos_v, cos_v, neg_v, cos_v, tx_v, ty_v)
	if embed {
		cb.c_tj_cid(text)
	} else {
		cb.c_tj(text)
	}
	cb.c_et()
	cb.c_q_restore()
	cb.c_emc()
	return cb.buf.bytestr() + content
}

// add_watermark prepends a diagonal 0.71-gray watermark (literal Tj) to content.
pub fn add_watermark(content string, text string, font_name string, page_w f64, page_h f64) string {
	return layout_watermark_with(content, text, font_name, page_w, page_h, false)
}

// add_watermark_embed is add_watermark with CID (embed) or literal text output.
pub fn add_watermark_embed(content string, text string, font_name string, page_w f64, page_h f64, embed bool) string {
	return layout_watermark_with(content, text, font_name, page_w, page_h, embed)
}

// finish_flow_pages drops a trailing empty page, stamps footer and `Page X of Y`, returns pages.
pub fn finish_flow_pages(mut fl FlowState, mut reg FontRegistry, footer string, embed bool) []string {
	if fl.pages.len > 1 {
		last_len := fl.pages[fl.pages.len - 1].len
		if last_len == 0 {
			dropped_page := fl.pages.pop()
			if dropped_page.len > 0 {
				fl.pages << dropped_page
			}
		}
	}
	total := fl.pages.len
	mut out := []string{}
	res := resource_name_for(reg, 'Helvetica')
	font_res := if res.len == 0 { 'F1' } else { res }
	gray_rgb := RGB{ r: 0.5, g: 0.5, b: 0.5 }
	// Footer ops are page-independent except x for the page line:
	// hoist the footer width/track out of the per-page loop (it was
	// recomputed and re-tracked per page), and build only the small
	// footer suffix in one reused builder. The old path reseeded a
	// builder per page (page string -> bytes copy) and copied back
	// via bytestr() (2 extra full-page copies); now each page is
	// copied once, in the single `page + suffix` concat.
	mut footer_fx0 := 0.0
	if footer != '' {
		track_text(mut reg, 'Helvetica', footer)
		fw := text_width(footer, 8.0)
		footer_fx0 = (fl.x + fl.right) / 2.0 - fw / 2.0
	}
	mut cb := new_content()
	for page_i in 0 .. total {
		page := fl.pages[page_i]
		cb.buf.clear()
		if footer != '' {
			layout_draw_text_line(mut cb, font_res, footer, 8.0, gray_rgb, footer_fx0,
				24.0, embed)
		}
		page_num := page_i + 1
		page_str := 'Page ${page_num} of ${total}'
		track_text(mut reg, 'Helvetica', page_str)
		pw := text_width(page_str, 8.0)
		px0 := fl.right - pw
		layout_draw_text_line(mut cb, font_res, page_str, 8.0, gray_rgb, px0, 24.0, embed)
		out << page + cb.buf.bytestr()
	}
	fl.pages = out.clone()
	return out
}
