module main

pub struct StructElem {
pub mut:
	ty         string
	parent     u64
	kid_refs   []u64
	mcids      []u64
	objrs      []u64
	page_id    u64
	page_index i64
	alt        string
	title      string
}

pub struct StructManager {
pub mut:
	enabled    bool
	ns_id      u64
	root_id    u64
	pt_id      u64
	doc_id     u64
	next_id    u64
	elems      []StructElem
	elem_ids   []u64
	page_mcids [][]u64
	page_elems [][]u64
}

// Safety caps: page_index / mcid are caller-controlled u64s and the public
// signatures return plain u64/i64 (no error channel). Above these bounds
// alloc_mcid is a no-op returning 0 and add_element stores the element but
// skips ParentTree slot recording, instead of looping/OOM-ing like a naive
// Blood grow_page_vecs port would on e.g. page_index 1e9.
const max_struct_page_index = u64(1_000_000)
const max_struct_mcid = u64(1_000_000)

// new_struct_manager creates a manager; when enabled it reserves the
// namespace, StructTreeRoot, ParentTree and Document ids from d (in that
// order), otherwise all ids stay 0 and nothing is allocated.
pub fn new_struct_manager(enabled bool, mut d PdfDoc) StructManager {
	mut ns_id := u64(0)
	mut root_id := u64(0)
	mut pt_id := u64(0)
	mut doc_id := u64(0)
	if enabled {
		ns_id = alloc_id(mut d)
		root_id = alloc_id(mut d)
		pt_id = alloc_id(mut d)
		doc_id = alloc_id(mut d)
	}
	return StructManager{
		enabled: enabled
		ns_id:   ns_id
		root_id: root_id
		pt_id:   pt_id
		doc_id:  doc_id
		next_id: d.next_id
	}
}

// new_elem creates an element of type ty under parent with page_index -1.
pub fn new_elem(ty string, parent u64) StructElem {
	return StructElem{
		ty:         ty
		parent:     parent
		page_index: -1
	}
}

// Byte-buffer appends keep dict building linear: V string `+=` in a
// loop recopies the whole string each iteration, which is quadratic
// (effectively a hang) at the 1e6-slot caps used below. Appending by
// index (s[i] is a u8) also avoids allocating a .bytes() copy per call.
fn struct_push_str(mut b []u8, s string) {
	for i in 0 .. s.len {
		b << s[i]
	}
}

fn clone_elem(e StructElem) StructElem {
	return StructElem{
		ty:         e.ty
		parent:     e.parent
		kid_refs:   e.kid_refs.clone()
		mcids:      e.mcids.clone()
		objrs:      e.objrs.clone()
		page_id:    e.page_id
		page_index: e.page_index
		alt:        e.alt
		title:      e.title
	}
}

// Grow page_mcids/page_elems in lockstep to include page (invariant: the
// parallel arrays always have the same length). False when page is capped.
fn grow_page_vecs(mut m StructManager, page u64) bool {
	if page > max_struct_page_index {
		return false
	}
	want := int(page) + 1
	for m.page_mcids.len < want {
		m.page_mcids << []u64{}
	}
	for m.page_elems.len < want {
		m.page_elems << []u64{}
	}
	return true
}

// Extend page's slots up to and including mcid (mcids filled with their
// index, elems with doc_id), as Blood ensure_mcid_slot. False when capped.
fn ensure_mcid_slot(mut m StructManager, page u64, mcid u64) bool {
	if mcid > max_struct_mcid {
		return false
	}
	if !grow_page_vecs(mut m, page) {
		return false
	}
	p := int(page)
	mc := int(mcid)
	mut mcids := m.page_mcids[p]
	for mcids.len <= mc {
		mcids << u64(mcids.len)
	}
	m.page_mcids[p] = mcids
	mut elems := m.page_elems[p]
	for elems.len <= mc {
		elems << m.doc_id
	}
	m.page_elems[p] = elems
	return true
}

// alloc_mcid returns the next per-page MCID (counting from 0) and records
// the Document elem as its owner until add_element claims it. Disabled
// managers, page_index above max_struct_page_index, and pages whose
// next MCID would exceed max_struct_mcid return 0 without growing
// (the mcid cap also bounds repeated alloc_mcid calls, not just
// ensure_mcid_slot's explicit mcid argument).
pub fn alloc_mcid(mut m StructManager, page_index u64) u64 {
	if !m.enabled {
		return 0
	}
	if !grow_page_vecs(mut m, page_index) {
		return 0
	}
	p := int(page_index)
	if u64(m.page_mcids[p].len) > max_struct_mcid {
		return 0
	}
	mcid := u64(m.page_mcids[p].len)
	mut mcids := m.page_mcids[p]
	mcids << mcid
	m.page_mcids[p] = mcids
	mut elems := m.page_elems[p]
	elems << m.doc_id
	m.page_elems[p] = elems
	return mcid
}

