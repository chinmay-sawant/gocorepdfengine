module main

import compress.zlib

fn img_push_chunk(mut b []u8, typ string, payload []u8) {
	n := payload.len
	b << u8((n >> 24) & 0xFF)
	b << u8((n >> 16) & 0xFF)
	b << u8((n >> 8) & 0xFF)
	b << u8(n & 0xFF)
	for c in typ.bytes() {
		b << c
	}
	for x in payload {
		b << x
	}
	// CRC written as zero: the parser ignores CRC values.
	b << u8(0)
	b << u8(0)
	b << u8(0)
	b << u8(0)
}

fn img_make_chunk(typ string, payload []u8) []u8 {
	mut b := []u8{}
	img_push_chunk(mut b, typ, payload)
	return b
}

fn img_concat2(a []u8, b []u8) []u8 {
	mut out := []u8{}
	for x in a {
		out << x
	}
	for x in b {
		out << x
	}
	return out
}

// Full-parameter PNG builder. Layout: sig(8) IHDR chunk(25) IDAT... IEND(12).
fn img_build_png(w int, h int, bitdepth u8, colortype u8, compression u8, filter_method u8, interlace u8, idat_payload []u8, split_idat bool) []u8 {
	mut b := [u8(137), u8(80), u8(78), u8(71), u8(13), u8(10), u8(26), u8(10)]
	mut ihdr := []u8{}
	ihdr << u8((w >> 24) & 0xFF)
	ihdr << u8((w >> 16) & 0xFF)
	ihdr << u8((w >> 8) & 0xFF)
	ihdr << u8(w & 0xFF)
	ihdr << u8((h >> 24) & 0xFF)
	ihdr << u8((h >> 16) & 0xFF)
	ihdr << u8((h >> 8) & 0xFF)
	ihdr << u8(h & 0xFF)
	ihdr << bitdepth
	ihdr << colortype
	ihdr << compression
	ihdr << filter_method
	ihdr << interlace
	img_push_chunk(mut b, 'IHDR', ihdr)
	if split_idat {
		half := idat_payload.len / 2
		mut first := []u8{}
		for x in idat_payload[0..half] {
			first << x
		}
		mut second := []u8{}
		for x in idat_payload[half..idat_payload.len] {
			second << x
		}
		img_push_chunk(mut b, 'IDAT', first)
		img_push_chunk(mut b, 'IDAT', second)
	} else {
		img_push_chunk(mut b, 'IDAT', idat_payload)
	}
	img_push_chunk(mut b, 'IEND', []u8{})
	return b
}

fn img_make_png(w int, h int, colortype u8, raw []u8) []u8 {
	comp := zlib.compress(raw) or { panic(err.msg()) }
	return img_build_png(w, h, 8, colortype, 0, 0, 0, comp, false)
}

fn img_make_png_split(w int, h int, colortype u8, raw []u8) []u8 {
	comp := zlib.compress(raw) or { panic(err.msg()) }
	return img_build_png(w, h, 8, colortype, 0, 0, 0, comp, true)
}

fn img_jpeg_sof0() []u8 {
	return [u8(255), u8(216), u8(255), u8(192), u8(0), u8(17), u8(8), u8(0), u8(16), u8(0), u8(32),
		u8(3), u8(1), u8(17), u8(0), u8(2), u8(17), u8(1), u8(3), u8(17), u8(1), u8(255), u8(217)]
}

fn img_must_jpeg(data []u8) PdfImage {
	img := image_from_jpeg(data) or { panic(err.msg()) }
	return img
}

fn img_must_png(data []u8) PdfImage {
	img := image_from_png(data) or { panic(err.msg()) }
	return img
}

fn img_expect_jpeg_err(data []u8) {
	if _ := image_from_jpeg(data) {
		panic('jpeg: expected error but parsed ok')
	}
}

fn img_expect_png_err(data []u8) {
	if _ := image_from_png(data) {
		panic('png: expected error but parsed ok')
	}
}

