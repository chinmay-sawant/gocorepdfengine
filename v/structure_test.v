module main

fn test_structure_disabled() {
	mut d := new_doc(mode_pdf20)
	mut m := new_struct_manager(false, mut d)
	assert m.ns_id == 0
	assert m.root_id == 0
	assert m.pt_id == 0
	assert m.doc_id == 0
	assert m.next_id == 1
	assert d.next_id == 1
	assert alloc_mcid(mut m, 0) == 0
	assert m.page_mcids.len == 0
	assert m.page_elems.len == 0
	assert add_element(mut m, mut d, new_elem('Document', 0)) == 0
	assert m.elems.len == 0
	assert m.elem_ids.len == 0
	assert d.next_id == 1
	assert build_structure_objects(m).len == 0
	assert catalog_ua_extra(m) == ''
	assert page_struct_parents(m, 0) == -1
	// Zero-value (never-initialized) manager behaves as disabled, no panic.
	mut z := StructManager{}
	assert alloc_mcid(mut z, 0) == 0
	assert build_structure_objects(z).len == 0
	assert catalog_ua_extra(z) == ''
	assert page_struct_parents(z, 3) == -1
}

fn test_structure_tree() {
	mut d := new_doc(mode_pdf20 | mode_pdfua2)
	mut m := new_struct_manager(true, mut d)
	assert m.ns_id == 1
	assert m.root_id == 2
	assert m.pt_id == 3
	assert m.doc_id == 4
	assert m.next_id == 5
	assert d.next_id == 5
	page_id := u64(99)
	doc_id := add_element(mut m, mut d, new_elem('Document', m.root_id))
	assert doc_id == m.doc_id
	assert m.elem_ids.len == 1 && m.elem_ids[0] == doc_id
	// Document -> P
	mut p_elem := new_elem('P', doc_id)
	p_elem.page_id = page_id
	p_elem.page_index = 0
	mcid_p := alloc_mcid(mut m, 0)
	assert mcid_p == 0
	p_elem.mcids << mcid_p
	p_id := add_element(mut m, mut d, p_elem)
	assert p_id == 5
	assert m.elem_ids[m.elem_ids.len - 1] == p_id
	assert m.next_id == d.next_id
	// Document -> Table -> TR -> TD
	tbl_id := add_element(mut m, mut d, new_elem('Table', doc_id))
	mut tr_elem := new_elem('TR', tbl_id)
	tr_id := add_element(mut m, mut d, tr_elem)
	mut td_elem := new_elem('TD', tr_id)
	td_elem.page_id = page_id
	td_elem.page_index = 0
	td_elem.alt = 'cell'
	td_elem.title = 't'
	mcid_td := alloc_mcid(mut m, 0)
	assert mcid_td == 1
	td_elem.mcids << mcid_td
	td_id := add_element(mut m, mut d, td_elem)
	// Link with OBJR
	mut link_elem := new_elem('Link', doc_id)
	link_elem.page_id = page_id
	link_elem.page_index = 0
	mcid_link := alloc_mcid(mut m, 0)
	assert mcid_link == 2
	link_elem.mcids << mcid_link
	link_elem.objrs << u64(77)
	link_id := add_element(mut m, mut d, link_elem)
	m.elems[0].kid_refs << p_id
	m.elems[0].kid_refs << tbl_id
	m.elems[0].kid_refs << link_id
	m.elems[2].kid_refs << tr_id
	m.elems[3].kid_refs << td_id
	objs := build_structure_objects(m)
	assert objs.len == 9
	assert objs[0].id == m.ns_id
	assert objs[0].dict == '/Type /Namespace /NS (http://iso.org/pdf2/ssn)'
	assert objs[1].id == m.root_id
	assert objs[1].dict == '/Type /StructTreeRoot /K 4 0 R /ParentTree 3 0 R /Namespaces [1 0 R]'
	assert objs[2].id == m.pt_id
	assert objs[2].dict == '/Nums [ 0 [ ${p_id} 0 R ${td_id} 0 R ${link_id} 0 R ] ]'
	assert objs[3].id == doc_id
	assert objs[3].dict.contains('/S /Document')
	assert objs[3].dict.contains('/P 2 0 R')
	assert objs[3].dict.contains('/NS 1 0 R')
	assert objs[3].dict.contains('/K [ ${p_id} 0 R ${tbl_id} 0 R ${link_id} 0 R ]')
	assert objs[4].id == p_id
	assert objs[4].dict == '/Type /StructElem /S /P /P ${doc_id} 0 R /Pg 99 0 R /K [ 0 ]'
	assert objs[5].dict.contains('/S /Table')
	assert objs[5].dict.contains('/K [ ${tr_id} 0 R ]')
	assert objs[6].dict.contains('/S /TR')
	assert objs[6].dict.contains('/P ${tbl_id} 0 R')
	assert objs[6].dict.contains('/K [ ${td_id} 0 R ]')
	assert objs[7].id == td_id
	assert objs[7].dict.contains('/S /TD')
	assert objs[7].dict.contains('/P ${tr_id} 0 R')
	assert objs[7].dict.contains('/Pg 99 0 R')
	assert objs[7].dict.contains('/Alt (cell)')
	assert objs[7].dict.contains('/T (t)')
	assert objs[7].dict.contains('/K [ 1 ]')
	assert objs[8].id == link_id
	assert objs[8].dict.contains('/K [ 2 << /Type /OBJR /Obj 77 0 R /Pg 99 0 R >> ]')
	for o in objs {
		assert o.stream.len == 0
		assert !o.is_stream
		assert !o.compress
	}
	extra := catalog_ua_extra(m)
	assert extra == '/MarkInfo << /Marked true >> /Lang (en-US) /ViewerPreferences << /DisplayDocTitle true >> /StructTreeRoot 2 0 R '
	// Only the first Document uses the reserved doc id; a second one allocs.
	doc2_id := add_element(mut m, mut d, new_elem('Document', m.root_id))
	assert doc2_id != m.doc_id
	assert doc2_id == link_id + 1
	assert m.elem_ids[m.elem_ids.len - 1] == doc2_id
}

