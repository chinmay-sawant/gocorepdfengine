module main

fn color_test_be32(p []u8, at int) u32 {
	mut v := u32(0)
	for i in 0 .. 4 {
		idx := at + i
		mut b := u8(0)
		if idx >= 0 && idx < p.len {
			b = p[idx]
		}
		v = (v << 8) | u32(b)
	}
	return v
}

fn color_test_expect_hex_error(s string) {
	if c := parse_hex(s) {
		panic('parse_hex accepted invalid input ${s}: ${c.r} ${c.g} ${c.b}')
	}
}

fn test_color_parse_hex_six_digit() {
	c := parse_hex('#21618C')!
	assert c.r == 33.0 / 255.0
	assert c.g == 97.0 / 255.0
	assert c.b == 140.0 / 255.0
	bare := parse_hex('21618C')!
	assert bare.r == c.r
	assert bare.g == c.g
	assert bare.b == c.b
	upper := parse_hex('#ABCDEF')!
	assert upper.r == 171.0 / 255.0
	assert upper.g == 205.0 / 255.0
	assert upper.b == 239.0 / 255.0
	lower := parse_hex('abcdef')!
	assert lower.r == upper.r
	assert lower.g == upper.g
	assert lower.b == upper.b
	black := parse_hex('#000000')!
	assert black.r == 0.0
	assert black.g == 0.0
	assert black.b == 0.0
	white := parse_hex('#ffffff')!
	assert white.r == 1.0
	assert white.g == 1.0
	assert white.b == 1.0
	assert rgb_black().r == 0.0 && rgb_black().g == 0.0 && rgb_black().b == 0.0
	assert rgb_white().r == 1.0 && rgb_white().g == 1.0 && rgb_white().b == 1.0
}

fn test_color_parse_hex_three_digit() {
	short := parse_hex('#abc')!
	assert short.r == 170.0 / 255.0
	assert short.g == 187.0 / 255.0
	assert short.b == 204.0 / 255.0
	bare := parse_hex('abc')!
	assert bare.r == short.r
	assert bare.g == short.g
	assert bare.b == short.b
	upper := parse_hex('ABC')!
	assert upper.r == short.r
	assert upper.g == short.g
	assert upper.b == short.b
	mixed := parse_hex('#AbC')!
	assert mixed.r == short.r
	assert mixed.g == short.g
	assert mixed.b == short.b
	green := parse_hex('#0f0')!
	assert green.r == 0.0
	assert green.g == 1.0
	assert green.b == 0.0
}

fn test_color_parse_hex_whitespace_trim() {
	c := parse_hex('  #21618C\n')!
	assert c.r == 33.0 / 255.0
	assert c.g == 97.0 / 255.0
	assert c.b == 140.0 / 255.0
	short := parse_hex('\t #abc ')!
	assert short.r == 170.0 / 255.0
	assert short.g == 187.0 / 255.0
	assert short.b == 204.0 / 255.0
	// \v (11) and \f (12) are in trim_space's set (' ' and 9..13), as is \r.
	vtff := parse_hex('\x0b\x0c#abc\r')!
	assert vtff.r == short.r
	assert vtff.g == short.g
	assert vtff.b == short.b
}

fn test_color_parse_hex_invalid() {
	color_test_expect_hex_error('')
	color_test_expect_hex_error('   ')
	color_test_expect_hex_error('#')
	color_test_expect_hex_error('#1')
	color_test_expect_hex_error('#12')
	color_test_expect_hex_error('#1234')
	color_test_expect_hex_error('#12345')
	color_test_expect_hex_error('#1234567')
	color_test_expect_hex_error('nope')
	color_test_expect_hex_error('#gggggg')
	color_test_expect_hex_error('#12g456')
	color_test_expect_hex_error('#ggg')
	color_test_expect_hex_error('##123456')
	color_test_expect_hex_error('#12 456')
	color_test_expect_hex_error('# 123456')
	color_test_expect_hex_error('  #12 34')
	color_test_expect_hex_error('#ééé')
}

fn test_color_must_hex_fallback() {
	bad := must_hex('nope')
	assert bad.r == 0.0
	assert bad.g == 0.0
	assert bad.b == 0.0
	for s in ['', '   ', '#', '#12', '#12345', '#gggggg', '##abc'] {
		c := must_hex(s)
		assert c.r == 0.0
		assert c.g == 0.0
		assert c.b == 0.0
	}
	good := must_hex('#21618C')
	assert good.r == 33.0 / 255.0
	assert good.g == 97.0 / 255.0
	assert good.b == 140.0 / 255.0
	short := must_hex(' #abc ')
	assert short.r == 170.0 / 255.0
	assert short.g == 187.0 / 255.0
	assert short.b == 204.0 / 255.0
}