// state is a one-element array holding the LCG state (V only allows
// `mut` parameters for arrays/structs/etc., not scalars).
fn img_rng_next(mut state []u64) u64 {
	if state.len == 0 {
		return 0
	}
	state[0] = (state[0] * 1664525 + 1013904223) % 4294967296
	return state[0] >> 8
}

fn img_jpeg_ok(data []u8) bool {
	mut ok := false
	if _ := image_from_jpeg(data) {
		ok = true
	}
	return ok
}

fn img_png_ok(data []u8) bool {
	mut ok := false
	if _ := image_from_png(data) {
		ok = true
	}
	return ok
}

fn test_image_jpeg_sof_markers() {
	mut jpg := img_jpeg_sof0()
	img := img_must_jpeg(jpg)
	assert img.w == 32
	assert img.h == 16
	assert img.bpc == 8
	assert img.colorspace == '/DeviceRGB'
	assert img.filter == '/DCTDecode'
	assert img.data.len == 23
	assert img.data == jpg
	// Returned data is a copy: mutating the caller's slice must not leak in.
	jpg[0] = 0
	assert img.data[0] == 255

	// SOF2 (194), 1 component -> gray.
	gray := img_must_jpeg([u8(255), u8(216), u8(255), u8(194), u8(0), u8(11), u8(8), u8(0), u8(5),
		u8(0), u8(7), u8(1), u8(1), u8(17), u8(0), u8(255), u8(217)])
	assert gray.w == 7
	assert gray.h == 5
	assert gray.colorspace == '/DeviceGray'
	assert gray.bpc == 8

	// SOF1 (193), 4 components -> CMYK.
	cmyk := img_must_jpeg([u8(255), u8(216), u8(255), u8(193), u8(0), u8(20), u8(8), u8(0), u8(9),
		u8(0), u8(11), u8(4), u8(1), u8(17), u8(0), u8(2), u8(17), u8(1), u8(3), u8(17), u8(1),
		u8(4), u8(17), u8(1), u8(255), u8(217)])
	assert cmyk.w == 11
	assert cmyk.h == 9
	assert cmyk.colorspace == '/DeviceCMYK'

	// Non-8 precision is accepted (Blood rule) and reported as bpc.
	mut p12 := img_jpeg_sof0()
	p12[6] = 12
	assert img_must_jpeg(p12).bpc == 12

	// APP0 segment before SOF is skipped by its length.
	app := img_must_jpeg([u8(255), u8(216), u8(255), u8(224), u8(0), u8(16), u8(74), u8(70), u8(73),
		u8(70), u8(0), u8(1), u8(1), u8(0), u8(0), u8(1), u8(0), u8(1), u8(0), u8(0), u8(255),
		u8(192), u8(0), u8(17), u8(8), u8(0), u8(16), u8(0), u8(32), u8(3), u8(1), u8(17), u8(0),
		u8(2), u8(17), u8(1), u8(3), u8(17), u8(1), u8(255), u8(217)])
	assert app.w == 32 && app.h == 16 && app.colorspace == '/DeviceRGB'

	// Standalone RST0, stuffed FF00, and stray non-FF bytes before SOF.
	misc := img_must_jpeg([u8(255), u8(216), u8(255), u8(208), u8(255), u8(0), u8(18), u8(52),
		u8(255), u8(192), u8(0), u8(17), u8(8), u8(0), u8(16), u8(0), u8(32), u8(3), u8(1), u8(17),
		u8(0), u8(2), u8(17), u8(1), u8(3), u8(17), u8(1), u8(255), u8(217)])
	assert misc.w == 32 && misc.h == 16
}

