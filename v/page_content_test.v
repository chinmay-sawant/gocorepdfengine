module main

import math

fn test_page_dict_full() {
	mut spec := new_page_spec(595.28, 841.89)
	spec.fonts << FontRes{
		name: 'F1'
		obj:  7
	}
	spec.fonts << FontRes{
		name: 'F2'
		obj:  8
	}
	spec.images << ImageRes{
		name: 'Im1'
		obj:  9
	}
	spec.annots << u64(11)
	spec.struct_parents = 0
	spec.tabs_s = true
	spec.colorspace_extra = '/ColorSpace << /DefaultRGB [/ICCBased 3 0 R] >>'
	d := page_dict(spec, 2, 5)
	assert d == '/Type /Page /Parent 2 0 R /MediaBox [0 0 595.28 841.89] /Contents 5 0 R /Resources << /ColorSpace << /DefaultRGB [/ICCBased 3 0 R] >> /Font << /F1 7 0 R /F2 8 0 R >> /XObject << /Im1 9 0 R >> >> /StructParents 0 /Tabs /S /Annots [ 11 0 R ]'
}

fn test_page_dict_minimal_and_partial() {
	spec := new_page_spec(100.0, 200.0)
	assert page_dict(spec, 2, 5) == '/Type /Page /Parent 2 0 R /MediaBox [0 0 100 200] /Contents 5 0 R /Resources << >>'

	mut fonts_only := new_page_spec(200.0, 100.5)
	fonts_only.fonts << FontRes{
		name: 'F9'
		obj:  42
	}
	assert page_dict(fonts_only, 3, 6) == '/Type /Page /Parent 3 0 R /MediaBox [0 0 200 100.5] /Contents 6 0 R /Resources << /Font << /F9 42 0 R >> >>'

	mut misc := new_page_spec(10.0, 20.0)
	misc.struct_parents = 3
	misc.tabs_s = true
	misc.annots << u64(11)
	misc.annots << u64(12)
	assert page_dict(misc, 2, 5) == '/Type /Page /Parent 2 0 R /MediaBox [0 0 10 20] /Contents 5 0 R /Resources << >> /StructParents 3 /Tabs /S /Annots [ 11 0 R 12 0 R ]'

	// Negative StructParents (any value < 0) omits the key.
	mut neg := new_page_spec(10.0, 20.0)
	neg.struct_parents = -5
	assert page_dict(neg, 2, 5) == '/Type /Page /Parent 2 0 R /MediaBox [0 0 10 20] /Contents 5 0 R /Resources << >>'
}

fn test_page_pages_catalog_info_exact() {
	assert pages_dict([u64(3), 4]) == '/Type /Pages /Kids [ 3 0 R 4 0 R ] /Count 2'
	assert pages_dict([]) == '/Type /Pages /Kids [ ] /Count 0'
	assert pages_dict([u64(7)]) == '/Type /Pages /Kids [ 7 0 R ] /Count 1'

	assert catalog_dict(2, '') == '/Type /Catalog /Pages 2 0 R'
	assert catalog_dict(2, '/Info 9 0 R ') == '/Type /Catalog /Pages 2 0 R /Info 9 0 R '
	assert catalog_dict(2, '/MarkInfo << /Marked true >>') == '/Type /Catalog /Pages 2 0 R /MarkInfo << /Marked true >>'

	assert info_dict('', '') == '/Creator (gocorepdfengine) /Producer (gocorepdfengine)'
	assert info_dict('My (Title)', 'Ann') == '/Title (My \\(Title\\)) /Author (Ann) /Creator (gocorepdfengine) /Producer (gocorepdfengine)'
	assert info_dict('T', '') == '/Title (T) /Creator (gocorepdfengine) /Producer (gocorepdfengine)'
	assert info_dict('', 'A') == '/Author (A) /Creator (gocorepdfengine) /Producer (gocorepdfengine)'
}

fn test_content_text_ops() {
	mut c := new_content()
	c.c_bt()
	c.c_tf('F1', 12.0)
	c.c_td(72.0, 700.0)
	c.c_tj('Hi (x)')
	c.c_et()
	assert c.buf.bytestr() == 'BT\n/F1 12 Tf\n72 700 Td\n(Hi \\(x\\)) Tj\nET\n'
	assert content_bytes(c).len == c.buf.len
	assert content_bytes(c).bytestr() == c.buf.bytestr()
}

fn test_content_tj_cid_and_bdc() {
	mut c := new_content()
	c.c_bdc('P', 0)
	c.c_tj_cid('A')
	c.c_emc()
	assert c.buf.bytestr() == '/P <</MCID 0>> BDC\n<0041> Tj\nEMC\n'

	mut c2 := new_content()
	c2.c_tj_cid('Aé')
	assert c2.buf.bytestr() == '<004100E9> Tj\n'
}

fn test_content_tj_cid_hex_astral_and_empty() {
	mut empty := new_content()
	empty.c_tj_cid('')
	assert empty.buf.bytestr() == '<> Tj\n'

	mut astral := new_content()
	astral.c_tj_cid('😀')
	// U+1F600 needs 5 hex digits: minimum-4 padding must not truncate.
	assert astral.buf.bytestr() == '<1F600> Tj\n'

	mut mixed := new_content()
	mixed.c_tj_cid('A😀é')
	assert mixed.buf.bytestr() == '<00411F60000E9> Tj\n'

	mut bmp := new_content()
	bmp.c_tj_cid('￿')
	assert bmp.buf.bytestr() == '<FFFF> Tj\n'
}

