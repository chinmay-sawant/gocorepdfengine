module main

// Port of blood/render.blood: contract-note table builders (retail/active/hft
// shapes with the Blood/Go palette) plus the render entry points that flow
// the table, apply the watermark, emit fonts/structure/metadata and finish
// the PDF.

pub struct RenderOpts {
pub:
	compliant bool
	watermark string
}

// Palette (Go engine/color theme via must_hex): section #21618C, header band
// #154360, buy #27AE60, sell #E74C3C, alt row #F8F9F9.
fn col_header_bg() RGB {
	return must_hex('#154360')
}

fn col_header_fg() RGB {
	return must_hex('#FFFFFF')
}

fn col_header_sub() RGB {
	return must_hex('#AED6F1')
}

fn col_section_bg() RGB {
	return must_hex('#21618C')
}

fn col_section_fg() RGB {
	return must_hex('#FFFFFF')
}

fn col_table_head() RGB {
	return must_hex('#D4E6F1')
}

fn col_info_row() RGB {
	return must_hex('#EBF5FB')
}

fn col_summary_bg() RGB {
	return must_hex('#A9CCE3')
}

fn col_alt_row() RGB {
	return must_hex('#F8F9F9')
}

fn col_buy() RGB {
	return must_hex('#27AE60')
}

fn col_sell() RGB {
	return must_hex('#E74C3C')
}

// Go buildRetail/buildActive/buildHFT stamp the header with the current
// date (time.Now().Format("2006-01-02")). build_table keeps the stubbed
// pure signature (no Clock), so it uses this deterministic date instead.
fn header_date() string {
	return '2024-02-12'
}

// Port of Go spanProps: first cell carries the title, the rest are empty
// cells on the same band. Widths are the scaled column widths.
fn span_row(title string, widths []f64, bg RGB, fg RGB, h f64) Row {
	mut cells := []Cell{}
	for i in 0 .. widths.len {
		w := widths[i] or { 0.0 }
		if i == 0 {
			cells << styled_cell(title, 'Helvetica', 10.0, fg, bg, true, w, h)
		} else {
			cells << styled_cell('', 'Helvetica', 10.0, fg, bg, true, w, h)
		}
	}
	return Row{
		cells:  cells
		height: h
	}
}

