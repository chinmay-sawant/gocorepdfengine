module main

fn test_doc_assembler() {
	mut d := new_doc(mode_pdf20)
	catalog := alloc_id(mut d)
	pages := alloc_id(mut d)
	page := alloc_id(mut d)
	content := alloc_id(mut d)
	d.catalog_id = catalog
	d.pages_id = pages
	// Insert out of order on purpose.
	add_obj_at(mut d, page, '/Type /Page /Parent 2 0 R /MediaBox [0 0 595.28 841.89] /Contents 4 0 R /Resources << >>') or { panic(err.msg()) }
	add_obj_at(mut d, catalog, '/Type /Catalog /Pages 2 0 R') or { panic(err.msg()) }
	body := 'BT /F1 24 Tf (hi) Tj ET'.bytes()
	add_stream_obj_at(mut d, content, '', body, true) or { panic(err.msg()) }
	add_obj_at(mut d, pages, '/Type /Pages /Kids [3 0 R] /Count 1') or { panic(err.msg()) }
	// Duplicate id must be rejected.
	if _ := add_obj_at(mut d, catalog, '/Type /Catalog') {
		panic('duplicate id accepted')
	}
	pdf := build_pdf(d) or { panic(err.msg()) }
	s := pdf.bytestr()
	assert s.starts_with('%PDF-2.0\n')
	assert s.contains('/Root 1 0 R')
	assert s.contains('/Size 5')
	assert s.contains('startxref')
	assert s.contains('%%EOF')
}

fn test_doc_build_exact_bytes() {
	// Pins build_pdf output byte for byte: header, objects sorted by id,
	// uncompressed stream, xref holes for missing ids 4 and 5, trailer.
	mut d := new_doc(mode_pdf20)
	d.catalog_id = 3
	add_obj_at(mut d, 3, '/Type /Catalog /Pages 1 0 R') or { panic(err.msg()) }
	add_obj_at(mut d, 1, '/Type /Pages /Kids [2 0 R] /Count 1') or { panic(err.msg()) }
	add_stream_obj_at(mut d, 2, '', 'BT ET'.bytes(), false) or { panic(err.msg()) }
	add_obj_at(mut d, 6, '/Type /Font /Subtype /Type1 /BaseFont /Helvetica') or { panic(err.msg()) }
	pdf := build_pdf(d) or { panic(err.msg()) }
	expected := '%PDF-2.0\n%\x80\x80\x80\x80\n1 0 obj\n<< /Type /Pages /Kids [2 0 R] /Count 1 >>\nendobj\n2 0 obj\n<< /Length 5 >>\nstream\nBT ET\nendstream\nendobj\n3 0 obj\n<< /Type /Catalog /Pages 1 0 R >>\nendobj\n6 0 obj\n<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>\nendobj\nxref\n0 7\n0000000000 65535 f \n0000000015 00000 n \n0000000072 00000 n \n0000000126 00000 n \n0000000000 00000 n \n0000000000 00000 n \n0000000175 00000 n \ntrailer\n<< /Size 7 /Root 3 0 R /ID [<c55c5898dcdbf0678c0f2f7a7a525a62e5912e82c8aec6f1f520e05baed0ed56c55c5898dcdbf0678c0f2f7a7a525a62e5912e82c8aec6f1f520e05baed0ed56><c55c5898dcdbf0678c0f2f7a7a525a62e5912e82c8aec6f1f520e05baed0ed56c55c5898dcdbf0678c0f2f7a7a525a62e5912e82c8aec6f1f520e05baed0ed56>] >>\nstartxref\n245\n%%EOF\n'.bytes()
	assert pdf == expected
}

fn test_types_defaults() {
	p := new_page_spec(595.0, 842.0)
	assert p.struct_parents == -1
	assert p.content.len == 0
	assert mode_pdf20 == 1 && mode_pdfa4 == 2 && mode_pdfua2 == 4 && mode_embed_fonts == 8
}
