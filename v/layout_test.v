module main

fn test_layout_default_border_and_styled_cell_cycles() {
	b := default_border()
	assert b.width == 0.5
	assert b.color.r == 0.0 && b.color.g == 0.0 && b.color.b == 0.0
	assert b.left && b.right && b.top && b.bottom

	black := RGB{ r: 0.0, g: 0.0, b: 0.0 }
	white := RGB{ r: 1.0, g: 1.0, b: 1.0 }
	mut cells := []Cell{}
	for _ in 0 .. 3 {
		cells << styled_cell('Hi', 'Helvetica', 11.0, black, white, true, 50.0, 20.0)
	}
	assert cells.len == 3
	for c in cells {
		assert c.text == 'Hi'
		assert c.font == 'Helvetica'
		assert c.size == 11.0
		assert c.fg.r == 0.0 && c.bg.r == 1.0 && c.has_bg
		assert c.pad == 4.0
		assert c.width == 50.0 && c.height == 20.0
		assert c.border.width == 0.5 && c.border.left && c.border.bottom
	}
	// Mutating one cell's border must not leak into later styled cells.
	cells[0].border.width = 9.0
	cells[0].border.left = false
	fresh := styled_cell('Again', 'Helvetica', 10.0, black, white, false, 0.0, 0.0)
	assert fresh.border.width == 0.5
	assert fresh.border.left
}

fn test_layout_parse_props_variants() {
	p := parse_props('Helvetica:12:110:centre:true:1:true:0')
	assert p.font == 'Helvetica'
	assert p.size == 12.0
	assert p.bold && p.italic
	assert p.align == align_center
	assert p.bl && p.br && p.bt && !p.bb

	c := parse_props('Times:9:bold italic:right:0:0:0:0')
	assert c.font == 'Times' && c.size == 9.0
	assert c.bold && c.italic
	assert c.align == align_right
	assert !c.bl && !c.br && !c.bt && !c.bb

	// Style digits: only a 3-byte style reads digits; third digit ignored.
	bold_only := parse_props('Helvetica:10:100:left:1:1:1:1')
	assert bold_only.bold && !bold_only.italic
	italic_only := parse_props('Helvetica:10:010:left:1:1:1:1')
	assert !italic_only.bold && italic_only.italic
	third_only := parse_props('Helvetica:10:001:left:1:1:1:1')
	assert !third_only.bold && !third_only.italic
	short_style := parse_props('Helvetica:10:11:left:1:1:1:1')
	assert !short_style.bold && !short_style.italic

	// Word forms are case-sensitive in the Blood sense.
	assert parse_props('Helvetica:10:Bold:left:1:1:1:1').bold
	assert parse_props('Helvetica:10:BOLD:left:1:1:1:1').bold
	assert !parse_props('Helvetica:10:bOlD:left:1:1:1:1').bold
	assert parse_props('Helvetica:10:Oblique:left:1:1:1:1').italic
	assert parse_props('Helvetica:10:OBLIQUE:left:1:1:1:1').italic
	assert parse_props('Helvetica:10:ITALIC:left:1:1:1:1').italic

	// Align: unknown / wrong-case values fall back to left.
	assert parse_props('Helvetica:10:000:center:1:1:1:1').align == align_center
	assert parse_props('Helvetica:10:000:Center:1:1:1:1').align == align_left
	assert parse_props('Helvetica:10:000:justify:1:1:1:1').align == align_left
	assert parse_props('Helvetica:10:000::1:1:1:1').align == align_left

	// Borders: only exactly "1" or "true" count.
	bo := parse_props('Helvetica:10:000:left:True:TRUE:yes:01')
	assert !bo.bl && !bo.br && !bo.bt && !bo.bb
	bo2 := parse_props('Helvetica:10:000:left:true:0:1:')
	assert bo2.bl && !bo2.br && bo2.bt && !bo2.bb

	// Empty font falls back to Helvetica; other fields still parsed.
	ef := parse_props(':12:110:center:1:0:1:0')
	assert ef.font == 'Helvetica'
	assert ef.size == 12.0 && ef.bold && ef.italic
	assert ef.align == align_center
}