fn build_retail(note ContractNote) TableLayout {
	factor := 523.28 / 8.5
	w0 := 2.0 * factor
	w1 := 1.5 * factor
	w2 := 1.0 * factor
	w3 := 1.0 * factor
	w4 := 1.5 * factor
	w5 := 1.5 * factor
	widths := [w0, w1, w2, w3, w4, w5]
	mut rows := []Row{}
	date_str := header_date()
	head_cell := 'CN2024001 | ${date_str}'
	rows << Row{
		cells:  [
			styled_cell('CONTRACT NOTE', 'Helvetica-Bold', 18.0, col_header_fg(), col_header_bg(), true, w0, 45.0),
			styled_cell('', 'Helvetica', 10.0, col_header_sub(), col_header_bg(), true, w1, 45.0),
			styled_cell('', 'Helvetica', 10.0, col_header_sub(), col_header_bg(), true, w2, 45.0),
			styled_cell('', 'Helvetica', 10.0, col_header_sub(), col_header_bg(), true, w3, 45.0),
			styled_cell('', 'Helvetica', 10.0, col_header_sub(), col_header_bg(), true, w4, 45.0),
			styled_cell(head_cell, 'Helvetica', 11.0, col_header_sub(), col_header_bg(), true, w5, 45.0),
		]
		height: 45.0
	}
	rows << span_row('SECTION A: CLIENT INFORMATION', widths, col_section_bg(), col_section_fg(), 18.0)
	rows << Row{
		cells:  [
			styled_cell('Client', 'Helvetica', 9.0, rgb_black(), col_info_row(), true, w0, 16.0),
			styled_cell(note.client.name, 'Helvetica', 9.0, rgb_black(), col_info_row(), true, w1, 16.0),
			styled_cell('Code', 'Helvetica', 9.0, rgb_black(), col_info_row(), true, w2, 16.0),
			styled_cell(note.client.code, 'Helvetica', 9.0, rgb_black(), col_info_row(), true, w3, 16.0),
			styled_cell('PAN', 'Helvetica', 9.0, rgb_black(), col_info_row(), true, w4, 16.0),
			styled_cell(note.client.pan, 'Helvetica', 9.0, rgb_black(), col_info_row(), true, w5, 16.0),
		]
		height: 16.0
	}
	rows << span_row('SECTION B: TRADE DETAILS', widths, col_section_bg(), col_section_fg(), 18.0)
	rows << Row{
		cells:  [
			styled_cell('Symbol', 'Helvetica', 9.0, rgb_black(), col_table_head(), true, w0, 16.0),
			styled_cell('ISIN', 'Helvetica', 9.0, rgb_black(), col_table_head(), true, w1, 16.0),
			styled_cell('Action', 'Helvetica', 9.0, rgb_black(), col_table_head(), true, w2, 16.0),
			styled_cell('Qty', 'Helvetica', 9.0, rgb_black(), col_table_head(), true, w3, 16.0),
			styled_cell('Price', 'Helvetica', 9.0, rgb_black(), col_table_head(), true, w4, 16.0),
			styled_cell('Total', 'Helvetica', 9.0, rgb_black(), col_table_head(), true, w5, 16.0),
		]
		height: 16.0
	}
	for i, t in note.trades {
		mut bg := rgb_black()
		has_bg := i % 2 == 1
		if has_bg {
			bg = col_alt_row()
		}
		mut afg := col_buy()
		if t.action == 'SELL' {
			afg = col_sell()
		}
		rows << Row{
			cells:  [
				styled_cell(t.symbol, 'Helvetica', 9.0, rgb_black(), bg, has_bg, w0, 14.0),
				styled_cell(t.isin, 'Helvetica', 8.0, rgb_black(), bg, has_bg, w1, 14.0),
				styled_cell(t.action, 'Helvetica', 9.0, afg, bg, has_bg, w2, 14.0),
				styled_cell('${t.qty}', 'Helvetica', 9.0, rgb_black(), bg, has_bg, w3, 14.0),
				styled_cell(money(t.price), 'Helvetica', 9.0, rgb_black(), bg, has_bg, w4, 14.0),
				styled_cell(money(t.total), 'Helvetica', 9.0, rgb_black(), bg, has_bg, w5, 14.0),
			]
			height: 14.0
		}
	}
	rows << span_row('SECTION C: FINANCIAL SUMMARY', widths, col_section_bg(), col_section_fg(), 18.0)
	net := note.financials.net_obligation
	stt := note.financials.stt_tax
	rows << Row{
		cells:  [
			styled_cell('Net Obligation', 'Helvetica', 9.0, rgb_black(), rgb_black(), false, w0, 16.0),
			styled_cell(money(net), 'Helvetica', 9.0, rgb_black(), rgb_black(), false, w1, 16.0),
			styled_cell('STT', 'Helvetica', 9.0, rgb_black(), rgb_black(), false, w2, 16.0),
			styled_cell(money(stt), 'Helvetica', 9.0, rgb_black(), rgb_black(), false, w3, 16.0),
			styled_cell('Total Payable', 'Helvetica', 9.0, rgb_black(), col_summary_bg(), true, w4, 16.0),
			styled_cell(money(net + stt), 'Helvetica', 10.0, rgb_black(), col_summary_bg(), true, w5, 16.0),
		]
		height: 16.0
	}
	return TableLayout{
		rows: rows
	}
}

