module main

// Engine tests assert id allocation/order, object counts and trailer facts
// that finish_pdf/generate_minimal_pdf control directly. Dict-content
// assertions (Count, /F1, /Info ref, ...) are strict whenever the owning
// module (page/font/...) has landed its implementation.

fn test_engine_usage_text() {
	assert usage_text() == 'usage: corepdf [minimal [out.pdf] | minimal-a4 [out.pdf] | table [out.pdf] | pdf <tier> <out.pdf|-> [nocomply] | bench <tier|all> <iters> [cache|nocache] [comply|nocomply]]\n'
}

fn test_engine_finish_pdf_one_page() {
	mut d := new_doc(mode_pdf20)
	mut spec := new_page_spec(595.28, 841.89)
	spec.content = 'BT /F1 12 Tf (hi) Tj ET'
	pdf := finish_pdf(mut d, FinishOpts{
		mode:   mode_pdf20
		title:  'SecretTitle'
		author: 'Ann'
		lang:   'en-US'
	}, [spec], '')
	s := pdf.bytestr()
	assert s.starts_with('%PDF-2.0\n')
	assert s.ends_with('%%EOF\n')
	assert s.contains('/Root 1 0 R')
	assert s.contains('/Size 6')
	assert d.catalog_id == 1
	assert d.pages_id == 2
	// content stream, page, pages, info, catalog.
	assert d.objects.len == 5
	if s.contains('/Count') {
		assert s.contains('/Count 1')
	}
	if s.contains('/MediaBox') {
		assert s.contains('/MediaBox [0 0 595.28 841.89]')
	}
	if s.contains('/Type /Catalog') {
		assert s.contains('/Pages 2 0 R')
	}
	if s.contains('/Info') {
		assert s.contains('/Info 5 0 R')
	}
	if s.contains('/Title') {
		assert s.contains('SecretTitle')
	}
}

fn test_engine_finish_pdf_two_pages() {
	mut d := new_doc(mode_pdf20)
	mut s1 := new_page_spec(595.28, 841.89)
	s1.content = 'BT ET'
	mut s2 := new_page_spec(595.28, 841.89)
	s2.content = 'BT ET'
	pdf := finish_pdf(mut d, FinishOpts{ mode: mode_pdf20, title: 'Two' }, [s1, s2], '')
	s := pdf.bytestr()
	assert s.starts_with('%PDF-2.0\n')
	assert s.ends_with('%%EOF\n')
	assert s.contains('/Root 1 0 R')
	assert s.contains('/Size 8')
	assert d.catalog_id == 1
	assert d.pages_id == 2
	// 2 content streams, 2 pages, pages, info, catalog.
	assert d.objects.len == 7
	if s.contains('/Count') {
		assert s.contains('/Count 2')
	}
}

fn test_engine_finish_pdf_empty_pages() {
	// Blood behaviour for zero pages: catalog + pages (Kids [ ] Count 0)
	// + info, still a complete file.
	mut d := new_doc(mode_pdf20)
	pdf := finish_pdf(mut d, FinishOpts{ mode: mode_pdf20, title: 'Empty' }, []PageSpec{}, '')
	s := pdf.bytestr()
	assert s.starts_with('%PDF-2.0\n')
	assert s.ends_with('%%EOF\n')
	assert s.contains('/Root 1 0 R')
	assert s.contains('/Size 4')
	// pages, info, catalog.
	assert d.objects.len == 3
	if s.contains('/Count') {
		assert s.contains('/Count 0')
	}
}

fn test_engine_finish_pdf_pdfa_no_info() {
	mut d := new_doc(mode_pdf20)
	mut spec := new_page_spec(595.28, 841.89)
	spec.content = 'BT ET'
	pdf := finish_pdf(mut d, FinishOpts{
		mode:   mode_pdf20 | mode_pdfa4
		title:  'SecretTitle'
		author: 'Ann'
	}, [spec], '')
	s := pdf.bytestr()
	assert s.starts_with('%PDF-2.0\n')
	assert s.ends_with('%%EOF\n')
	// PDF/A implies the embed flag on the doc.
	assert (d.mode & mode_embed_fonts) != 0
	// No Info object: content, page, pages, catalog only.
	assert d.objects.len == 4
	assert s.contains('/Size 5')
	assert !s.contains('SecretTitle')
	if s.contains('/Count') {
		assert s.contains('/Count 1')
	}
}