fn test_image_jpeg_errors() {
	img_expect_jpeg_err([]u8{})
	img_expect_jpeg_err([u8(255)])
	img_expect_jpeg_err([u8(255), u8(216)])
	img_expect_jpeg_err([u8(0), u8(0)])
	img_expect_jpeg_err([u8(0xFF), u8(0xD8), u8(0xFF)]) // marker byte missing
	img_expect_jpeg_err([u8(255), u8(216), u8(255), u8(217)]) // EOI before SOF
	// SOS before SOF.
	img_expect_jpeg_err([u8(255), u8(216), u8(255), u8(218), u8(0), u8(8), u8(1), u8(1), u8(0),
		u8(0), u8(63), u8(0), u8(255), u8(217)])

	base := img_jpeg_sof0()
	// Zero precision / height / width in SOF (indices 6, 7-8, 9-10).
	mut bad := base.clone()
	bad[6] = 0
	img_expect_jpeg_err(bad)
	bad = base.clone()
	bad[7] = 0
	bad[8] = 0
	img_expect_jpeg_err(bad)
	bad = base.clone()
	bad[9] = 0
	bad[10] = 0
	img_expect_jpeg_err(bad)
	// Unsupported component counts (index 11): 0, 2, 5.
	for comps in [u8(0), u8(2), u8(5)] {
		bad = base.clone()
		bad[11] = comps
		img_expect_jpeg_err(bad)
	}
	// Missing EOI after a valid SOF.
	img_expect_jpeg_err(base[0..22])
	img_expect_jpeg_err(base[0..21])
	// Segment length < 2, truncated segment length, segment past EOF.
	img_expect_jpeg_err([u8(255), u8(216), u8(255), u8(224), u8(0), u8(1), u8(255), u8(192), u8(0),
		u8(17), u8(8), u8(0), u8(16), u8(0), u8(32), u8(3), u8(1), u8(17), u8(0), u8(2), u8(17),
		u8(1), u8(3), u8(17), u8(1), u8(255), u8(217)])
	img_expect_jpeg_err([u8(255), u8(216), u8(255), u8(224), u8(0)])
	img_expect_jpeg_err([u8(255), u8(216), u8(255), u8(224), u8(0), u8(16), u8(1), u8(2), u8(3)])
	// APP0 length mutated to skip over the SOF marker entirely.
	img_expect_jpeg_err([u8(255), u8(216), u8(255), u8(224), u8(255), u8(255), u8(74), u8(70),
		u8(73), u8(70), u8(0), u8(1), u8(1), u8(0), u8(0), u8(1), u8(0), u8(1), u8(0), u8(0), u8(255),
		u8(192), u8(0), u8(17), u8(8), u8(0), u8(16), u8(0), u8(32), u8(3), u8(1), u8(17), u8(0),
		u8(2), u8(17), u8(1), u8(3), u8(17), u8(1), u8(255), u8(217)])
}

fn test_image_jpeg_truncations() {
	jpg := img_jpeg_sof0()
	for cut in 0 .. jpg.len {
		img_expect_jpeg_err(jpg[0..cut])
	}
	assert img_must_jpeg(jpg).w == 32
}