fn build_active(note ContractNote) TableLayout {
	factor := 523.28 / 8.5
	w0 := 3.5 * factor
	w1 := 1.0 * factor
	w2 := 1.0 * factor
	w3 := 1.5 * factor
	w4 := 1.5 * factor
	widths := [w0, w1, w2, w3, w4]
	mut rows := []Row{}
	date_str := header_date()
	n_trades := note.trades.len
	head_cell := '${n_trades} Trades | ${date_str}'
	rows << Row{
		cells:  [
			styled_cell('ACTIVE TRADER CONTRACT NOTE', 'Helvetica-Bold', 18.0, col_header_fg(), col_header_bg(), true, w0, 45.0),
			styled_cell('', 'Helvetica', 10.0, col_header_sub(), col_header_bg(), true, w1, 45.0),
			styled_cell('', 'Helvetica', 10.0, col_header_sub(), col_header_bg(), true, w2, 45.0),
			styled_cell('', 'Helvetica', 10.0, col_header_sub(), col_header_bg(), true, w3, 45.0),
			styled_cell(head_cell, 'Helvetica', 11.0, col_header_sub(), col_header_bg(), true, w4, 45.0),
		]
		height: 45.0
	}
	rows << span_row('SECTION A: CLIENT INFORMATION', widths, col_section_bg(), col_section_fg(), 18.0)
	rows << Row{
		cells:  [
			styled_cell(note.client.name, 'Helvetica', 9.0, rgb_black(), col_info_row(), true, w0, 16.0),
			styled_cell(note.client.code, 'Helvetica', 9.0, rgb_black(), col_info_row(), true, w1, 16.0),
			styled_cell(note.client.pan, 'Helvetica', 9.0, rgb_black(), col_info_row(), true, w2, 16.0),
			styled_cell('2024-02-12', 'Helvetica', 9.0, rgb_black(), col_info_row(), true, w3, 16.0),
			styled_cell('', 'Helvetica', 9.0, rgb_black(), col_info_row(), true, w4, 16.0),
		]
		height: 16.0
	}
	sec_b := 'SECTION B: TRADE DETAILS (${n_trades})'
	rows << span_row(sec_b, widths, col_section_bg(), col_section_fg(), 18.0)
	rows << Row{
		cells:  [
			styled_cell('Symbol', 'Helvetica', 8.0, rgb_black(), col_table_head(), true, w0, 16.0),
			styled_cell('Action', 'Helvetica', 8.0, rgb_black(), col_table_head(), true, w1, 16.0),
			styled_cell('Qty', 'Helvetica', 8.0, rgb_black(), col_table_head(), true, w2, 16.0),
			styled_cell('Price', 'Helvetica', 8.0, rgb_black(), col_table_head(), true, w3, 16.0),
			styled_cell('Total', 'Helvetica', 8.0, rgb_black(), col_table_head(), true, w4, 16.0),
		]
		height: 16.0
	}
	for i, t in note.trades {
		mut bg := rgb_black()
		has_bg := i % 2 == 1
		if has_bg {
			bg = col_alt_row()
		}
		mut afg := col_buy()
		if t.action == 'SELL' {
			afg = col_sell()
		}
		rows << Row{
			cells:  [
				styled_cell(t.symbol, 'Helvetica', 8.0, rgb_black(), bg, has_bg, w0, 12.0),
				styled_cell(t.action, 'Helvetica', 8.0, afg, bg, has_bg, w1, 12.0),
				styled_cell('${t.qty}', 'Helvetica', 8.0, rgb_black(), bg, has_bg, w2, 12.0),
				styled_cell(money(t.price), 'Helvetica', 8.0, rgb_black(), bg, has_bg, w3, 12.0),
				styled_cell(money(t.total), 'Helvetica', 8.0, rgb_black(), bg, has_bg, w4, 12.0),
			]
			height: 12.0
		}
	}
	rows << span_row('SECTION C: SUMMARY', widths, col_section_bg(), col_section_fg(), 18.0)
	turnover := note.summary.total_turnover
	mut brok := note.summary.brokerage
	mut reg := note.summary.regulatory_charges
	if turnover == 0.0 && brok == 0.0 && reg == 0.0 {
		brok = 20.0
		reg = 150.0
	}
	rows << Row{
		cells:  [
			styled_cell('Turnover', 'Helvetica', 9.0, rgb_black(), rgb_black(), false, w0, 16.0),
			styled_cell(money(turnover), 'Helvetica', 9.0, rgb_black(), rgb_black(), false, w1, 16.0),
			styled_cell('Charges', 'Helvetica', 9.0, rgb_black(), rgb_black(), false, w2, 16.0),
			styled_cell(money(brok + reg), 'Helvetica', 9.0, rgb_black(), rgb_black(), false, w3, 16.0),
			styled_cell(money(turnover + brok + reg), 'Helvetica', 9.0, rgb_black(), col_summary_bg(), true, w4, 16.0),
		]
		height: 16.0
	}
	return TableLayout{
		rows: rows
	}
}

