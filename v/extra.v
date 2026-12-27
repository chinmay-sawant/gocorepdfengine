module main

pub struct Bookmark {
pub mut:
	title   string
	page_id u64
	y       f64
}

// add_outline: allocate root + all item objects first, then write the
// /Outlines root and each item (/Title, /Parent, [/Prev], [/Next],
// /Dest [page /XYZ 0 y null]). Empty items returns 0 and adds nothing.
pub fn add_outline(mut d PdfDoc, items []Bookmark) u64 {
	if items.len == 0 {
		return 0
	}
	root_id := alloc_id(mut d)
	n := items.len
	mut ids := []u64{}
	for _ in 0 .. n {
		ids << alloc_id(mut d)
	}
	// Freshly allocated ids normally cannot collide, but a hand-built
	// PdfDoc (next_id behind existing objects, or allocator wrap at
	// u64max) can make them collide. The signature has no error
	// channel, so validate before writing any object and return 0 on
	// collision instead of panicking mid-way with a partial outline.
	mut candidates := [root_id]
	for cid in ids {
		candidates << cid
	}
	for ci in 0 .. candidates.len {
		cid := candidates[ci]
		if cid == 0 {
			return 0
		}
		for cj in 0 .. ci {
			if candidates[cj] == cid {
				return 0
			}
		}
		for o in d.objects {
			if o.id == cid {
				return 0
			}
		}
	}
	first_id := ids[0]
	last_id := ids[n - 1]
	add_obj_at(mut d, root_id, '/Type /Outlines /Count ${n} /First ${first_id} 0 R /Last ${last_id} 0 R') or {
		return 0
	}
	for i in 0 .. n {
		mut dict := '/Title ${pdf_string(items[i].title)} /Parent ${root_id} 0 R'
		if i > 0 {
			dict += ' /Prev ${ids[i - 1]} 0 R'
		}
		if i + 1 < n {
			dict += ' /Next ${ids[i + 1]} 0 R'
		}
		dict += ' /Dest [${items[i].page_id} 0 R /XYZ 0 ${fmt_num(items[i].y)} null]'
		add_obj_at(mut d, ids[i], dict) or { return 0 }
	}
	return root_id
}

// outline_catalog_extra: '/Outlines <root> 0 R ' (trailing space, as
// Blood) when root_id > 0, else ''.
pub fn outline_catalog_extra(root_id u64) string {
	if root_id > 0 {
		return '/Outlines ${root_id} 0 R '
	}
	return ''
}

// add_link_annot: /Link annot with /Rect from r, /Border [0 0 0] and a
// /URI action. Mirrors Blood exactly: page_id is unused, no /P entry.
pub fn add_link_annot(mut d PdfDoc, page_id u64, r Rect, uri string) u64 {
	x1 := fmt_num(r.x)
	y1 := fmt_num(r.y)
	x2 := fmt_num(r.x + r.w)
	y2 := fmt_num(r.y + r.h)
	mut dict := '/Type /Annot /Subtype /Link /Rect [${x1} ${y1} ${x2} ${y2}] /Border [0 0 0] /A << /S /URI /URI '
	dict += pdf_string(uri)
	dict += ' >>'
	return add_obj(mut d, dict)
}
