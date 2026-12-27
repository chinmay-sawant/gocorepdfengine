module main

// meta_checksum is a rolling *31 hash over the packet bytes, pinned
// to values captured from the pre-refactor xmp_bytes output so the
// single-pass escaping refactor stays byte-identical beyond length.
fn meta_checksum(bs []u8) u64 {
	mut acc := u64(0)
	for b in bs {
		acc = acc * 31 + u64(b)
	}
	return acc
}

fn meta_bytes_contain(hay []u8, needle string) bool {
	n := needle.bytes()
	if n.len == 0 {
		return true
	}
	if n.len > hay.len {
		return false
	}
	for i in 0 .. hay.len - n.len + 1 {
		mut matched := true
		for j in 0 .. n.len {
			if hay[i + j] != n[j] {
				matched = false
				break
			}
		}
		if matched {
			return true
		}
	}
	return false
}

fn meta_sample_cfg(pdfa bool, pdfua bool) XmpCfg {
	return XmpCfg{
		title:       'A & B'
		author:      'Jane Doe'
		subject:     'Quarterly'
		keywords:    'alpha, beta'
		creator:     'Creator & Co'
		producer:    'Producer > X'
		pdfa:        pdfa
		pdfua:       pdfua
		date:        '2026-01-02T03:04:05Z'
		document_id: '11111111-2222-4333-8444-555555555555'
		instance_id: 'aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee'
	}
}

fn test_meta_pdfa_only() {
	bs := xmp_bytes(meta_sample_cfg(true, false))
	assert bs.len == 3572
	assert meta_checksum(bs) == 10951365825291461585
	assert bs[0] == u8(0xEF)
	assert bs[1] == u8(0xBB)
	assert bs[2] == u8(0xBF)
	assert meta_bytes_contain(bs, 'id="W5M0MpCehiHzreSzNTczkc9d"')
	assert meta_bytes_contain(bs, '<pdfaid:part>4</pdfaid:part>')
	assert meta_bytes_contain(bs, '<pdfaid:rev>2020</pdfaid:rev>')
	assert !meta_bytes_contain(bs, 'pdfuaid:part')
	assert !meta_bytes_contain(bs, 'pdfaExtension:schemas')
	assert !meta_bytes_contain(bs, 'xmlns:pdfuaid')
}

fn test_meta_pdfua_only() {
	bs := xmp_bytes(meta_sample_cfg(false, true))
	assert bs.len == 4881
	assert meta_bytes_contain(bs, '<pdfuaid:part>2</pdfuaid:part>')
	assert meta_bytes_contain(bs, '<pdfuaid:rev>2024</pdfuaid:rev>')
	assert meta_bytes_contain(bs, '<pdfaExtension:schemas>')
	assert meta_bytes_contain(bs, '<pdfaExtension:name>part</pdfaExtension:name>')
	assert !meta_bytes_contain(bs, '<pdfaid:part>')
	assert !meta_bytes_contain(bs, 'xmlns:pdfaid')
}

fn test_meta_both_flags() {
	bs := xmp_bytes(meta_sample_cfg(true, true))
	assert bs.len == 5005
	assert meta_checksum(bs) == 4729348067913119208
	assert meta_bytes_contain(bs, '<pdfaid:part>4</pdfaid:part>')
	assert meta_bytes_contain(bs, '<pdfuaid:part>2</pdfuaid:part>')
}

fn test_meta_neither_flag() {
	bs := xmp_bytes(meta_sample_cfg(false, false))
	assert bs.len == 3448
	assert !meta_bytes_contain(bs, '<pdfaid:part>')
	assert !meta_bytes_contain(bs, '<pdfuaid:part>')
	assert !meta_bytes_contain(bs, 'pdfaExtension:schemas')
	assert !meta_bytes_contain(bs, 'xmlns:pdfaid')
	assert !meta_bytes_contain(bs, 'xmlns:pdfuaid')
}

fn test_meta_escapes_and_ids() {
	bs := xmp_bytes(meta_sample_cfg(true, true))
	assert meta_bytes_contain(bs, '<xmp:CreateDate>2026-01-02T03:04:05Z</xmp:CreateDate>')
	assert meta_bytes_contain(bs, '<xmp:MetadataDate>2026-01-02T03:04:05Z</xmp:MetadataDate>')
	assert meta_bytes_contain(bs, 'A &amp; B')
	assert meta_bytes_contain(bs, 'Creator &amp; Co')
	assert meta_bytes_contain(bs, 'Producer &gt; X')
	assert meta_bytes_contain(bs, '<xmpMM:DocumentID>uuid:11111111-2222-4333-8444-555555555555</xmpMM:DocumentID>')
	assert meta_bytes_contain(bs, '<xmpMM:InstanceID>uuid:aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee</xmpMM:InstanceID>')
	assert meta_bytes_contain(bs, '<?xpacket end="w"?>')
}