fn test_image_png_gray_rgb_rgba() {
	// RGB, filter 0 (None).
	raw_rgb := [u8(0), u8(255), u8(0), u8(0), u8(0), u8(255), u8(0), u8(0), u8(0), u8(0), u8(255),
		u8(255), u8(255), u8(255)]
	img := img_must_png(img_make_png(2, 2, 2, raw_rgb))
	assert img.w == 2 && img.h == 2 && img.bpc == 8
	assert img.colorspace == '/DeviceRGB'
	assert img.filter == '/FlateDecode'
	assert img.data == [u8(255), u8(0), u8(0), u8(0), u8(255), u8(0), u8(0), u8(0), u8(255), u8(255),
		u8(255), u8(255)]

	// Gray, filter 0.
	img_g := img_must_png(img_make_png(2, 1, 0, [u8(0), u8(100), u8(200)]))
	assert img_g.colorspace == '/DeviceGray'
	assert img_g.data == [u8(100), u8(200)]

	// Gray, filter 1 (Sub, bpp=1).
	img_gs := img_must_png(img_make_png(3, 1, 0, [u8(1), u8(10), u8(10), u8(10)]))
	assert img_gs.data == [u8(10), u8(20), u8(30)]

	// RGBA: alpha stripped.
	img_a := img_must_png(img_make_png(2, 1, 6, [u8(0), u8(9), u8(8), u8(7), u8(255), u8(6), u8(5),
		u8(4), u8(128)]))
	assert img_a.colorspace == '/DeviceRGB'
	assert img_a.data == [u8(9), u8(8), u8(7), u8(6), u8(5), u8(4)]

	// RGBA filter 1 (Sub, bpp=4 for the left predictor), then strip.
	img_as := img_must_png(img_make_png(2, 1, 6, [u8(1), u8(10), u8(20), u8(30), u8(40), u8(40),
		u8(40), u8(40), u8(40)]))
	assert img_as.data == [u8(10), u8(20), u8(30), u8(50), u8(60), u8(70)]

	// Multi-IDAT: the zlib stream split across two chunks.
	img_m := img_must_png(img_make_png_split(2, 1, 2, [u8(0), u8(255), u8(0), u8(0), u8(0), u8(255),
		u8(0)]))
	assert img_m.data == [u8(255), u8(0), u8(0), u8(0), u8(255), u8(0)]

	// Unknown ancillary chunk between IHDR and IDAT is skipped.
	valid := img_make_png(1, 1, 2, [u8(0), u8(255), u8(0), u8(0)])
	with_anc := img_concat2(img_concat2(valid[0..33], img_make_chunk('gAMA', [u8(0), u8(0), u8(0),
		u8(1)])), valid[33..valid.len])
	assert img_must_png(with_anc).data == [u8(255), u8(0), u8(0)]

	// CRC values are ignored (Blood limitation): corrupting CRC bytes
	// of IHDR (29..32) and IEND (last 4) still parses.
	mut bad_crc := valid.clone()
	for k in 29 .. 33 {
		bad_crc[k] = u8(0xFF)
	}
	for k in (bad_crc.len - 4) .. bad_crc.len {
		bad_crc[k] = u8(0xFF)
	}
	assert img_must_png(bad_crc).data == [u8(255), u8(0), u8(0)]
}

fn test_image_png_all_filters() {
	// One row per filter type 0..4. Desired rows:
	//   [10,20,30,40,50,60] [11,22,33,44,55,66] [20,30,40,50,60,70]
	//   [25,35,45,55,65,75] [30,40,50,60,70,80]
	raw := [u8(0), u8(10), u8(20), u8(30), u8(40), u8(50), u8(60), u8(1), u8(11), u8(22), u8(33),
		u8(33), u8(33), u8(33), u8(2), u8(9), u8(8), u8(7), u8(6), u8(5), u8(4), u8(3), u8(15),
		u8(20), u8(25), u8(18), u8(18), u8(18), u8(4), u8(5), u8(5), u8(5), u8(5), u8(5), u8(5)]
	img := img_must_png(img_make_png(2, 5, 2, raw))
	assert img.w == 2 && img.h == 5
	assert img.data == [u8(10), u8(20), u8(30), u8(40), u8(50), u8(60), u8(11), u8(22), u8(33),
		u8(44), u8(55), u8(66), u8(20), u8(30), u8(40), u8(50), u8(60), u8(70), u8(25), u8(35),
		u8(45), u8(55), u8(65), u8(75), u8(30), u8(40), u8(50), u8(60), u8(70), u8(80)]

	// Blood's filter 1..4 vector (cross-check Paeth tie-breaking).
	raw_b := [u8(1), u8(10), u8(20), u8(30), u8(30), u8(30), u8(30), u8(2), u8(1), u8(2), u8(3),
		u8(4), u8(5), u8(6), u8(3), u8(15), u8(19), u8(24), u8(18), u8(18), u8(17), u8(4), u8(5),
		u8(5), u8(5), u8(5), u8(5), u8(5)]
	img_b := img_must_png(img_make_png(2, 4, 2, raw_b))
	assert img_b.data == [u8(10), u8(20), u8(30), u8(40), u8(50), u8(60), u8(11), u8(22), u8(33),
		u8(44), u8(55), u8(66), u8(20), u8(30), u8(40), u8(50), u8(60), u8(70), u8(25), u8(35),
		u8(45), u8(55), u8(65), u8(75)]
}