fn build_hft(note ContractNote) TableLayout {
	factor := 523.28 / 9.4
	w0 := 2.0 * factor
	w1 := 1.0 * factor
	w2 := 2.0 * factor
	w3 := 0.8 * factor
	w4 := 0.6 * factor
	w5 := 2.0 * factor
	w6 := 1.0 * factor
	widths := [w0, w1, w2, w3, w4, w5, w6]
	mut rows := []Row{}
	date_str := header_date()
	n_trades := note.trades.len
	head_cell := '${n_trades} Trades | ${date_str}'
	rows << Row{
		cells:  [
			styled_cell('HFT CONTRACT NOTE', 'Helvetica-Bold', 18.0, col_header_fg(), col_header_bg(), true, w0, 45.0),
			styled_cell('', 'Helvetica', 10.0, col_header_sub(), col_header_bg(), true, w1, 45.0),
			styled_cell('', 'Helvetica', 10.0, col_header_sub(), col_header_bg(), true, w2, 45.0),
			styled_cell('', 'Helvetica', 10.0, col_header_sub(), col_header_bg(), true, w3, 45.0),
			styled_cell('', 'Helvetica', 10.0, col_header_sub(), col_header_bg(), true, w4, 45.0),
			styled_cell(note.client.name, 'Helvetica', 10.0, col_header_sub(), col_header_bg(), true, w5, 45.0),
			styled_cell(head_cell, 'Helvetica', 11.0, col_header_sub(), col_header_bg(), true, w6, 45.0),
		]
		height: 45.0
	}
	rows << span_row('SECTION A: CLIENT INFORMATION', widths, col_section_bg(), col_section_fg(), 16.0)
	rows << Row{
		cells:  [
			styled_cell('Client', 'Helvetica', 8.0, rgb_black(), col_info_row(), true, w0, 14.0),
			styled_cell(note.client.name, 'Helvetica', 8.0, rgb_black(), col_info_row(), true, w1, 14.0),
			styled_cell('Code', 'Helvetica', 8.0, rgb_black(), col_info_row(), true, w2, 14.0),
			styled_cell(note.client.code, 'Helvetica', 8.0, rgb_black(), col_info_row(), true, w3, 14.0),
			styled_cell('PAN', 'Helvetica', 8.0, rgb_black(), col_info_row(), true, w4, 14.0),
			styled_cell(note.client.pan, 'Helvetica', 8.0, rgb_black(), col_info_row(), true, w5, 14.0),
			styled_cell('BATCH', 'Helvetica', 8.0, rgb_black(), col_info_row(), true, w6, 14.0),
		]
		height: 14.0
	}
	sec_b := 'SECTION B: TRADES (${n_trades})'
	rows << span_row(sec_b, widths, col_section_bg(), col_section_fg(), 16.0)
	rows << Row{
		cells:  [
			styled_cell('ID', 'Helvetica', 7.0, rgb_black(), col_table_head(), true, w0, 14.0),
			styled_cell('Time', 'Helvetica', 7.0, rgb_black(), col_table_head(), true, w1, 14.0),
			styled_cell('Symbol', 'Helvetica', 7.0, rgb_black(), col_table_head(), true, w2, 14.0),
			styled_cell('Action', 'Helvetica', 7.0, rgb_black(), col_table_head(), true, w3, 14.0),
			styled_cell('Qty', 'Helvetica', 7.0, rgb_black(), col_table_head(), true, w4, 14.0),
			styled_cell('Price', 'Helvetica', 7.0, rgb_black(), col_table_head(), true, w5, 14.0),
			styled_cell('Total', 'Helvetica', 7.0, rgb_black(), col_table_head(), true, w6, 14.0),
		]
		height: 14.0
	}
	for i, t in note.trades {
		mut bg := rgb_black()
		has_bg := i % 2 == 1
		if has_bg {
			bg = col_alt_row()
		}
		mut afg := col_buy()
		if t.action == 'SELL' {
			afg = col_sell()
		}
		rows << Row{
			cells:  [
				styled_cell('${t.id}', 'Helvetica', 7.0, rgb_black(), bg, has_bg, w0, 10.0),
				styled_cell(t.time, 'Helvetica', 7.0, rgb_black(), bg, has_bg, w1, 10.0),
				styled_cell(t.symbol, 'Helvetica', 7.0, rgb_black(), bg, has_bg, w2, 10.0),
				styled_cell(t.action, 'Helvetica', 7.0, afg, bg, has_bg, w3, 10.0),
				styled_cell('${t.qty}', 'Helvetica', 7.0, rgb_black(), bg, has_bg, w4, 10.0),
				styled_cell(money(t.price), 'Helvetica', 7.0, rgb_black(), bg, has_bg, w5, 10.0),
				styled_cell(money(t.total), 'Helvetica', 7.0, rgb_black(), bg, has_bg, w6, 10.0),
			]
			height: 10.0
		}
	}
	rows << span_row('SECTION C: COMPLIANCE AUDIT', widths, col_section_bg(), col_section_fg(), 16.0)
	mut ts := '2024-02-12T17:00:00Z'
	if note.compliance_audit.timestamp.len > 0 {
		ts = note.compliance_audit.timestamp
	}
	rows << Row{
		cells:  [
			styled_cell('Audit', 'Helvetica', 8.0, rgb_black(), rgb_black(), false, w0, 14.0),
			styled_cell(ts, 'Helvetica', 8.0, rgb_black(), rgb_black(), false, w1, 14.0),
			styled_cell('Signature', 'Helvetica', 8.0, rgb_black(), rgb_black(), false, w2, 14.0),
			styled_cell('[Placeholder]', 'Helvetica', 8.0, rgb_black(), rgb_black(), false, w3, 14.0),
			styled_cell('', 'Helvetica', 8.0, rgb_black(), rgb_black(), false, w4, 14.0),
			styled_cell('', 'Helvetica', 8.0, rgb_black(), rgb_black(), false, w5, 14.0),
			styled_cell('', 'Helvetica', 8.0, rgb_black(), rgb_black(), false, w6, 14.0),
		]
		height: 14.0
	}
	return TableLayout{
		rows: rows
	}
}