fn test_structure_mcid_independence() {
	mut d := new_doc(mode_pdf20 | mode_pdfua2)
	mut m := new_struct_manager(true, mut d)
	assert alloc_mcid(mut m, 0) == 0
	assert alloc_mcid(mut m, 0) == 1
	assert alloc_mcid(mut m, 0) == 2
	// Page 1 counts from 0 independently of page 0.
	assert alloc_mcid(mut m, 1) == 0
	assert alloc_mcid(mut m, 1) == 1
	assert alloc_mcid(mut m, 0) == 3
	assert m.page_mcids.len == 2
	assert m.page_elems.len == 2
	assert m.page_mcids[0] == [u64(0), u64(1), u64(2), u64(3)]
	assert m.page_mcids[1] == [u64(0), u64(1)]
	assert m.page_elems[0] == [m.doc_id, m.doc_id, m.doc_id, m.doc_id]
	assert m.page_elems[1] == [m.doc_id, m.doc_id]
	for p in 0 .. m.page_mcids.len {
		assert m.page_mcids[p].len == m.page_elems[p].len
	}
}

fn test_structure_gap() {
	mut d := new_doc(mode_pdf20 | mode_pdfua2)
	mut m := new_struct_manager(true, mut d)
	doc_id := add_element(mut m, mut d, new_elem('Document', m.root_id))
	mut td := new_elem('TD', doc_id)
	td.page_id = 42
	td.page_index = 1
	td.mcids << u64(2)
	td_id := add_element(mut m, mut d, td)
	assert m.page_mcids.len == 2
	assert m.page_elems.len == 2
	assert m.page_elems[1].len == 3
	assert m.page_elems[1][0] == doc_id
	assert m.page_elems[1][1] == doc_id
	assert m.page_elems[1][2] == td_id
	assert m.page_mcids[1] == [u64(0), u64(1), u64(2)]
	objs := build_structure_objects(m)
	assert objs[2].dict == '/Nums [ 1 [ ${doc_id} 0 R ${doc_id} 0 R ${td_id} 0 R ] ]'
}

fn test_structure_page_struct_parents() {
	mut d := new_doc(mode_pdf20 | mode_pdfua2)
	mut m := new_struct_manager(true, mut d)
	assert page_struct_parents(m, 0) == 0
	assert page_struct_parents(m, 3) == 3
	assert page_struct_parents(m, -1) == -1
	assert page_struct_parents(m, -100) == -1
	_ := alloc_mcid(mut m, 0)
	assert page_struct_parents(m, 0) == 0
}

fn test_structure_value_semantics() {
	mut d := new_doc(mode_pdf20 | mode_pdfua2)
	mut m := new_struct_manager(true, mut d)
	doc_id := add_element(mut m, mut d, new_elem('Document', m.root_id))
	mut p_elem := new_elem('P', doc_id)
	p_elem.page_id = 99
	p_elem.page_index = 0
	mcid := alloc_mcid(mut m, 0)
	p_elem.mcids << mcid
	p_elem.alt = 'orig'
	p_id := add_element(mut m, mut d, p_elem)
	// Mutate the caller's copy every way possible after add_element.
	p_elem.ty = 'X'
	p_elem.alt = 'changed'
	p_elem.title = 'changed'
	p_elem.page_id = 7
	p_elem.mcids[0] = 77
	p_elem.mcids << u64(88)
	p_elem.kid_refs << u64(123)
	stored := m.elems[1]
	assert stored.ty == 'P'
	assert stored.alt == 'orig'
	assert stored.title == ''
	assert stored.page_id == 99
	assert stored.mcids == [mcid]
	assert stored.kid_refs.len == 0
	objs := build_structure_objects(m)
	assert objs[4].id == p_id
	assert objs[4].dict.contains('/S /P')
	assert objs[4].dict.contains('/Alt (orig)')
	assert objs[4].dict.contains('/K [ 0 ]')
	assert !objs[4].dict.contains('77')
}

