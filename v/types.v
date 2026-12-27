module main

pub const mode_pdf20 = u64(1)
pub const mode_pdfa4 = u64(2)
pub const mode_pdfua2 = u64(4)
pub const mode_embed_fonts = u64(8)
pub const align_left = u64(0)
pub const align_center = u64(1)
pub const align_right = u64(2)

pub struct RGB {
pub mut:
	r f64
	g f64
	b f64
}

pub struct Point {
pub mut:
	x f64
	y f64
}

pub struct Rect {
pub mut:
	x f64
	y f64
	w f64
	h f64
}

// One PDF object. dict is the dict INNER text WITHOUT the surrounding
// << >> and WITHOUT /Length (doc.v assembler adds them). stream holds RAW
// bytes; when compress is true the assembler zlib-deflates it and adds
// /Filter /FlateDecode.
pub struct PdfObj {
pub mut:
	id        u64
	dict      string
	stream    []u8
	is_stream bool
	compress  bool
}

pub struct PdfDoc {
pub mut:
	mode       u64
	next_id    u64
	catalog_id u64
	pages_id   u64
	objects    []PdfObj
}

pub struct FontRes {
pub mut:
	name string
	obj  u64
}

pub struct ImageRes {
pub mut:
	name string
	obj  u64
}

pub struct PageSpec {
pub mut:
	w                f64
	h                f64
	content          string
	fonts            []FontRes
	images           []ImageRes
	annots           []u64
	struct_parents   i64
	tabs_s           bool
	colorspace_extra string
}

pub fn new_page_spec(w f64, h f64) PageSpec {
	return PageSpec{
		w:              w
		h:              h
		struct_parents: -1
	}
}

pub fn font_res_clone(r FontRes) FontRes {
	return FontRes{
		name: r.name
		obj:  r.obj
	}
}

pub fn font_res_vec_clone(rs []FontRes) []FontRes {
	return rs.clone()
}