fn test_layout_parse_props_malformed() {
	for s in ['', 'garbage', 'a:b:c', 'a:b:c:d:e:f:g:h:i', ':', ':::::::'] {
		d := parse_props(s)
		if s == ':::::::' {
			// 8 empty parts: defaults via per-field fallbacks.
			assert d.font == 'Helvetica'
			assert d.size == 10.0
			assert !d.bl && !d.br && !d.bt && !d.bb
			continue
		}
		assert d.font == 'Helvetica', s
		assert d.size == 10.0, s
		assert !d.bold && !d.italic, s
		assert d.align == align_left, s
		assert d.bl && d.br && d.bt && d.bb, s
	}
	// Bad size falls back to 10 without discarding the other fields.
	bad_size := parse_props('Helvetica:abc:000:left:1:1:1:1')
	assert bad_size.size == 10.0
	assert bad_size.bl && bad_size.bb
	assert parse_props('Helvetica::000:left:1:1:1:1').size == 10.0
	assert parse_props('Helvetica:0:000:left:1:1:1:1').size == 0.0
	assert parse_props('Helvetica:1e999:000:left:1:1:1:1').size == 10.0
	assert parse_props('Helvetica:nan:000:left:1:1:1:1').size == 10.0
	assert parse_props('Helvetica:-3:000:left:1:1:1:1').size == -3.0
}

fn test_layout_text_width_unicode() {
	assert text_width('hello', 10.0) > 25.9 && text_width('hello', 10.0) < 26.1
	ascii_w := text_width('hello', 10.0)
	assert text_width('héllo', 10.0) == ascii_w
	assert text_width('a😀b', 10.0) == text_width('abc', 10.0)
	assert text_width('', 10.0) == 0.0
	assert text_width('hello', 0.0) == 0.0
	assert text_width('hello', -10.0) < 0.0
	assert text_width('hello', 1.0e308) > 0.0
}

fn test_layout_text_width_invalid_utf8() {
	// Rune counting must match the old runes()-based count for invalid
	// UTF-8: each stray byte is one U+FFFD. A non-continuation-byte
	// count would give 1 for both sequences below and fail here.
	assert text_width([u8(0xC1), u8(0xA1)].bytestr(), 10.0) == text_width('ab', 10.0)
	assert text_width([u8(0xE0), u8(0x80), u8(0x80)].bytestr(), 10.0) == text_width('abc', 10.0)
	assert text_width([u8(0xFF), u8(0x41), u8(0xC3)].bytestr(), 10.0) == text_width('abc', 10.0)
	// wrap_text on invalid bytes takes the rune path and must not panic
	// or split a sequence; every emitted line is non-empty or the input.
	lines := wrap_text([u8(0xC1), u8(0xA1), u8(0x20), u8(0x61), u8(0x62)].bytestr(), 10.0, 12.0)
	assert lines.len >= 1
}

fn test_layout_wrap_text() {
	fitted := wrap_text('hello world', 10.0, 1000.0)
	assert fitted.len == 1 && fitted[0] == 'hello world'

	wrapped := wrap_text('hello world foo', 10.0, 60.0)
	assert wrapped.len == 2
	assert wrapped[0] == 'hello world'
	assert wrapped[1] == 'foo'

	long_word := wrap_text('abcdefgh', 10.0, 20.0)
	assert long_word.len == 3
	assert long_word[0] == 'abc'
	assert long_word[1] == 'def'
	assert long_word[2] == 'gh'

	empty_fit := wrap_text('', 10.0, 100.0)
	assert empty_fit.len == 1 && empty_fit[0] == ''

	// Degenerate widths / sizes return the text unwrapped (Blood rule).
	assert wrap_text('hello world', 10.0, 0.0)[0] == 'hello world'
	assert wrap_text('hello world', 10.0, -5.0)[0] == 'hello world'
	assert wrap_text('hello world', 0.0, 10.0)[0] == 'hello world'
	assert wrap_text('hello world', -10.0, 10.0)[0] == 'hello world'

	// A single rune wider than the box still makes progress, one per line.
	tiny := wrap_text('ab', 10.0, 3.0)
	assert tiny.len == 2 && tiny[0] == 'a' && tiny[1] == 'b'

	// Trailing spaces are consumed by the wrap, not emitted as a blank line.
	trail := wrap_text('hello world     ', 10.0, 60.0)
	assert trail.len == 1 && trail[0] == 'hello world'

	// Unicode wraps on rune boundaries: accented letters count as one rune
	// and are never split mid-sequence.
	uni := wrap_text('héllo wörld foo', 10.0, 60.0)
	assert uni.len == 2
	assert uni[0] == 'héllo wörld'
	assert uni[1] == 'foo'
	emoji := wrap_text('a😀b😀c', 10.0, 11.0)
	assert emoji.len >= 2
	for line in emoji {
		assert line.len > 0
	}
}