fn test_color_srgb_profile() {
	p := srgb_profile()
	assert p.len == 436
	assert color_test_be32(p, 0) == 436
	assert p[4] == 97
	assert p[36] == 97
	assert p[37] == 99
	assert p[38] == 115
	assert p[39] == 112
	assert p[12] == 109
	assert color_test_be32(p, 128) == 9
	assert color_test_be32(p, 136) == 240
	assert color_test_be32(p, 140) == 36
	assert color_test_be32(p, 148) == 276
	assert color_test_be32(p, 208) == 388
	assert color_test_be32(p, 212) == 14
	assert color_test_be32(p, 68) == 63189
	assert color_test_be32(p, 72) == 65536
	assert color_test_be32(p, 76) == 54060
}

fn test_color_gray_profile() {
	p := gray_profile()
	assert p.len == 284
	assert color_test_be32(p, 0) == 284
	assert p[36] == 97
	assert p[37] == 99
	assert p[38] == 115
	assert p[39] == 112
	assert p[16] == 71
	assert p[17] == 82
	assert color_test_be32(p, 128) == 4
	assert color_test_be32(p, 136) == 180
	assert color_test_be32(p, 140) == 35
	assert p[168] == 107
	assert color_test_be32(p, 172) == 268
	assert color_test_be32(p, 176) == 14
}

fn color_test_bytes_eq(a []u8, b []u8) bool {
	if a.len != b.len {
		return false
	}
	for i in 0 .. a.len {
		if a[i] != b[i] {
			return false
		}
	}
	return true
}

fn test_color_profile_cache_clone_isolation() {
	// Profiles are cached after the first build; each call must hand
	// back a clone so mutating a returned array cannot corrupt the
	// cached bytes (and repeated calls stay byte-identical).
	mut a := srgb_profile()
	assert a.len == 436
	assert color_test_bytes_eq(a, srgb_profile())
	a[12] = 0
	assert srgb_profile()[12] == 109
	assert color_test_bytes_eq(srgb_profile(), build_srgb_profile())
	mut g := gray_profile()
	assert g.len == 284
	assert color_test_bytes_eq(g, gray_profile())
	g[16] = 0
	assert gray_profile()[16] == 71
	assert color_test_bytes_eq(gray_profile(), build_gray_profile())
}

fn test_color_srgb_and_gray_objects() {
	mut d := new_doc(mode_pdfa4)
	sid := add_srgb_obj(mut d)
	assert sid == 1
	assert d.objects.len == 1
	assert d.objects[0].compress == true
	assert d.objects[0].is_stream == true
	assert d.objects[0].stream.len == 436
	assert d.objects[0].stream[36] == 97
	assert d.objects[0].stream[37] == 99
	assert d.objects[0].stream[38] == 115
	assert d.objects[0].stream[39] == 112
	assert d.objects[0].dict == '/N 3 /Alternate /DeviceRGB'
	assert d.objects[0].dict.contains('/N 3')
	assert d.objects[0].dict.contains('/Alternate /DeviceRGB')
	gid := add_gray_obj(mut d)
	assert gid == 2
	assert d.objects.len == 2
	assert d.objects[1].compress == true
	assert d.objects[1].is_stream == true
	assert d.objects[1].stream.len == 284
	assert d.objects[1].dict == '/N 1 /Alternate /DeviceGray'
	assert d.objects[1].dict.contains('/N 1')
	assert d.objects[1].dict.contains('/Alternate /DeviceGray')
	pdf := build_pdf(d)!
	s := pdf.bytestr()
	assert s.contains('/N 3')
	assert s.contains('/Alternate /DeviceRGB')
	assert s.contains('/N 1')
	assert s.contains('/Alternate /DeviceGray')
	assert s.contains('/Filter /FlateDecode')
}

fn test_color_output_intent_and_colorspace_strings() {
	mut d := new_doc(mode_pdfa4)
	oi := add_output_intent_obj(mut d, 9)
	assert oi == 1
	assert d.objects.len == 1
	dict := d.objects[0].dict
	assert dict == '/Type /OutputIntent /S /GTS_PDFA1 /OutputConditionIdentifier (sRGB IEC61966-2.1) /RegistryName (http://www.color.org) /Info (sRGB IEC61966-2.1) /DestOutputProfile 9 0 R'
	assert dict.contains('/Type /OutputIntent')
	assert dict.contains('/S /GTS_PDFA1')
	assert dict.contains('/OutputConditionIdentifier (sRGB IEC61966-2.1)')
	assert dict.contains('/RegistryName (http://www.color.org)')
	assert dict.contains('/Info (sRGB IEC61966-2.1)')
	assert dict.contains('/DestOutputProfile 9 0 R')
	assert output_intents_entry(oi) == '/OutputIntents [1 0 R] '
	assert output_intents_entry(42) == '/OutputIntents [42 0 R] '
	assert page_colorspace_extra(3, 4) == '/ColorSpace << /DefaultRGB [/ICCBased 3 0 R] /DefaultGray [/ICCBased 4 0 R] >>'
	assert page_colorspace_extra(0, 0) == '/ColorSpace << /DefaultRGB [/ICCBased 0 0 R] /DefaultGray [/ICCBased 0 0 R] >>'
}