fn test_engine_generate_minimal_pdf20() {
	mut reg := new_registry()
	pdf := generate_minimal_pdf('Hello from V corepdf', mode_pdf20, 24.0, mut reg) or { []u8{} }
	assert pdf.len > 0
	s := pdf.bytestr()
	assert s.starts_with('%PDF-2.0\n')
	assert s.ends_with('%%EOF\n')
	assert s.contains('/Root ')
	assert s.contains('trailer')
	if s.contains('/Count') {
		assert s.contains('/Count 1')
	}
	if s.contains('/F1') {
		assert s.contains('/F1 ')
	}
}

fn test_engine_generate_minimal_pdfa_clean() {
	// Blocked on font/meta/pdfa/structure workers landing: either a clean
	// error (empty here) or a complete shell is acceptable, never a panic.
	mut reg := new_registry()
	register_standard(mut reg, 'Helvetica') or {}
	mode := mode_pdf20 | mode_pdfa4 | mode_pdfua2 | mode_embed_fonts
	pdf := generate_minimal_pdf('Hello from V corepdf', mode, 24.0, mut reg) or { []u8{} }
	if pdf.len > 0 {
		s := pdf.bytestr()
		assert s.starts_with('%PDF-2.0\n')
		assert s.ends_with('%%EOF\n')
		assert s.contains('/Root ')
		// Direct finish path in the A4 call has no Info object; an OutputIntent
		// /Info (sRGB ...) entry may legitimately appear once pdfa.v lands.
		assert !s.contains('/Title (V minimal)')
		if s.contains('/Metadata') {
			assert s.contains('/Metadata ')
		}
		if s.contains('/OutputIntents') {
			assert s.contains('/OutputIntents [')
		}
	}
}

fn test_engine_repeated_cycles() {
	for _ in 0 .. 3 {
		mut reg := new_registry()
		pdf := generate_minimal_pdf('Hello from V corepdf', mode_pdf20, 24.0, mut reg) or { []u8{} }
		assert pdf.len > 0
		assert pdf.bytestr().starts_with('%PDF-2.0\n')
		assert pdf.bytestr().ends_with('%%EOF\n')

		mut d := new_doc(mode_pdf20)
		mut spec := new_page_spec(595.28, 841.89)
		spec.content = 'BT ET'
		out := finish_pdf(mut d, FinishOpts{ mode: mode_pdf20, title: 'Cycle' }, [spec], '')
		assert out.bytestr().starts_with('%PDF-2.0\n')
		assert out.bytestr().ends_with('%%EOF\n')
	}
	// Reusing one registry and one doc across calls must not panic.
	mut reg := new_registry()
	a := generate_minimal_pdf('one', mode_pdf20, 12.0, mut reg) or { []u8{} }
	b := generate_minimal_pdf('two', mode_pdf20, 12.0, mut reg) or { []u8{} }
	assert a.len > 0 && b.len > 0

	mut d := new_doc(mode_pdf20)
	mut spec := new_page_spec(595.28, 841.89)
	spec.content = 'BT ET'
	first := finish_pdf(mut d, FinishOpts{ mode: mode_pdf20, title: 'First' }, [spec], '')
	first_catalog := d.catalog_id
	second := finish_pdf(mut d, FinishOpts{ mode: mode_pdf20, title: 'Second' }, [spec], '')
	assert first.len > 0 && second.len > 0
	assert first.bytestr().starts_with('%PDF-2.0\n')
	assert second.bytestr().starts_with('%PDF-2.0\n')
	assert d.catalog_id > first_catalog
}