fn test_layout_new_flow_and_spacer() {
	mut fl := new_flow(595.28, 841.89, 36.0, 559.28, 805.89, 36.0)
	assert fl.pages.len == 1 && fl.pages[0] == ''
	assert fl.y == 805.89 && fl.x == 36.0 && fl.right == 559.28
	assert fl.top == 805.89 && fl.bottom == 36.0
	assert fl.page_w == 595.28 && fl.page_h == 841.89

	flow_spacer(mut fl, 100.0)
	assert fl.pages.len == 1
	assert fl.y == 705.89

	flow_spacer(mut fl, 10000.0)
	assert fl.pages.len == 2
	assert fl.y == fl.top

	// Negative and zero spacers are harmless.
	flow_spacer(mut fl, -50.0)
	flow_spacer(mut fl, 0.0)
	assert fl.pages.len == 2
}

fn test_layout_flow_table_basic() {
	mut fl := new_flow(595.28, 841.89, 36.0, 559.28, 805.89, 36.0)
	mut reg := new_registry()
	black := RGB{ r: 0.0, g: 0.0, b: 0.0 }
	white := RGB{ r: 1.0, g: 1.0, b: 1.0 }
	cell1 := styled_cell('Hello', 'Helvetica', 10.0, black, white, true, 100.0, 20.0)
	cell2 := styled_cell('World', 'Helvetica', 10.0, black, white, true, 100.0, 20.0)
	tbl := TableLayout{
		rows: [Row{ cells: [cell1, cell2], height: 20.0 }]
	}
	flow_table(mut fl, mut reg, tbl, false)
	assert fl.pages.len == 1
	page := fl.pages[0]
	assert page.contains('Tf')
	assert page.contains('Tj')
	assert page.contains(' re')
	assert page.contains('Hello')
	assert page.contains('World')
	assert fl.y == 805.89 - 20.0
}

fn test_layout_flow_table_multipage_big() {
	mut fl := new_flow(200.0, 200.0, 10.0, 190.0, 190.0, 10.0)
	mut reg := new_registry()
	black := RGB{ r: 0.0, g: 0.0, b: 0.0 }
	white := RGB{ r: 1.0, g: 1.0, b: 1.0 }
	mut rows := []Row{}
	for i in 0 .. 40 {
		label := if i == 39 { 'LastRowXYZ' } else { 'Row${i}' }
		cell := styled_cell(label, 'Helvetica', 10.0, black, white, true, 180.0, 60.0)
		rows << Row{
			cells:  [cell]
			height: 60.0
		}
	}
	flow_table(mut fl, mut reg, TableLayout{ rows: rows }, false)
	// 180pt of usable height fits 3 rows of 60pt per page.
	assert fl.pages.len > 5
	last := fl.pages[fl.pages.len - 1]
	assert last.contains('LastRowXYZ')
	assert last.contains('Tj')
}