// build_table maps a contract note to its styled layout table, dispatching
// on note_kind (retail/active/hft shapes, Blood palette via styled_cell).
pub fn build_table(note ContractNote) TableLayout {
	kind := note_kind(note)
	if kind == 'active' {
		return build_active(note)
	} else if kind == 'hft' {
		return build_hft(note)
	} else {
		return build_retail(note)
	}
}

fn join_keywords(keywords []string) string {
	// []u8 appends (by index, no .bytes() copy) keep this linear for
	// long keyword lists; string += in the loop would be quadratic.
	mut out := []u8{}
	for i, kw in keywords {
		if i > 0 {
			out << u8(44) // ,
			out << u8(32) // space
		}
		for j in 0 .. kw.len {
			out << kw[j]
		}
	}
	return out.bytestr()
}

fn effective_title(note ContractNote) string {
	if note.metadata.title.len > 0 {
		return note.metadata.title
	}
	kind := note_kind(note)
	if kind == 'active' {
		return 'Active Trader Contract Note'
	}
	if kind == 'hft' {
		return 'HFT Contract Note - Algo Capital LLP'
	}
	if note.document_type == 'contract_note_retail' {
		return 'Contract Note - CN2024001'
	}
	return 'Contract Note'
}

// render_note renders with a fresh registry, best-effort registering the
// standard Helvetica faces first (as in Blood). Measured on retail:
// parsing both TTFs costs ~1ms and first-use font compression ~5ms of
// an ~11ms single-shot compliant CLI render, so looping callers should
// retain a registry and use render_note_reg + clear_used instead (the
// bench path does this). V module code has no mutable globals to cache
// parsed faces in across render_note calls.
pub fn render_note(note ContractNote, opts RenderOpts) ![]u8 {
	mut reg := new_registry()
	// Best-effort registration, as in Blood render_note: a missing
	// Liberation face must not fail rendering (emit_fonts falls back to
	// standard fonts), so errors here are deliberately swallowed.
	for logical in ['Helvetica', 'Helvetica-Bold'] {
		register_standard(mut reg, logical) or {
			// best effort, as in Blood
		}
	}
	return render_note_reg(note, opts, mut reg)
}