fn test_image_png_unsupported_and_corrupt() {
	valid := img_make_png(2, 2, 2, [u8(0), u8(255), u8(0), u8(0), u8(0), u8(255), u8(0), u8(0),
		u8(0), u8(0), u8(255), u8(255), u8(255), u8(255)])
	comp := zlib.compress([u8(0), u8(255), u8(0), u8(0)]) or { panic(err.msg()) }

	img_expect_png_err([]u8{})
	img_expect_png_err([u8(1), u8(2), u8(3)])
	img_expect_png_err([u8(137), u8(80), u8(78), u8(71), u8(13), u8(10), u8(26), u8(10)]) // signature only

	// Every signature byte flipped.
	for k in 0 .. 8 {
		mut bad := valid.clone()
		bad[k] = bad[k] ^ u8(0xFF)
		img_expect_png_err(bad)
	}

	// Unsupported color types: palette(3), gray+alpha(4), 1, 5.
	for ct in [u8(3), u8(4), u8(1), u8(5), u8(255)] {
		img_expect_png_err(img_make_png(1, 1, ct, [u8(0), u8(7)]))
	}
	// Unsupported bit depths: 1, 2, 4, 16.
	for bd in [u8(1), u8(2), u8(4), u8(16)] {
		img_expect_png_err(img_build_png(1, 1, bd, 2, 0, 0, 0, comp, false))
	}
	// Interlaced, nonzero compression method, nonzero filter method.
	img_expect_png_err(img_build_png(1, 1, 8, 2, 0, 0, 1, comp, false))
	img_expect_png_err(img_build_png(1, 1, 8, 2, 1, 0, 0, comp, false))
	img_expect_png_err(img_build_png(1, 1, 8, 2, 0, 1, 0, comp, false))

	// Zero and over-limit dimensions.
	img_expect_png_err(img_make_png(0, 1, 2, [u8(0), u8(1), u8(2), u8(3)]))
	img_expect_png_err(img_make_png(1, 0, 2, [u8(0), u8(1), u8(2), u8(3)]))
	img_expect_png_err(img_build_png(16777217, 1, 8, 2, 0, 0, 0, comp, false))
	img_expect_png_err(img_build_png(1, 16777217, 8, 2, 0, 0, 0, comp, false))
	// Huge (but in-limit) dimensions: expected size exceeds the
	// 512MiB cap and must error before any large allocation.
	tiny := zlib.compress([u8(0), u8(1), u8(2), u8(3)]) or { panic(err.msg()) }
	img_expect_png_err(img_build_png(16777216, 16777216, 8, 2, 0, 0, 0, tiny, false))
	img_expect_png_err(img_build_png(16777216, 16777216, 8, 0, 0, 0, 0, tiny, false))

	// IHDR length mutated to 12 / 14 (length field at bytes 8..11).
	for badlen in [u8(12), u8(14)] {
		mut bad := valid.clone()
		bad[11] = badlen
		img_expect_png_err(bad)
	}
	// IDAT chunk length mutated to 0xFFFFFFFF (length field at 33..36).
	mut huge_len := valid.clone()
	huge_len[33] = u8(0xFF)
	huge_len[34] = u8(0xFF)
	huge_len[35] = u8(0xFF)
	huge_len[36] = u8(0xFF)
	img_expect_png_err(huge_len)

	// IDAT before IHDR.
	mut no_ihdr := [u8(137), u8(80), u8(78), u8(71), u8(13), u8(10), u8(26), u8(10)]
	for x in img_make_chunk('IDAT', comp) {
		no_ihdr << x
	}
	for x in img_make_chunk('IEND', []u8{}) {
		no_ihdr << x
	}
	img_expect_png_err(no_ihdr)

	// Missing IDAT: signature+IHDR chunk, then IEND chunk.
	idat_len := (int(valid[33]) << 24) | (int(valid[34]) << 16) | (int(valid[35]) << 8) | int(valid[36])
	no_idat := img_concat2(valid[0..33], valid[33 + 12 + idat_len..valid.len])
	img_expect_png_err(no_idat)

	// Corrupt (non-zlib) IDAT payload.
	img_expect_png_err(img_build_png(1, 1, 8, 2, 0, 0, 0, [u8(9), u8(9), u8(9), u8(9), u8(9), u8(9),
		u8(9), u8(9)], false))

	// Decompressed data too short / too long for the IHDR geometry.
	img_expect_png_err(img_make_png(2, 2, 2, [u8(0), u8(255), u8(0)]))
	img_expect_png_err(img_make_png(2, 2, 2, [u8(0), u8(255), u8(0), u8(0), u8(0), u8(255), u8(0),
		u8(0), u8(0), u8(0), u8(255), u8(255), u8(255), u8(255), u8(99)]))

	// Invalid per-row filter types 5 and 255.
	img_expect_png_err(img_make_png(1, 1, 2, [u8(5), u8(1), u8(2), u8(3)]))
	img_expect_png_err(img_make_png(1, 1, 2, [u8(255), u8(1), u8(2), u8(3)]))
}