fn test_content_path_ops() {
	mut c := new_content()
	c.c_q_save()
	c.c_rg(1.0, 0.0, 0.5)
	c.c_rg_stroke(0.0, 0.0, 0.0)
	c.c_w(0.5)
	c.c_re(36.0, 700.0, 100.0, 20.0)
	c.c_f()
	c.c_m(36.0, 700.0)
	c.c_l(136.0, 700.0)
	c.c_h()
	c.c_close_stroke()
	c.c_stroke()
	c.c_g(0.85)
	c.c_cm(1.0, 0.0, 0.0, 1.0, 10.0, 20.0)
	c.c_do('Im1')
	c.c_bmc('Artifact')
	c.c_q_restore()
	assert c.buf.bytestr() == 'q\n1 0 0.5 rg\n0 0 0 RG\n0.5 w\n36 700 100 20 re\nf\n36 700 m\n136 700 l\nh\ns\nS\n0.85 g\n1 0 0 1 10 20 cm\n/Im1 Do\n/Artifact BMC\nQ\n'
}

fn test_content_tm_tl_artifact() {
	mut c := new_content()
	c.c_tm(1.0, 0.0, 0.0, 1.0, 72.0, 691.89)
	c.c_tl(14.0)
	c.c_artifact_top()
	c.c_bdc('Span', 42)
	assert c.buf.bytestr() == '1 0 0 1 72 691.89 Tm\n14 TL\n/Artifact << /Attached [/Top] /Type /Pagination >> BDC\n/Span <</MCID 42>> BDC\n'
}

fn test_content_empty_strings_and_reset_reuse() {
	mut c := new_content()
	assert c.buf.bytestr() == ''
	c.c_tj('')
	c.c_tj_cid('')
	assert c.buf.bytestr() == '() Tj\n<> Tj\n'

	// Reset by clearing buf (pub mut) and reuse the same builder; a
	// fresh builder is independent.
	for _ in 0 .. 3 {
		c.buf.clear()
		c.c_bt()
		c.c_et()
		assert c.buf.bytestr() == 'BT\nET\n'
	}
	mut other := new_content()
	other.c_bt()
	assert other.buf.bytestr() == 'BT\n'
	assert c.buf.bytestr() == 'BT\nET\n'

	// Empty names must not panic; they emit the bare operator form.
	c.buf.clear()
	c.c_tf('', 0.0)
	c.c_do('')
	c.c_bmc('')
	assert c.buf.bytestr() == '/ 0 Tf\n/ Do\n/ BMC\n'
}

fn test_content_num_formatting_matches_fmt_num() {
	// Direct-append number emission must byte-match fmt_num (write.v),
	// including saturation, NaN, -0 and trailing-zero trimming.
	mut c := new_content()
	c.c_re(1e18, -0.0, 3.3333, 0.05)
	c.c_w(math.inf(1))
	c.c_w(math.inf(-1))
	c.c_w(math.nan())
	c.c_td(-12.30, 100.0)
	c.c_bdc('P', 1234567890123)
	assert c.buf.bytestr() == '90000000000000000 0 3.33 0.05 re\n90000000000000000 w\n-90000000000000000 w\n0 w\n-12.3 100 Td\n/P <</MCID 1234567890123>> BDC\n'
	for v in [0.0, 0.5, 595.28, -0.0, 1e308, 0.01, 0.10, 10.10, 999.99] {
		mut one := new_content()
		one.c_g(v)
		assert one.buf.bytestr() == '${fmt_num(v)} g\n', fmt_num(v)
	}
}

fn test_content_tj_matches_pdf_string() {
	// Direct-append Tj must byte-match pdf_string + ' Tj' for escapes,
	// control chars, non-ASCII and invalid UTF-8 (no panics).
	for s in ['a(b)\\c', 'tab\tnewline\ncr\r', 'héllo 😀', 'plain'] {
		mut c := new_content()
		c.c_tj(s)
		assert c.buf.bytestr() == pdf_string(s) + ' Tj\n', s
	}
	mut ctrl := new_content()
	ctrl.c_tj([u8(0), u8(1), u8(31), u8(127)].bytestr())
	assert ctrl.buf.bytestr() == pdf_string([u8(0), u8(1), u8(31), u8(127)].bytestr()) + ' Tj\n'
	mut invalid := new_content()
	invalid.c_tj([u8(0xFF), u8(0x41), u8(0xC3), u8(0xA1)].bytestr())
	assert invalid.buf.bytestr() == pdf_string([u8(0xFF), u8(0x41), u8(0xC3), u8(0xA1)].bytestr()) + ' Tj\n'
}

fn test_content_tj_cid_invalid_utf8_no_panic() {
	// Documented behaviour: invalid UTF-8 bytes decode (via runes())
	// as U+FFFD and encode as "FFFD" each; valid runes between them
	// are unaffected. This must never panic.
	invalid := [u8(0xFF), u8(0x41), u8(0xC3)].bytestr()
	mut c := new_content()
	c.c_tj_cid(invalid)
	assert c.buf.bytestr() == '<FFFD0041FFFD> Tj\n'

	// Overlong encoding: each stray byte becomes U+FFFD.
	overlong := [u8(0xC1), u8(0xA1)].bytestr()
	mut c2 := new_content()
	c2.c_tj_cid(overlong)
	assert c2.buf.bytestr() == '<FFFDFFFD> Tj\n'
}
