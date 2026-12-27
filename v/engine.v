module main

pub struct FinishOpts {
pub:
	mode   u64
	title  string
	author string
	lang   string
}

// usage_text returns the CLI usage line (byte-identical to Blood main).
pub fn usage_text() string {
	return 'usage: corepdf [minimal [out.pdf] | minimal-a4 [out.pdf] | table [out.pdf] | pdf <tier> <out.pdf|-> [nocomply] | bench <tier|all> <iters> [cache|nocache] [comply|nocomply]]\n'
}

// finish_pdf ports blood/engine.blood finish_pdf exactly: catalog/pages ids
// allocated first, then content stream objects, then page ids reserved, then
// page/pages/catalog objects, and finally build_pdf. Structure objects are
// not handled here: the caller pre-inserts them into d.objects and passes
// refs via catalog_extra. Errors from add_obj_at/build_pdf are unreachable
// for ids allocated here (Blood's versions are infallible); on failure return
// an empty slice instead of panicking.
pub fn finish_pdf(mut d PdfDoc, opts FinishOpts, pages []PageSpec, catalog_extra string) []u8 {
	if (opts.mode & mode_pdfa4) != 0 {
		d.mode = d.mode | mode_embed_fonts
	}
	catalog_id := alloc_id(mut d)
	pages_id := alloc_id(mut d)
	d.catalog_id = catalog_id
	d.pages_id = pages_id
	// Pre-sized id arrays: one allocation each instead of push growth.
	// Id allocation order is unchanged (content ids, then page ids).
	mut content_ids := []u64{len: pages.len}
	mut page_ids := []u64{len: pages.len}
	for i in 0 .. pages.len {
		cid := alloc_id(mut d)
		content_ids[i] = cid
		// Same object add_stream_obj(mut d, '', ..., true) would store,
		// but pages[i].content.bytes() is a fresh single-owner temp, so
		// storing it directly skips add_stream_obj's redundant clone of
		// every page's content bytes.
		d.objects << PdfObj{
			id:        cid
			dict:      ''
			stream:    pages[i].content.bytes()
			is_stream: true
			compress:  true
		}
	}
	for i in 0 .. pages.len {
		page_ids[i] = alloc_id(mut d)
	}
	for i, spec in pages {
		add_obj_at(mut d, page_ids[i], page_dict(spec, pages_id, content_ids[i])) or {
			return []u8{}
		}
	}
	add_obj_at(mut d, pages_id, pages_dict(page_ids)) or { return []u8{} }
	mut extra := catalog_extra
	if (opts.mode & mode_pdfa4) == 0 {
		info_id := add_obj(mut d, info_dict(opts.title, opts.author))
		extra += '/Info ${info_id} 0 R '
	}
	add_obj_at(mut d, catalog_id, catalog_dict(pages_id, extra)) or { return []u8{} }
	return build_pdf(d) or { []u8{} }
}

fn catalog_extra_for_minimal(is_a4 bool, is_ua bool, meta_id u64, oi_id u64, mgr StructManager) string {
	mut extra := ''
	if is_a4 {
		extra += output_intents_entry(oi_id)
		extra += '/Metadata ${meta_id} 0 R '
	}
	if is_ua {
		extra += catalog_ua_extra(mgr)
	}
	return extra
}

// generate_minimal_pdf ports blood/engine.blood generate_minimal_pdf: with no
// registered faces emit_fonts supplies the placeholder F1 font; under
// PDF/A-4 (+UA-2) it adds XMP, ICC/output-intent and structure objects.
pub fn generate_minimal_pdf(text string, mode u64, font_size f64, mut reg FontRegistry) ![]u8 {
	mut d := new_doc(mode)
	if (mode & mode_pdfa4) != 0 {
		d.mode = d.mode | mode_embed_fonts
	}
	is_a4 := (d.mode & mode_pdfa4) != 0
	is_ua := (d.mode & mode_pdfua2) != 0
	embed := (d.mode & mode_embed_fonts) != 0
	mut face_name := ''
	mut res_name := 'F1'
	if reg.faces.len > 0 {
		face_name = reg.faces[0].name
		// Blood indexes res_names[0] unguarded; the guard only avoids a V
		// panic if the parallel-array invariant is broken.
		if reg.res_names.len > 0 {
			res_name = reg.res_names[0]
		}
	}
	if embed && reg.faces.len > 0 {
		track_text(mut reg, face_name, text)
		ensure_ascii(mut reg, face_name)
	}
	mut c := new_content()
	if is_ua {
		c.c_bdc('P', 0)
	}
	c.c_bt()
	c.c_tf(res_name, font_size)
	c.c_td(72.0, 691.89)
	if embed && reg.faces.len > 0 {
		c.c_tj_cid(text)
	} else {
		c.c_tj(text)
	}
	c.c_et()
	if is_ua {
		c.c_emc()
	}
	fonts := emit_fonts(mut d, mut reg, d.mode)
	mut meta_id := u64(0)
	mut srgb_id := u64(0)
	mut gray_id := u64(0)
	mut oi_id := u64(0)
	if is_a4 {
		cfg := XmpCfg{
			title:       'V minimal'
			creator:     'gocorepdfengine (v)'
			producer:    'gocorepdfengine (v)'
			pdfa:        true
			pdfua:       is_ua
			date:        now_iso8601()
			document_id: uuid_from(1)
			instance_id: uuid_from(2)
		}
		meta_id = add_xmp_obj(mut d, cfg)
		srgb_id = add_srgb_obj(mut d)
		gray_id = add_gray_obj(mut d)
		oi_id = add_output_intent_obj(mut d, srgb_id)
	}
	mut mgr := new_struct_manager(is_ua, mut d)
	if is_ua {
		mut p_elem := new_elem('P', mgr.doc_id)
		p_elem.mcids << 0
		p_elem.page_index = 0
		p_id := add_element(mut mgr, mut d, p_elem)
		mut doc_elem := new_elem('Document', mgr.root_id)
		doc_elem.kid_refs << p_id
		add_element(mut mgr, mut d, doc_elem)
		sobjs := build_structure_objects(mgr)
		d.objects << sobjs
	}
	mut spec := new_page_spec(595.28, 841.89)
	spec.content = c.buf.bytestr()
	spec.fonts = fonts
	if is_a4 {
		spec.colorspace_extra = page_colorspace_extra(srgb_id, gray_id)
	}
	if is_ua {
		spec.struct_parents = 0
	}
	extra := catalog_extra_for_minimal(is_a4, is_ua, meta_id, oi_id, mgr)
	specs := [spec]
	pdf := finish_pdf(mut d, FinishOpts{
		mode:   d.mode
		title:  'V minimal'
		author: ''
		lang:   'en-US'
	}, specs, extra)
	if pdf.len == 0 {
		// finish_pdf returns empty only when build_pdf fails, which Blood
		// cannot observe (its assembler is infallible).
		return error('failed to build pdf')
	}
	return pdf
}
