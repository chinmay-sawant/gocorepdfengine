module main

fn extra_link_id(d PdfDoc, id u64, marker string) u64 {
	for o in d.objects {
		if o.id == id {
			parts := o.dict.split(marker)
			if parts.len > 1 {
				return u64(parts[1].split(' ')[0].int())
			}
			return 0
		}
	}
	return 0
}

fn test_extra_empty_outline_returns_zero() {
	mut d := new_doc(mode_pdf20)
	items := []Bookmark{}
	assert add_outline(mut d, items) == 0
	assert d.objects.len == 0
	assert d.next_id == 1
	assert outline_catalog_extra(0) == ''
}

fn test_extra_outline_three_bookmarks() {
	mut d := new_doc(mode_pdf20)
	items := [
		Bookmark{
			title:   'Chapter One'
			page_id: 10
			y:       700.0
		},
		Bookmark{
			title:   'Chapter Two'
			page_id: 11
			y:       650.5
		},
		Bookmark{
			title:   'Chapter Three'
			page_id: 12
			y:       600.0
		},
	]
	root := add_outline(mut d, items)
	assert root == 1
	assert outline_catalog_extra(root) == '/Outlines 1 0 R '
	assert d.objects.len == 4
	assert d.objects[0].id == 1
	assert d.objects[0].dict == '/Type /Outlines /Count 3 /First 2 0 R /Last 4 0 R'
	assert d.objects[1].id == 2
	assert d.objects[1].dict == '/Title (Chapter One) /Parent 1 0 R /Next 3 0 R /Dest [10 0 R /XYZ 0 700 null]'
	assert d.objects[1].dict.contains('/Prev') == false
	assert d.objects[2].id == 3
	assert d.objects[2].dict == '/Title (Chapter Two) /Parent 1 0 R /Prev 2 0 R /Next 4 0 R /Dest [11 0 R /XYZ 0 650.5 null]'
	assert d.objects[3].id == 4
	assert d.objects[3].dict == '/Title (Chapter Three) /Parent 1 0 R /Prev 3 0 R /Dest [12 0 R /XYZ 0 600 null]'
	assert d.objects[3].dict.contains('/Next') == false
}

fn test_extra_outline_title_escaping() {
	mut d := new_doc(mode_pdf20)
	items := [
		Bookmark{
			title:   'A (B) \\ C'
			page_id: 10
			y:       700.0
		},
	]
	root := add_outline(mut d, items)
	assert root == 1
	assert d.objects.len == 2
	assert d.objects[1].dict.contains('/Title (A \\(B\\) \\\\ C)')
	assert d.objects[1].dict == '/Title (A \\(B\\) \\\\ C) /Parent 1 0 R /Dest [10 0 R /XYZ 0 700 null]'
}

fn test_extra_outline_chain_terminates() {
	mut d := new_doc(mode_pdf20)
	items := [
		Bookmark{
			title:   'One'
			page_id: 10
			y:       700.0
		},
		Bookmark{
			title:   'Two'
			page_id: 11
			y:       650.0
		},
		Bookmark{
			title:   'Three'
			page_id: 12
			y:       600.0
		},
	]
	_ := add_outline(mut d, items)
	mut forward := []u64{}
	mut cur := u64(2)
	for cur != 0 && forward.len < 10 {
		forward << cur
		cur = extra_link_id(d, cur, '/Next ')
	}
	assert cur == 0
	assert forward.len == 3
	assert forward[0] == 2
	assert forward[1] == 3
	assert forward[2] == 4
	mut backward := []u64{}
	cur = 4
	for cur != 0 && backward.len < 10 {
		backward << cur
		cur = extra_link_id(d, cur, '/Prev ')
	}
	assert cur == 0
	assert backward.len == 3
	assert backward[0] == 4
	assert backward[1] == 3
	assert backward[2] == 2
	pdf := build_pdf(d) or { panic(err.msg()) }
	s := pdf.bytestr()
	assert s.contains('/Type /Outlines')
	assert s.contains('/Title (Two)')
}

fn test_extra_catalog_extra_empty_vs_root() {
	assert outline_catalog_extra(0) == ''
	assert outline_catalog_extra(1) == '/Outlines 1 0 R '
	assert outline_catalog_extra(42) == '/Outlines 42 0 R '
}

fn test_extra_link_annot_rect_uri_escaping() {
	mut d := new_doc(mode_pdf20)
	r := Rect{
		x: 10.0
		y: 20.0
		w: 100.0
		h: 30.0
	}
	uri := 'https://example.com/a(b)\\c'
	id := add_link_annot(mut d, 7, r, uri)
	assert id == 1
	assert d.objects.len == 1
	assert d.objects[0].dict == '/Type /Annot /Subtype /Link /Rect [10 20 110 50] /Border [0 0 0] /A << /S /URI /URI (https://example.com/a\\(b\\)\\\\c) >>'
	assert d.objects[0].dict.contains('/P ') == false
}

fn test_extra_link_annot_fractional_rect() {
	mut d := new_doc(mode_pdf20)
	r := Rect{
		x: 1.5
		y: 2.25
		w: 10.0
		h: 5.5
	}
	id := add_link_annot(mut d, 7, r, 'https://example.com')
	assert id == 1
	assert d.objects[0].dict.contains('/Rect [1.5 2.25 11.5 7.75]')
}

fn test_extra_outline_id_collision_no_panic() {
	// Regression: a hand-built doc whose next_id trails an existing
	// object id makes the outline allocator hand out a colliding id.
	// add_outline must return 0 with no partial objects, not panic.
	mut d := new_doc(mode_pdf20)
	d.objects << PdfObj{
		id:   2
		dict: '/Preexisting'
	}
	items := [
		Bookmark{
			title:   'One'
			page_id: 10
			y:       700.0
		},
		Bookmark{
			title:   'Two'
			page_id: 11
			y:       650.0
		},
	]
	assert add_outline(mut d, items) == 0
	assert d.objects.len == 1
	assert d.objects[0].dict == '/Preexisting'
}