fn test_layout_flow_table_edge_cases() {
	black := RGB{ r: 0.0, g: 0.0, b: 0.0 }
	white := RGB{ r: 1.0, g: 1.0, b: 1.0 }

	// Empty table: current page is put back, still exactly one page.
	mut fl := new_flow(200.0, 200.0, 10.0, 190.0, 190.0, 10.0)
	mut reg := new_registry()
	flow_table(mut fl, mut reg, TableLayout{}, false)
	assert fl.pages.len == 1

	// Row with zero cells and a row with an empty-text cell.
	mut rows := []Row{}
	rows << Row{ cells: []Cell{}, height: 10.0 }
	rows << Row{
		cells:  [styled_cell('', 'Helvetica', 10.0, black, white, true, 100.0, 20.0)]
		height: 20.0
	}
	flow_table(mut fl, mut reg, TableLayout{ rows: rows }, false)
	assert fl.pages.len == 1

	// Mixed explicit / implicit widths and a zero-width column.
	mut fl2 := new_flow(200.0, 200.0, 10.0, 190.0, 190.0, 10.0)
	mut reg2 := new_registry()
	mixed := TableLayout{
		rows: [Row{
			cells: [
				styled_cell('Fixed', 'Helvetica', 10.0, black, white, false, 90.0, 0.0),
				styled_cell('Flexy', 'Helvetica', 10.0, black, white, false, 0.0, 0.0),
				styled_cell('Zero', 'Helvetica', 10.0, black, white, false, -40.0, 0.0),
			]
		}]
	}
	flow_table(mut fl2, mut reg2, mixed, false)
	assert fl2.pages.len == 1
	assert fl2.pages[0].contains('Fixed')
	assert fl2.pages[0].contains('Flexy')

	// Zero content width (right == x): wraps degenerate, still no panic.
	mut fl3 := new_flow(200.0, 200.0, 100.0, 100.0, 190.0, 10.0)
	mut reg3 := new_registry()
	zw := TableLayout{
		rows: [Row{
			cells: [styled_cell('Nowidth', 'Helvetica', 10.0, black, white, true, 0.0, 0.0)]
		}]
	}
	flow_table(mut fl3, mut reg3, zw, false)
	assert fl3.pages.len >= 1
	assert fl3.pages[0].contains('Nowidth')

	// A hand-made empty FlowState must not panic and gains one page.
	mut fl4 := FlowState{}
	mut reg4 := new_registry()
	flow_table(mut fl4, mut reg4, zw, false)
	assert fl4.pages.len == 1
}

fn test_layout_flow_text() {
	mut fl := new_flow(595.28, 841.89, 36.0, 559.28, 805.89, 36.0)
	mut reg := new_registry()
	flow_text(mut fl, mut reg, 'Alpha beta gamma delta', 'Helvetica', 10.0, false)
	assert fl.pages.len == 1
	assert fl.pages[0].contains('Alpha')
	assert fl.pages[0].contains('Tf')

	// Empty text: page retained, cursor still advances one leading step.
	mut fl2 := new_flow(200.0, 200.0, 10.0, 190.0, 190.0, 10.0)
	mut reg2 := new_registry()
	flow_text(mut fl2, mut reg2, '', 'Helvetica', 10.0, false)
	assert fl2.pages.len == 1
	assert fl2.y == 190.0 - 13.0

	// Huge size: one rune per line, one line per page after the first draw.
	mut fl3 := new_flow(200.0, 200.0, 10.0, 190.0, 190.0, 10.0)
	mut reg3 := new_registry()
	flow_text(mut fl3, mut reg3, 'abc', 'Helvetica', 1000000.0, false)
	assert fl3.pages.len == 3

	// Negative / zero sizes do not hang or panic.
	mut fl4 := new_flow(200.0, 200.0, 10.0, 190.0, 190.0, 10.0)
	mut reg4 := new_registry()
	flow_text(mut fl4, mut reg4, 'some text here', 'Helvetica', 0.0, false)
	flow_text(mut fl4, mut reg4, 'some text here', 'Helvetica', -5.0, false)
	assert fl4.pages.len >= 1
}