fn test_image_png_truncations() {
	png := img_make_png(2, 2, 2, [u8(0), u8(255), u8(0), u8(0), u8(0), u8(255), u8(0), u8(0), u8(0),
		u8(0), u8(255), u8(255), u8(255), u8(255)])
	for cut in 0 .. png.len {
		img_expect_png_err(png[0..cut])
	}
	assert img_must_png(png).w == 2
}

fn test_image_dict_exact() {
	jpg := img_must_jpeg(img_jpeg_sof0())
	assert image_dict_inner(jpg, '/DeviceRGB') == '/Type /XObject /Subtype /Image /Width 32 /Height 16 /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode'
	assert image_dict_inner(jpg, '/DeviceCMYK') == '/Type /XObject /Subtype /Image /Width 32 /Height 16 /ColorSpace /DeviceCMYK /BitsPerComponent 8 /Filter /DCTDecode'

	png_img := img_must_png(img_make_png(1, 1, 2, [u8(0), u8(255), u8(0), u8(0)]))
	assert image_dict_inner(png_img, '/DeviceRGB') == '/Type /XObject /Subtype /Image /Width 1 /Height 1 /ColorSpace /DeviceRGB /BitsPerComponent 8'

	// Empty colorspace override falls back to the image's own.
	gray := img_must_png(img_make_png(2, 1, 0, [u8(0), u8(100), u8(200)]))
	assert image_dict_inner(gray, '') == '/Type /XObject /Subtype /Image /Width 2 /Height 1 /ColorSpace /DeviceGray /BitsPerComponent 8'

	// Hand-built images: FlateDecode omits /Filter, empty filter omits it too.
	manual_flate := PdfImage{
		w:          3
		h:          4
		colorspace: '/DeviceRGB'
		bpc:        8
		filter:     '/FlateDecode'
	}
	assert image_dict_inner(manual_flate, '') == '/Type /XObject /Subtype /Image /Width 3 /Height 4 /ColorSpace /DeviceRGB /BitsPerComponent 8'
	manual_none := PdfImage{
		w:          3
		h:          4
		colorspace: '/DeviceRGB'
		bpc:        8
	}
	assert image_dict_inner(manual_none, '') == '/Type /XObject /Subtype /Image /Width 3 /Height 4 /ColorSpace /DeviceRGB /BitsPerComponent 8'
}