fn test_structure_empty_enabled() {
	mut d := new_doc(mode_pdf20 | mode_pdfua2)
	m := new_struct_manager(true, mut d)
	objs := build_structure_objects(m)
	assert objs.len == 3
	assert objs[0].dict == '/Type /Namespace /NS (http://iso.org/pdf2/ssn)'
	assert objs[1].dict == '/Type /StructTreeRoot /K 4 0 R /ParentTree 3 0 R /Namespaces [1 0 R]'
	assert objs[2].dict == '/Nums [ ]'
}

fn test_structure_huge_indexes() {
	mut d := new_doc(mode_pdf20 | mode_pdfua2)
	mut m := new_struct_manager(true, mut d)
	// 1e9 page must return promptly, untouched (capped), not loop forever.
	assert alloc_mcid(mut m, 1_000_000_000) == 0
	assert m.page_mcids.len == 0
	assert m.page_elems.len == 0
	// Moderate indexes still work afterwards.
	assert alloc_mcid(mut m, 5) == 0
	assert m.page_mcids.len == 6
	assert m.page_elems.len == 6
	// Huge mcid on a normal page: element stored, slot skipped, no hang.
	mut td := new_elem('TD', m.doc_id)
	td.page_index = 0
	td.mcids << u64(1_000_000_000)
	td_id := add_element(mut m, mut d, td)
	assert td_id != 0
	assert m.elems.len == 1
	assert m.page_mcids[0].len == 0
	// Huge page_index on an element: stored, no growth.
	mut far := new_elem('P', m.doc_id)
	far.page_index = 2_000_000_000
	far.mcids << u64(0)
	far_id := add_element(mut m, mut d, far)
	assert far_id != 0
	assert m.page_mcids.len == 6
	assert m.page_elems.len == 6
}

fn test_structure_alloc_mcid_cap_after_filled_slots() {
	// Regression: alloc_mcid itself honours the mcid cap. Filling
	// slots through mcid == cap must make the next alloc_mcid a
	// no-op returning 0, not hand out cap+1 and keep growing.
	mut d := new_doc(mode_pdf20 | mode_pdfua2)
	mut m := new_struct_manager(true, mut d)
	mut e := new_elem('P', m.doc_id)
	e.page_index = 0
	e.mcids << u64(1000000)
	_ = add_element(mut m, mut d, e)
	assert m.page_mcids[0].len == 1000001
	assert alloc_mcid(mut m, 0) == 0
	assert m.page_mcids[0].len == 1000001
	assert m.page_elems[0].len == 1000001
	// Building the ParentTree at the cap must also return promptly
	// (byte-buffer appends; string += was quadratic here).
	objs := build_structure_objects(m)
	assert objs.len == 4
}

fn test_structure_repeated_cycles() {
	mut d := new_doc(mode_pdf20 | mode_pdfua2)
	for cycle in 0 .. 3 {
		mut m := new_struct_manager(true, mut d)
		base := u64(1 + cycle * 4)
		assert m.ns_id == base
		assert m.root_id == base + 1
		assert m.pt_id == base + 2
		assert m.doc_id == base + 3
		assert m.next_id == base + 4
		doc_id := add_element(mut m, mut d, new_elem('Document', m.root_id))
		assert doc_id == m.doc_id
		assert alloc_mcid(mut m, 0) == 0
		objs := build_structure_objects(m)
		assert objs.len == 4
		assert objs[1].dict.contains('/K ${m.doc_id} 0 R')
	}
	assert d.next_id == 13
}

fn test_structure_many_pages_one_p_each() {
	// Render shape at larger scale: one P elem (MCID 0) per page under
	// the Document. Guards the byte-buffer dict building (elem_dict /
	// ParentTree) against output drift and quadratic blow-ups.
	mut d := new_doc(mode_pdf20 | mode_pdfua2)
	mut m := new_struct_manager(true, mut d)
	doc_id := add_element(mut m, mut d, new_elem('Document', m.root_id))
	mut p_ids := []u64{}
	for pi in 0 .. 60 {
		mut e := new_elem('P', doc_id)
		e.page_index = pi
		e.mcids << u64(0)
		p_ids << add_element(mut m, mut d, e)
	}
	m.elems[0].kid_refs = p_ids.clone()
	objs := build_structure_objects(m)
	// Namespace + StructTreeRoot + ParentTree + Document + 60 P elems.
	assert objs.len == 64
	pt := objs[2].dict
	assert pt.starts_with('/Nums [ 0 [')
	assert pt.contains(' 59 [ ${p_ids[59]} 0 R ] ]')
	assert pt.ends_with(' ] ]')
	assert objs[3].dict.contains('/K [ ${p_ids[0]} 0 R')
	assert objs[3].dict.contains('${p_ids[59]} 0 R ]')
	assert objs[4].dict == '/Type /StructElem /S /P /P ${doc_id} 0 R /K [ 0 ]'
	assert objs[63].dict == '/Type /StructElem /S /P /P ${doc_id} 0 R /K [ 0 ]'
}