// render_note_reg renders using the caller's registry: flow pages, apply
// watermark (opts wins over note.features), emit fonts, add structure/XMP/
// output-intent objects when compliant, and finish_pdf.
pub fn render_note_reg(note ContractNote, opts RenderOpts, mut reg FontRegistry) ![]u8 {
	mut mode := mode_pdf20
	if opts.compliant {
		mode = mode_pdf20 | mode_pdfa4 | mode_pdfua2 | mode_embed_fonts
	}
	embed := (mode & mode_embed_fonts) != 0
	mut d := new_doc(mode)
	mut fl := new_flow(595.28, 841.89, 36.0, 559.28, 805.89, 36.0)
	flow_table(mut fl, mut reg, build_table(note), embed)
	footer := note.footer.text
	mut pages := finish_flow_pages(mut fl, mut reg, footer, embed)
	mut wm_text := opts.watermark
	if wm_text.len == 0 {
		wm_text = note.features.watermark
	}
	if wm_text.len > 0 {
		wm_font := resource_name_for(reg, 'Helvetica')
		font_name := if wm_font.len > 0 { wm_font } else { 'F1' }
		for wi in 0 .. pages.len {
			pg := pages[wi] or { continue }
			pages[wi] = add_watermark_embed(pg, wm_text, font_name, 595.28, 841.89, embed)
		}
	}
	if embed {
		ensure_ascii(mut reg, 'Helvetica')
		ensure_ascii(mut reg, 'Helvetica-Bold')
	}
	fonts := emit_fonts(mut d, mut reg, mode)
	mut m := new_struct_manager(opts.compliant, mut d)
	if opts.compliant {
		mut p_ids := []u64{}
		for pi in 0 .. pages.len {
			mut p_elem := new_elem('P', m.doc_id)
			p_elem.mcids << u64(0)
			p_elem.page_index = i64(pi)
			p_ids << add_element(mut m, mut d, p_elem)
		}
		mut doc_elem := new_elem('Document', m.root_id)
		doc_elem.kid_refs = p_ids.clone()
		add_element(mut m, mut d, doc_elem)
	}
	mut meta_id := u64(0)
	mut srgb_id := u64(0)
	mut gray_id := u64(0)
	mut oi_id := u64(0)
	if opts.compliant {
		cfg := XmpCfg{
			title:       effective_title(note)
			author:      note.metadata.author
			subject:     note.metadata.subject
			keywords:    join_keywords(note.metadata.keywords)
			creator:     'gocorepdfengine (blood)'
			producer:    'gocorepdfengine (blood)'
			pdfa:        true
			pdfua:       true
			date:        now_iso8601()
			document_id: uuid_from(1)
			instance_id: uuid_from(2)
		}
		meta_id = add_xmp_obj(mut d, cfg)
		srgb_id = add_srgb_obj(mut d)
		gray_id = add_gray_obj(mut d)
		oi_id = add_output_intent_obj(mut d, srgb_id)
	}
	sobjs := build_structure_objects(m)
	for sobj in sobjs {
		d.objects << PdfObj{
			id:        sobj.id
			dict:      sobj.dict
			stream:    sobj.stream.clone()
			is_stream: sobj.is_stream
			compress:  sobj.compress
		}
	}
	mut catalog_extra := ''
	if opts.compliant {
		catalog_extra = catalog_extra + output_intents_entry(oi_id)
	}
	catalog_extra = catalog_extra + catalog_ua_extra(m)
	if opts.compliant {
		catalog_extra = catalog_extra + '/Metadata ${meta_id} 0 R '
	}
	mut specs := []PageSpec{}
	for i in 0 .. pages.len {
		pg := pages[i] or { '' }
		mut spec := new_page_spec(595.28, 841.89)
		mut content := ''
		if opts.compliant {
			content = '/P << /MCID 0 >> BDC\n'
		}
		content = content + pg
		if opts.compliant {
			content = content + 'EMC\n'
		}
		spec.content = content
		spec.fonts = font_res_vec_clone(fonts)
		spec.tabs_s = opts.compliant
		if opts.compliant {
			spec.colorspace_extra = page_colorspace_extra(srgb_id, gray_id)
			spec.struct_parents = page_struct_parents(m, i64(i))
		}
		specs << spec
	}
	pdf := finish_pdf(mut d, FinishOpts{
		mode:   mode
		title:  effective_title(note)
		author: note.metadata.author
		lang:   'en-US'
	}, specs, catalog_extra)
	if pdf.len == 0 {
		// finish_pdf returns empty only when build_pdf fails (see
		// engine.v); surface that as an error instead of an empty success,
		// leaving the caller with no partial output.
		return error('failed to build pdf')
	}
	return pdf
}

// render_note_simple renders the non-compliant PDF 2.0 path.
pub fn render_note_simple(note ContractNote) ![]u8 {
	return render_note(note, RenderOpts{
		compliant: false
		watermark: ''
	})
}