fn test_meta_uuid_prefix_and_escape() {
	// Unprefixed ids gain 'uuid:' and are escaped; already-prefixed
	// ids are escaped in place without a second prefix.
	cfg := XmpCfg{
		title:       'T'
		author:      'A'
		subject:     'S'
		keywords:    'K'
		creator:     'C'
		producer:    'P'
		pdfa:        false
		pdfua:       false
		date:        '2026-01-02T03:04:05Z'
		document_id: 'a&<b'
		instance_id: 'uuid:x>y'
	}
	bs := xmp_bytes(cfg)
	assert meta_bytes_contain(bs, '<xmpMM:DocumentID>uuid:a&amp;&lt;b</xmpMM:DocumentID>')
	assert meta_bytes_contain(bs, '<xmpMM:InstanceID>uuid:x&gt;y</xmpMM:InstanceID>')
}

fn test_meta_escapes_all_chars() {
	cfg := XmpCfg{
		title:       '<a> & "b" \'c\''
		author:      'Jane Doe'
		subject:     'Quarterly'
		keywords:    'alpha, beta'
		creator:     'Creator & Co'
		producer:    'Producer > X'
		pdfa:        false
		pdfua:       false
		date:        '2026-01-02T03:04:05Z'
		document_id: '11111111-2222-4333-8444-555555555555'
		instance_id: 'aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee'
	}
	bs := xmp_bytes(cfg)
	assert meta_bytes_contain(bs, '&lt;a&gt; &amp; &quot;b&quot; &apos;c&apos;')
}

fn test_meta_empty_optionals() {
	cfg := XmpCfg{
		title:       ''
		author:      ''
		subject:     ''
		keywords:    ''
		creator:     'gocorepdfengine'
		producer:    'gocorepdfengine'
		pdfa:        false
		pdfua:       false
		date:        '2026-01-02T03:04:05Z'
		document_id: 'uuid:11111111-2222-4333-8444-555555555555'
		instance_id: 'uuid:aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee'
	}
	bs := xmp_bytes(cfg)
	assert !meta_bytes_contain(bs, '<dc:title>')
	assert !meta_bytes_contain(bs, '<dc:creator>')
	assert !meta_bytes_contain(bs, '<dc:description>')
	assert !meta_bytes_contain(bs, '<pdf:Keywords>')
	assert !meta_bytes_contain(bs, '<pdfaid:part>')
	assert meta_bytes_contain(bs, '<xmpMM:DocumentID>uuid:11111111-2222-4333-8444-555555555555</xmpMM:DocumentID>')
}

fn test_meta_empty_cfg_no_panic() {
	bs := xmp_bytes(XmpCfg{})
	assert bs.len > 0
	assert bs[0] == u8(0xEF)
	assert meta_bytes_contain(bs, '<xmpMM:DocumentID></xmpMM:DocumentID>')
	assert meta_bytes_contain(bs, '<xmpMM:InstanceID></xmpMM:InstanceID>')
}

fn test_meta_add_xmp_obj() {
	mut d := new_doc(mode_pdfa4)
	id := add_xmp_obj(mut d, meta_sample_cfg(true, false))
	assert id == 1
	assert d.objects.len == 1
	assert d.objects[0].dict.contains('/Type /Metadata')
	assert d.objects[0].dict.contains('/Subtype /XML')
	assert d.objects[0].compress == false
	assert d.objects[0].stream.len > 2500
}

fn test_meta_uuid_from_seed() {
	u := uuid_from(42)
	assert u.len == 36
	assert u == uuid_from(42)
	assert u != uuid_from(43)
	assert u[8] == `-`
	assert u[13] == `-`
	assert u[14] == `4`
	assert u[18] == `-`
	v := u[19]
	assert v == `8` || v == `9` || v == `a` || v == `b`
	assert u == 'bdd73226-2feb-4e95-a8ef-e333b266f103'
}

fn test_meta_now_iso8601_shape() {
	s := now_iso8601()
	assert s.len == 20
	assert s.ends_with('Z')
	assert s[4] == `-`
	assert s[7] == `-`
	assert s[10] == `T`
	assert s[13] == `:`
	assert s[16] == `:`
}