fn test_layout_flow_text_many_pages() {
	mut fl := new_flow(200.0, 200.0, 10.0, 190.0, 190.0, 10.0)
	mut reg := new_registry()
	mut text := ''
	for _ in 0 .. 400 {
		text += 'word '
	}
	flow_text(mut fl, mut reg, text, 'Helvetica', 10.0, false)
	assert fl.pages.len > 2
	assert fl.pages[0].contains('word')

	pages := finish_flow_pages(mut fl, mut reg, 'FootMark', false)
	assert pages.len == fl.pages.len
	assert pages[0].contains('FootMark')
	assert pages[0].contains('Page 1 of ${pages.len}')
}

fn test_layout_finish_flow_pages() {
	black := RGB{ r: 0.0, g: 0.0, b: 0.0 }
	white := RGB{ r: 1.0, g: 1.0, b: 1.0 }
	mut fl := new_flow(200.0, 200.0, 10.0, 190.0, 190.0, 10.0)
	mut reg := new_registry()
	mut rows := []Row{}
	for _ in 0 .. 4 {
		cell := styled_cell('Row', 'Helvetica', 10.0, black, white, true, 180.0, 60.0)
		rows << Row{
			cells:  [cell]
			height: 60.0
		}
	}
	flow_table(mut fl, mut reg, TableLayout{ rows: rows }, false)
	pages := finish_flow_pages(mut fl, mut reg, 'FooterTextTest', false)
	assert pages.len == 2
	assert pages[0].contains('Page 1 of 2')
	assert pages[1].contains('Page 2 of 2')
	assert pages[0].contains('FooterTextTest')
	// Flow is left valid: its pages are the finished pages.
	assert fl.pages.len == 2
	assert fl.pages[0] == pages[0]
	assert fl.pages[1] == pages[1]

	// Trailing empty page from a spacer overflow is dropped.
	mut fl2 := new_flow(200.0, 200.0, 10.0, 190.0, 190.0, 10.0)
	mut reg2 := new_registry()
	flow_spacer(mut fl2, 1000.0)
	assert fl2.pages.len == 2
	pages2 := finish_flow_pages(mut fl2, mut reg2, '', false)
	assert pages2.len == 1
	assert pages2[0].contains('Page 1 of 1')
	assert fl2.pages.len == 1

	// Single empty page still gets its Page line; empty FlowState yields none.
	mut fl3 := new_flow(200.0, 200.0, 10.0, 190.0, 190.0, 10.0)
	mut reg3 := new_registry()
	pages3 := finish_flow_pages(mut fl3, mut reg3, '', false)
	assert pages3.len == 1
	assert pages3[0].contains('Page 1 of 1')

	mut fl4 := FlowState{}
	mut reg4 := new_registry()
	pages4 := finish_flow_pages(mut fl4, mut reg4, 'Foot', false)
	assert pages4.len == 0
	assert fl4.pages.len == 0
}

fn test_layout_watermark() {
	out := add_watermark('ORIGINAL', 'DRAFTME', 'F1', 595.28, 841.89)
	assert out.contains('Tf')
	assert out.contains('Tm')
	assert out.contains('DRAFTME')
	assert out.contains('ORIGINAL')
	assert out.contains('/Artifact')
	assert out.contains('Q')
	// Watermark is prepended before the original content.
	draft_idx := out.index('DRAFTME') or { -1 }
	orig_idx := out.index('ORIGINAL') or { -1 }
	assert draft_idx >= 0
	assert draft_idx < orig_idx

	// Empty font name falls back to F1.
	out2 := add_watermark('BODY', 'MARK', '', 595.28, 841.89)
	assert out2.contains('/F1')
	assert out2.contains('MARK')
	assert out2.contains('BODY')

	// Empty text / zero page size: still prefix + content, no panic.
	out3 := add_watermark('BODY', '', 'F1', 0.0, 0.0)
	assert out3.contains('BODY')
	assert out3.contains('Tf')

	// Embed variant uses CID hexstring output instead of a literal Tj.
	out4 := add_watermark_embed('BODY', 'ME', 'F9', 595.28, 841.89, true)
	assert out4.contains('/F9')
	assert out4.contains('004D0045')
	assert out4.contains('BODY')
	out5 := add_watermark('BODY', 'ME', 'F9', 595.28, 841.89)
	assert out5.contains('(ME)')
}