// add_element stores a deep copy of elem and returns its object id (also
// appended to elem_ids). The first Document elem reuses the reserved
// doc_id; others allocate from d. Disabled managers store nothing, return 0.
pub fn add_element(mut m StructManager, mut d PdfDoc, elem StructElem) u64 {
	if !m.enabled {
		return 0
	}
	mut id := u64(0)
	if elem.ty == 'Document' && m.doc_id != 0 && !m.elem_ids.contains(m.doc_id) {
		id = m.doc_id
	} else {
		id = alloc_id(mut d)
	}
	// Deep clone: later mutations of the caller's elem (incl. its arrays)
	// must not affect the stored copy.
	m.elems << clone_elem(elem)
	m.elem_ids << id
	m.next_id = d.next_id
	if elem.page_index >= 0 {
		page := u64(elem.page_index)
		if page <= max_struct_page_index {
			for mcid in elem.mcids {
				if ensure_mcid_slot(mut m, page, mcid) {
					p := int(page)
					mut pe := m.page_elems[p]
					mc := int(mcid)
					if mc < pe.len {
						pe[mc] = id
					}
					m.page_elems[p] = pe
				}
			}
		}
	}
	return id
}

fn elem_dict(m StructManager, e StructElem) string {
	mut s := []u8{}
	struct_push_str(mut s, '/Type /StructElem /S /${e.ty}')
	if e.parent > 0 {
		struct_push_str(mut s, ' /P ${ref_str(e.parent)}')
	}
	if e.ty == 'Document' && m.ns_id > 0 {
		struct_push_str(mut s, ' /NS ${ref_str(m.ns_id)}')
	}
	if e.page_id > 0 {
		struct_push_str(mut s, ' /Pg ${ref_str(e.page_id)}')
	}
	if e.alt.len > 0 {
		struct_push_str(mut s, ' /Alt ${pdf_string(e.alt)}')
	}
	if e.title.len > 0 {
		struct_push_str(mut s, ' /T ${pdf_string(e.title)}')
	}
	if e.mcids.len > 0 || e.kid_refs.len > 0 || e.objrs.len > 0 {
		struct_push_str(mut s, ' /K [')
		for mcid in e.mcids {
			struct_push_str(mut s, ' ${mcid}')
		}
		for kid in e.kid_refs {
			struct_push_str(mut s, ' ${ref_str(kid)}')
		}
		for o in e.objrs {
			struct_push_str(mut s, ' << /Type /OBJR /Obj ${ref_str(o)} /Pg ${ref_str(e.page_id)} >>')
		}
		struct_push_str(mut s, ' ]')
	}
	return s.bytestr()
}

// build_structure_objects emits Namespace, StructTreeRoot, ParentTree and
// one StructElem object per stored element (ids from elem_ids reservations).
pub fn build_structure_objects(m StructManager) []PdfObj {
	if !m.enabled {
		return []
	}
	mut objs := []PdfObj{}
	objs << PdfObj{
		id:        m.ns_id
		dict:      '/Type /Namespace /NS ${pdf_string('http://iso.org/pdf2/ssn')}'
		stream:    []u8{}
		is_stream: false
		compress:  false
	}
	objs << PdfObj{
		id:        m.root_id
		dict:      '/Type /StructTreeRoot /K ${ref_str(m.doc_id)} /ParentTree ${ref_str(m.pt_id)} /Namespaces [${ref_str(m.ns_id)}]'
		stream:    []u8{}
		is_stream: false
		compress:  false
	}
	mut pt := []u8{}
	struct_push_str(mut pt, '/Nums [')
	for p in 0 .. m.page_mcids.len {
		if m.page_mcids[p].len > 0 {
			struct_push_str(mut pt, ' ${p} [')
			for j in 0 .. m.page_mcids[p].len {
				mut eid := u64(0)
				if p < m.page_elems.len && j < m.page_elems[p].len {
					eid = m.page_elems[p][j]
				}
				if eid == 0 {
					eid = m.doc_id
				}
				struct_push_str(mut pt, ' ${ref_str(eid)}')
			}
			struct_push_str(mut pt, ' ]')
		}
	}
	struct_push_str(mut pt, ' ]')
	objs << PdfObj{
		id:        m.pt_id
		dict:      pt.bytestr()
		stream:    []u8{}
		is_stream: false
		compress:  false
	}
	for i in 0 .. m.elems.len {
		if i >= m.elem_ids.len {
			break
		}
		objs << PdfObj{
			id:        m.elem_ids[i]
			dict:      elem_dict(m, m.elems[i])
			stream:    []u8{}
			is_stream: false
			compress:  false
		}
	}
	return objs
}

// catalog_ua_extra returns the UA-2 catalog entries, or '' when disabled.
pub fn catalog_ua_extra(m StructManager) string {
	if !m.enabled {
		return ''
	}
	return '/MarkInfo << /Marked true >> /Lang (en-US) /ViewerPreferences << /DisplayDocTitle true >> /StructTreeRoot ${ref_str(m.root_id)} '
}

// page_struct_parents returns page_index as the /StructParents key, or -1 when the manager is disabled (incl. zero value) or page_index is negative.
pub fn page_struct_parents(m StructManager, page_index i64) i64 {
	if !m.enabled || page_index < 0 {
		return -1
	}
	return page_index
}
