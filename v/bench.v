module main

import os

// Ported from blood/bench.blood. Timing stays in main.v; this module only
// generates PDFs and accumulates a checksum so results stay comparable.

// tier_file maps a bench tier to its sample note file. Unknown tiers use retail.
pub fn tier_file(tier string) string {
	if tier == 'active' {
		return 'active_trader.json'
	} else if tier == 'hft' {
		return 'hft_algo.json'
	}
	return 'retail_investor.json'
}

// tier_trade_count is how many generated trades a tier expands to. Retail stays at 0.
pub fn tier_trade_count(tier string) u64 {
	if tier == 'active' {
		return 40
	} else if tier == 'hft' {
		return 2000
	}
	return 0
}

// tier_cached_seed is the expansion seed used in cache mode for a tier.
pub fn tier_cached_seed(tier string) i64 {
	if tier == 'active' {
		return 43
	} else if tier == 'hft' {
		return 44
	}
	return 42
}

// resolve_note_path prefers ../sampledata/zerodha/<file> (running from v/)
// and falls back to sampledata/zerodha/<file> (running from the repo root).
pub fn resolve_note_path(file string) !string {
	preferred := '../sampledata/zerodha/${file}'
	if os.exists(preferred) {
		return preferred
	}
	return 'sampledata/zerodha/${file}'
}

// prepare_note clones base and expands its trades when the tier count is over 0.
pub fn prepare_note(base ContractNote, tier string, seed i64) ContractNote {
	mut n := clone_note(base)
	count := tier_trade_count(tier)
	if count > 0 {
		expand_trades(mut n, count, seed)
	}
	return n
}

// checksum_bytes sums the PDF length and every 997th byte, starting at index 0.
pub fn checksum_bytes(pdf []u8) u64 {
	mut acc := u64(pdf.len)
	mut i := 0
	for i < pdf.len {
		acc += u64(pdf[i])
		i += 997
	}
	return acc
}

// bench_generation renders the tier note iterations times and returns the
// summed checksum_bytes. One registry is reused across iterations. Cache
// mode prepares once with the tier seed. No-cache mode re-prepares each
// iteration with seeds 42, 43, and so on. Zero iterations returns 0 at once.
pub fn bench_generation(tier string, iterations u64, cache bool, compliant bool) !u64 {
	// Zero iterations needs no input file and no rendering. Returning here
	// keeps an empty bench clean even outside a checkout with sampledata.
	if iterations == 0 {
		return 0
	}
	path := resolve_note_path(tier_file(tier))!
	base := load_note(path)!
	opts := RenderOpts{
		compliant: compliant
		watermark: ''
	}
	mut reg := new_registry()
	for logical in ['Helvetica', 'Helvetica-Bold'] {
		register_standard(mut reg, logical) or {
			// Best effort, as in Blood and main.v. A missing standard
			// font must not fail the whole bench.
		}
	}
	mut checksum := u64(0)
	if cache {
		prepared := prepare_note(base, tier, tier_cached_seed(tier))
		mut i := u64(0)
		for i < iterations {
			clear_used(mut reg)
			pdf := render_note_reg(prepared, opts, mut reg)!
			checksum += checksum_bytes(pdf)
			i++
		}
	} else {
		mut seed := i64(42)
		mut i := u64(0)
		for i < iterations {
			note := prepare_note(base, tier, seed)
			clear_used(mut reg)
			pdf := render_note_reg(note, opts, mut reg)!
			checksum += checksum_bytes(pdf)
			seed++
			i++
		}
	}
	return checksum
}

// ---- Page-count scaling benchmark (benchpages) ----
// Generates PDFs with exactly `pages` pages of identical content in
// every engine: header band, "Page i of N" title, 12 deterministic
// rows. Compliant mode mirrors render_note_reg assembly (embedded
// fonts, one P StructElem per page with MCID 0, XMP pdfa+pdfua,
// OutputIntent + ICC colorspaces); nocomply is plain PDF 2.0.
// Timing stays in main.v like bench_generation.

fn bench_draw_line(mut cb ContentBuilder, mut reg FontRegistry, font_res string, embed bool, text string, size f64, x f64, y f64, r f64, g f64, b f64) {
	if embed {
		track_text(mut reg, 'Helvetica', text)
	}
	cb.c_rg(r, g, b)
	cb.c_bt()
	cb.c_tf(font_res, size)
	cb.c_td(x, y)
	if embed {
		cb.c_tj_cid(text)
	} else {
		cb.c_tj(text)
	}
	cb.c_et()
}