fn test_image_add_and_draw() {
	mut d := new_doc(mode_pdf20)
	mut pimg := img_must_png(img_make_png(1, 1, 2, [u8(0), u8(255), u8(0), u8(0)]))
	id := add_image_obj(mut d, pimg, '/DeviceRGB')
	assert id == 1
	assert d.objects.len == 1
	assert d.objects[0].is_stream
	assert d.objects[0].compress
	assert d.objects[0].dict == '/Type /XObject /Subtype /Image /Width 1 /Height 1 /ColorSpace /DeviceRGB /BitsPerComponent 8'
	assert d.objects[0].stream == [u8(255), u8(0), u8(0)]
	// Stream bytes were copied into the doc.
	pimg.data[0] = 0
	assert d.objects[0].stream[0] == 255

	jpg_bytes := img_jpeg_sof0()
	mut jimg := img_must_jpeg(jpg_bytes)
	id2 := add_image_obj(mut d, jimg, '')
	assert id2 == 2
	assert d.objects.len == 2
	assert d.objects[1].is_stream
	assert d.objects[1].compress == false
	assert d.objects[1].dict == '/Type /XObject /Subtype /Image /Width 32 /Height 16 /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode'
	assert d.objects[1].stream == jpg_bytes
	// JPEG stream bytes were copied into the doc too (the single clone
	// in add_stream_obj, now that add_image_obj no longer clones first):
	// mutating the caller's image must not leak into the stored stream.
	jimg.data[0] = 0
	assert d.objects[1].stream[0] == 255

	// Assembled PDF carries both filter spellings.
	pdf := build_pdf(d) or { panic(err.msg()) }
	s := pdf.bytestr()
	assert s.contains('/Subtype /Image')
	assert s.contains('/Filter /DCTDecode')
	assert s.contains('/Filter /FlateDecode')

	assert image_name(3) == 'Im3'
	assert image_name(0) == 'Im0'
	assert image_name(12) == 'Im12'

	assert draw_image_ops('BT\n', 'Im1', 10.0, 20.0, 100.0, 50.0) == 'BT\nq\n100 0 0 50 10 20 cm\n/Im1 Do\nQ\n'
	assert draw_image_ops('', 'Im12', 10.5, 20.25, 100.5, 50.25) == 'q\n100.5 0 0 50.25 10.5 20.25 cm\n/Im12 Do\nQ\n'
	assert draw_image_ops('', 'Im1', -0.5, 0.5, 595.28, 3.3333) == 'q\n595.28 0 0 3.33 -0.5 0.5 cm\n/Im1 Do\nQ\n'
}

fn test_image_fuzz_no_panic() {
	mut state := [u64(0x12345678)]
	png_sig := [u8(137), u8(80), u8(78), u8(71), u8(13), u8(10), u8(26), u8(10)]
	// Pure random buffers, sometimes with a valid PNG/JPEG prefix so the
	// parsers get past the first check. Any outcome except a panic is a pass.
	for iter in 0 .. 300 {
		rand_len := int(img_rng_next(mut state) % 160)
		mut data := []u8{}
		for _ in 0 .. rand_len {
			data << u8(img_rng_next(mut state) & 0xFF)
		}
		if iter % 3 == 0 && rand_len >= 8 {
			for k in 0 .. 8 {
				data[k] = png_sig[k]
			}
		}
		if iter % 3 == 1 && rand_len >= 2 {
			data[0] = u8(0xFF)
			data[1] = u8(0xD8)
		}
		_ = img_png_ok(data)
		_ = img_jpeg_ok(data)
	}
	// Mutated copies of valid files.
	valid_png := img_make_png(2, 2, 2, [u8(0), u8(255), u8(0), u8(0), u8(0), u8(255), u8(0), u8(0),
		u8(0), u8(0), u8(255), u8(255), u8(255), u8(255)])
	valid_jpg := img_jpeg_sof0()
	for iter in 0 .. 300 {
		use_png := iter % 2 == 0
		base := if use_png { valid_png } else { valid_jpg }
		mut data := base.clone()
		flips := 1 + int(img_rng_next(mut state) % 3)
		for _ in 0 .. flips {
			at := int(img_rng_next(mut state) % u64(data.len))
			mask := u8(1 + (img_rng_next(mut state) % 255))
			data[at] = data[at] ^ mask
		}
		if use_png {
			_ = img_png_ok(data)
		} else {
			_ = img_jpeg_ok(data)
		}
	}
}
