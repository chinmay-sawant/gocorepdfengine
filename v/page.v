module main

// Page/catalog/info dict emitters. Each returns dict INNER text (no
// surrounding << >>, no /Length), matching blood/page.blood exactly.
// Empty fonts/images/annots and struct_parents < 0 simply omit those
// keys, so malformed/partial specs never cause indexing or panics.

pub fn page_dict(spec PageSpec, pages_id u64, content_id u64) string {
	mut out := '/Type /Page /Parent ${pages_id} 0 R /MediaBox [0 0 ${fmt_num(spec.w)} ${fmt_num(spec.h)}] /Contents ${content_id} 0 R /Resources <<'
	if spec.colorspace_extra.len > 0 {
		out += ' '
		out += spec.colorspace_extra
	}
	if spec.fonts.len > 0 {
		out += ' /Font <<'
		for f in spec.fonts {
			out += ' /${f.name} ${f.obj} 0 R'
		}
		out += ' >>'
	}
	if spec.images.len > 0 {
		out += ' /XObject <<'
		for im in spec.images {
			out += ' /${im.name} ${im.obj} 0 R'
		}
		out += ' >>'
	}
	out += ' >>'
	if spec.struct_parents >= 0 {
		out += ' /StructParents ${spec.struct_parents}'
	}
	if spec.tabs_s {
		out += ' /Tabs /S'
	}
	if spec.annots.len > 0 {
		out += ' /Annots ['
		for a in spec.annots {
			out += ' ${a} 0 R'
		}
		out += ' ]'
	}
	return out
}

pub fn pages_dict(kids []u64) string {
	mut out := '/Type /Pages /Kids ['
	for k in kids {
		out += ' ${k} 0 R'
	}
	out += ' ] /Count ${kids.len}'
	return out
}

pub fn catalog_dict(pages_id u64, extra string) string {
	mut out := '/Type /Catalog /Pages ${pages_id} 0 R'
	if extra != '' {
		out += ' '
		out += extra
	}
	return out
}

pub fn info_dict(title string, author string) string {
	mut out := ''
	if title != '' {
		out += '/Title '
		out += pdf_string(title)
		out += ' '
	}
	if author != '' {
		out += '/Author '
		out += pdf_string(author)
		out += ' '
	}
	out += '/Creator (gocorepdfengine) /Producer (gocorepdfengine)'
	return out
}