fn build_bench_page(mut cb ContentBuilder, mut reg FontRegistry, page_no u64, n_pages u64, embed bool, font_res string) {
	cb.c_q_save()
	cb.c_rg(33.0 / 255.0, 97.0 / 255.0, 140.0 / 255.0)
	cb.c_re(36.0, 770.0, 523.0, 36.0)
	cb.c_f()
	title := 'Page ${page_no} of ${n_pages}'
	bench_draw_line(mut cb, mut reg, font_res, embed, title, 14.0, 48.0, 782.0, 1.0, 1.0, 1.0)
	mut row := u64(0)
	for row < 12 {
		line := 'Row ${row + 1} RELIANCE 10 2500.00'
		y := 720.0 - f64(row) * 24.0
		if row % 2 == 0 {
			bench_draw_line(mut cb, mut reg, font_res, embed, line, 10.0, 48.0, y,
				39.0 / 255.0, 174.0 / 255.0, 96.0 / 255.0)
		} else {
			bench_draw_line(mut cb, mut reg, font_res, embed, line, 10.0, 48.0, y,
				231.0 / 255.0, 76.0 / 255.0, 60.0 / 255.0)
		}
		row++
	}
	cb.c_q_restore()
}

fn pages_pdf_reg(pages u64, compliant bool, mut reg FontRegistry) ![]u8 {
	mut mode := mode_pdf20
	if compliant {
		mode = mode_pdf20 | mode_pdfa4 | mode_pdfua2 | mode_embed_fonts
	}
	embed := (mode & mode_embed_fonts) != 0
	mut d := new_doc(mode)
	res_name := resource_name_for(reg, 'Helvetica')
	font_res := if res_name.len > 0 { res_name } else { 'F1' }
	mut contents := []string{}
	mut i := u64(0)
	for i < pages {
		mut cb := new_content()
		build_bench_page(mut cb, mut reg, i + 1, pages, embed, font_res)
		contents << cb.buf.bytestr()
		i++
	}
	if embed {
		ensure_ascii(mut reg, 'Helvetica')
		ensure_ascii(mut reg, 'Helvetica-Bold')
	}
	fonts := emit_fonts(mut d, mut reg, mode)
	mut m := new_struct_manager(compliant, mut d)
	if compliant {
		mut p_ids := []u64{}
		mut pi := u64(0)
		for pi < pages {
			mut p_elem := new_elem('P', m.doc_id)
			p_elem.mcids << u64(0)
			p_elem.page_index = i64(pi)
			p_ids << add_element(mut m, mut d, p_elem)
			pi++
		}
		mut doc_elem := new_elem('Document', m.root_id)
		doc_elem.kid_refs = p_ids.clone()
		add_element(mut m, mut d, doc_elem)
	}
	mut meta_id := u64(0)
	mut srgb_id := u64(0)
	mut gray_id := u64(0)
	mut oi_id := u64(0)
	if compliant {
		cfg := XmpCfg{
			title:       'Page Benchmark'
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
	if compliant {
		catalog_extra = catalog_extra + output_intents_entry(oi_id)
	}
	catalog_extra = catalog_extra + catalog_ua_extra(m)
	if compliant {
		catalog_extra = catalog_extra + '/Metadata ${meta_id} 0 R '
	}
	mut specs := []PageSpec{}
	mut j := u64(0)
	for j < pages {
		pg := contents[j] or { '' }
		mut spec := new_page_spec(595.28, 841.89)
		mut content := ''
		if compliant {
			content = '/P << /MCID 0 >> BDC\n'
		}
		content = content + pg
		if compliant {
			content = content + 'EMC\n'
		}
		spec.content = content
		spec.fonts = font_res_vec_clone(fonts)
		spec.tabs_s = compliant
		if compliant {
			spec.colorspace_extra = page_colorspace_extra(srgb_id, gray_id)
			spec.struct_parents = page_struct_parents(m, i64(j))
		}
		specs << spec
		j++
	}
	pdf := finish_pdf(mut d, FinishOpts{
		mode:  mode
		title: 'Page Benchmark'
		lang:  'en-US'
	}, specs, catalog_extra)
	if pdf.len == 0 {
		return error('failed to build pdf')
	}
	return pdf
}

// generate_pages_pdf renders one exactly-`pages`-page PDF with a fresh registry.
pub fn generate_pages_pdf(pages u64, compliant bool) ![]u8 {
	if pages == 0 {
		return error('pages must be > 0')
	}
	mut reg := new_registry()
	for logical in ['Helvetica', 'Helvetica-Bold'] {
		register_standard(mut reg, logical) or {
			// Best effort, as in bench_generation.
		}
	}
	return pages_pdf_reg(pages, compliant, mut reg)
}

// bench_pages_generation renders the page-count PDF `iterations` times
// with one reused registry (register once, clear_used per iteration,
// exactly like bench_generation cache mode) and returns the summed
// checksum. Zero iterations returns 0 at once.
pub fn bench_pages_generation(pages u64, iterations u64, compliant bool) !u64 {
	if pages == 0 {
		return error('pages must be > 0')
	}
	if iterations == 0 {
		return 0
	}
	mut reg := new_registry()
	for logical in ['Helvetica', 'Helvetica-Bold'] {
		register_standard(mut reg, logical) or {
			// Best effort, as in bench_generation.
		}
	}
	mut checksum := u64(0)
	mut i := u64(0)
	for i < iterations {
		clear_used(mut reg)
		pdf := pages_pdf_reg(pages, compliant, mut reg)!
		checksum += checksum_bytes(pdf)
		i++
	}
	return checksum
}
