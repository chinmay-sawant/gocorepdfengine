module main

import compress.zlib
import os

fn font_test_sample_face() FontFace {
	mut widths := map[u32]u64{}
	widths[u32(0)] = 500
	widths[u32(3)] = 278
	widths[u32(36)] = 667
	widths[u32(37)] = 722
	mut cmap := map[u32]u32{}
	cmap[u32(32)] = 3
	cmap[u32(65)] = 36
	cmap[u32(66)] = 37
	return FontFace{
		name:         'LiberationSans'
		units_per_em: 2048
		ascent:       1854
		descent:      -434
		bbox_xmin:    -514
		bbox_ymin:    -228
		bbox_xmax:    1886
		bbox_ymax:    1499
		italic_angle: 0
		cap_height:   1409
		stem_v:       80
		flags:        4
		num_glyphs:   38
		widths:       widths
		cmap:         cmap
		raw:          []u8{}
	}
}

fn font_test_try_parse(data []u8) bool {
	if _ := font_from_bytes('Nope', data) {
		return true
	}
	return false
}

fn font_test_all_dicts(d PdfDoc) string {
	mut all := ''
	for o in d.objects {
		all += o.dict
		all += '\n'
	}
	return all
}

fn font_test_parallel_lens(r FontRegistry) bool {
	n := r.faces.len
	return r.res_names.len == n && r.used.len == n && r.used_sets.len == n && r.compressed.len == n
		&& r.cidmaps.len == n
}

fn font_test_real_bytes() []u8 {
	path := liberation_path('Helvetica')
	return os.read_bytes(path) or { panic(err.msg()) }
}

fn test_font_width_gid_sample() {
	f := font_test_sample_face()
	assert gid_for(f, 65) == 36
	assert gid_for(f, 9999) == 0
	assert gid_for(f, 4294967296) == 0
	assert width1000(f, 65) == 667
	assert width1000(f, 66) == 722
	assert width1000(f, 32) == 278
	assert width1000(f, 9999) == 500
}

fn test_font_tounicode_bfchar() {
	f := font_test_sample_face()
	tu := tounicode_cmap(f, [u32(66), u32(32), u32(65), u32(65)])
	s := tu.bytestr()
	assert s.contains('beginbfchar')
	assert s.contains('<0041> <0041>')
	assert s.contains('<0020> <0020>')
	assert s.contains('<0042> <0042>')
	assert s.contains('endbfchar')
	assert s.contains('/CMapName /Adobe-Identity-UCS')
	// Sorted + deduped: 0020 < 0041 < 0042, and 0041 appears once.
	ipos := s.index('<0020>') or { -1 }
	jpos := s.index('<0041>') or { -1 }
	kpos := s.index('<0042>') or { -1 }
	assert ipos >= 0 && jpos > ipos && kpos > jpos
	assert s.count('<0041> <0041>') == 1
	// Empty usage has no bfchar block.
	empty := tounicode_cmap(f, []u32{}).bytestr()
	assert !empty.contains('beginbfchar')
	assert empty.contains('endcodespacerange')
}

fn test_font_registry_track_ensure_clear() {
	mut reg := new_registry()
	register_face(mut reg, font_test_sample_face())
	assert face_count(reg) == 1
	assert font_test_parallel_lens(reg)
	assert resource_name_for(reg, 'LiberationSans') == 'F1'
	assert resource_name_for(reg, 'F1') == 'F1'
	assert resource_name_for(reg, 'Helvetica') == 'F1'
	// Unknown fonts resolve to ''.
	assert resource_name_for(reg, 'NoSuchFont') == ''
	assert resource_name_for(reg, 'Times-Roman') == ''
	// Registering a second face keeps indexes and parallel arrays aligned.
	register_face(mut reg, FontFace{
		...font_test_sample_face()
		name: 'LiberationSerif'
	})
	assert face_count(reg) == 2
	assert resource_name_for(reg, 'LiberationSerif') == 'F2'
	assert resource_name_for(reg, 'Times-Roman') == 'F2'
	assert font_test_parallel_lens(reg)

	track_text(mut reg, 'LiberationSans', 'ABA')
	assert reg.used[0].len == 2
	track_text(mut reg, 'Helvetica', 'C')
	assert reg.used[0].len == 3
	// Unknown font tracking is a no-op, not a panic.
	track_text(mut reg, 'NoSuchFont', 'ZZZ')
	assert reg.used[0].len == 3
	ensure_ascii(mut reg, 'LiberationSans')
	assert reg.used[0].len == 95
	// Unicode runes are tracked as single codepoints.
	track_text(mut reg, 'LiberationSans', 'é')
	assert reg.used[0].len == 96

	clear_used(mut reg)
	assert reg.used[0].len == 0
	assert reg.used_sets[0].len == 0
	// Faces and emit caches survive clear_used (array lengths kept).
	assert face_count(reg) == 2
	assert font_test_parallel_lens(reg)
	track_text(mut reg, 'LiberationSans', 'A')
	assert reg.used[0].len == 1
}

fn test_font_cache_persistence_across_clear() {
	mut reg := new_registry()
	register_face(mut reg, font_test_sample_face())
	track_text(mut reg, 'LiberationSans', 'AB')
	mut d := new_doc(mode_pdf20 | mode_embed_fonts)
	fonts := emit_fonts(mut d, mut reg, mode_pdf20 | mode_embed_fonts)
	assert fonts.len == 1
	assert reg.compressed[0].len > 0
	assert reg.cidmaps[0].len > 0
	role_z := reg.compressed[0].len
	role_m := reg.cidmaps[0].len
	// Usage resets, caches do not.
	clear_used(mut reg)
	assert reg.used[0].len == 0
	assert reg.compressed[0].len == role_z
	assert reg.cidmaps[0].len == role_m
	assert face_count(reg) == 1
	// Re-emit after re-tracking reuses the populated caches.
	track_text(mut reg, 'LiberationSans', 'A')
	mut d2 := new_doc(mode_pdf20 | mode_embed_fonts)
	fonts2 := emit_fonts(mut d2, mut reg, mode_pdf20 | mode_embed_fonts)
	assert fonts2.len == 1
	assert reg.compressed[0].len == role_z
	assert reg.cidmaps[0].len == role_m
}

fn test_font_liberation_path_forms() {
	assert liberation_path('Helvetica').ends_with('LiberationSans-Regular.ttf')
	assert liberation_path('Helvetica-Bold').ends_with('LiberationSans-Bold.ttf')
	assert liberation_path('Helvetica-Oblique').ends_with('LiberationSans-Italic.ttf')
	assert liberation_path('Helvetica-BoldOblique').ends_with('LiberationSans-BoldItalic.ttf')
	assert liberation_path('Times-Roman').ends_with('LiberationSerif-Regular.ttf')
	assert liberation_path('Times-Bold').ends_with('LiberationSerif-Bold.ttf')
	assert liberation_path('Times-Italic').ends_with('LiberationSerif-Italic.ttf')
	assert liberation_path('Times-BoldItalic').ends_with('LiberationSerif-BoldItalic.ttf')
	assert liberation_path('Courier').ends_with('LiberationMono-Regular.ttf')
	assert liberation_path('Courier-Bold').ends_with('LiberationMono-Bold.ttf')
	assert liberation_path('Courier-Oblique').ends_with('LiberationMono-Italic.ttf')
	assert liberation_path('Courier-BoldOblique').ends_with('LiberationMono-BoldItalic.ttf')
	assert liberation_path('Helvetica').starts_with('/usr/share/fonts/truetype/liberation/')
}

fn test_font_emit_standard_type1() {
	mut d := new_doc(mode_pdf20)
	mut reg := new_registry()
	register_face(mut reg, font_test_sample_face())
	fonts := emit_fonts(mut d, mut reg, mode_pdf20)
	assert fonts.len == 1
	assert fonts[0].name == 'F1'
	assert d.objects.len == 1
	assert fonts[0].obj == d.objects[0].id
	dict0 := d.objects[0].dict
	assert dict0.contains('/Subtype /Type1')
	assert dict0.contains('/BaseFont /Helvetica')
	assert !font_test_all_dicts(d).contains('FontFile2')
	assert !font_test_all_dicts(d).contains('Type0')
}

fn test_font_emit_embed_chain() {
	mut d := new_doc(mode_pdf20 | mode_embed_fonts)
	mut reg := new_registry()
	register_face(mut reg, font_test_sample_face())
	track_text(mut reg, 'LiberationSans', 'AB')
	fonts := emit_fonts(mut d, mut reg, mode_pdf20 | mode_embed_fonts)
	assert fonts.len == 1
	assert d.objects.len == 6
	all := font_test_all_dicts(d)
	assert all.contains('/Subtype /Type0')
	assert all.contains('/Subtype /CIDFontType2')
	assert all.contains('/Subtype /FontDescriptor')
	assert all.contains('/FontFile2')
	assert all.contains('/Identity-H')
	assert all.contains('/W [')
	assert all.contains('/Encoding /Identity-H')
	// FontFile2 object is inserted first (Blood emit order), its stream is
	// already zlib data with /Length1 = raw length (0 for the sample face).
	assert d.objects[0].dict.contains('/Length1 0')
	assert d.objects[0].dict.contains('/Filter /FlateDecode')
	// ToUnicode stream is objects[1] (raw text, not assembler-compressed).
	tu_s := d.objects[1].stream.bytestr()
	assert tu_s.contains('<0041> <0041>')
	assert tu_s.contains('<0042> <0042>')
	// CIDToGIDMap is objects[2]; need = max(127, 66) -> 256 bytes.
	assert d.objects[2].stream.len == 256
	// 'A' (65) -> gid 36 at byte offset 130, big-endian.
	assert d.objects[2].stream[130] == u8(0)
	assert d.objects[2].stream[131] == u8(36)
	// Space (32) -> gid 3 at byte offset 64.
	assert d.objects[2].stream[64] == u8(0)
	assert d.objects[2].stream[65] == u8(3)
	assert fonts[0].obj == d.objects[5].id
}

fn test_font_emit_empty_fallback() {
	for mode in [mode_pdf20, mode_pdf20 | mode_embed_fonts] {
		mut d := new_doc(mode)
		mut reg := new_registry()
		fonts := emit_fonts(mut d, mut reg, mode)
		assert fonts.len == 1
		assert fonts[0].name == 'F1'
		assert d.objects.len == 1
		assert d.objects[0].dict.contains('/Subtype /Type1')
		assert d.objects[0].dict.contains('/BaseFont /Helvetica')
		assert !d.objects[0].dict.contains('FontFile2')
	}
}

fn test_font_cidtogidmap_bytes() {
	f := font_test_sample_face()
	m := cidtogidmap_bytes(f, 66)
	assert m.len == 134
	assert m[0] == u8(0) && m[1] == u8(0)
	assert m[64] == u8(0) && m[65] == u8(3)
	assert m[130] == u8(0) && m[131] == u8(36)
	assert m[132] == u8(0) && m[133] == u8(37)
	assert cidtogidmap_bytes(f, 0).len == 2
	assert cidtogidmap_bytes(f, 127).len == 256
}

fn test_font_real_liberation_parse() {
	f := font_from_path('LiberationSans-Regular', liberation_path('Helvetica')) or {
		panic(err.msg())
	}
	assert f.units_per_em == 2048
	assert f.num_glyphs > 600
	assert gid_for(f, 65) == 36
	assert width1000(f, 72) == 722
	assert width1000(f, 45) == 333
	assert width1000(f, 32) == 278
	assert width1000(f, 65) == 667
	assert f.ascent == 1854
	assert f.descent == -434
	assert f.cap_height == 1409
	assert f.raw.len == 139512
	// register_standard resolves Helvetica -> LiberationSans-Regular.
	mut reg := new_registry()
	idx := register_standard(mut reg, 'Helvetica') or { panic(err.msg()) }
	assert idx == 0
	assert face_count(reg) == 1
	assert reg.faces[0].name == 'LiberationSans-Regular'
	assert resource_name_for(reg, 'Helvetica') == 'F1'
	assert font_test_parallel_lens(reg)
	// Serif and Mono standard names resolve to their Liberation families.
	mut reg2 := new_registry()
	register_standard(mut reg2, 'Times-Roman') or { panic(err.msg()) }
	register_standard(mut reg2, 'Courier-Bold') or { panic(err.msg()) }
	assert reg2.faces[0].name == 'LiberationSerif-Regular'
	assert reg2.faces[1].name == 'LiberationMono-Bold'
	assert reg2.faces[0].units_per_em == 2048
	assert reg2.faces[0].num_glyphs > 0 && reg2.faces[1].num_glyphs > 0
	assert resource_name_for(reg2, 'Times-Roman') == 'F1'
	assert resource_name_for(reg2, 'Courier-Bold') == 'F2'
	assert font_test_parallel_lens(reg2)
}

fn test_font_real_embed_widths() {
	mut d := new_doc(mode_pdf20 | mode_embed_fonts)
	mut reg := new_registry()
	register_standard(mut reg, 'Helvetica') or { panic(err.msg()) }
	track_text(mut reg, 'LiberationSans-Regular', 'AH-')
	fonts := emit_fonts(mut d, mut reg, mode_pdf20 | mode_embed_fonts)
	assert fonts.len == 1
	assert d.objects.len == 6
	raw_back := zlib.decompress(d.objects[0].stream) or { panic(err.msg()) }
	assert raw_back.len == 139512
	assert d.objects[0].dict.contains('/Filter /FlateDecode')
	all := font_test_all_dicts(d)
	assert all.contains('/BaseFont /LiberationSans-Regular')
	assert all.contains('/Length1 139512')
	assert all.contains('/DW 365')
	assert all.contains('45 [333]')
	assert all.contains('65 [667]')
	assert all.contains('72 [722]')
	assert all.contains('/Subtype /CIDFontType2')
	assert all.contains('/FontFile2')
}

fn test_font_invalid_bytes_rejected() {
	assert !font_test_try_parse([]u8{})
	assert !font_test_try_parse([u8(0), u8(0), u8(0), u8(0)])
	assert !font_test_try_parse([u8(0), u8(1), u8(0), u8(0), u8(0), u8(0)])
	// OTTO magic alone is not enough: tables still required.
	assert !font_test_try_parse('OTTO'.bytes())
	// Missing file is an error, not a panic.
	if f := font_from_path('Nope', '/nonexistent/font/nope.ttf') {
		panic('missing file parsed as ${f.name}')
	}
}

fn test_font_robust_truncations() {
	data := font_test_real_bytes()
	// Every short prefix, plus a strided sweep over the whole file:
	// each cut must error or parse — never panic.
	for n in 0 .. 400 {
		_ := font_test_try_parse(data[..n])
	}
	mut n := 400
	for n < data.len {
		_ := font_test_try_parse(data[..n])
		n += 997
	}
	_ := font_test_try_parse(data[..data.len - 1])
	_ := font_test_try_parse(data.clone())
}

fn test_font_robust_header_flips() {
	data := font_test_real_bytes()
	// Flip each byte in the first 400 bytes (sfnt header, table directory,
	// FFTM/GDEF/GPOS/GSUB/OS2 head region): error-or-OK only, never panic.
	for pos in 0 .. 400 {
		mut mutated := data.clone()
		mutated[pos] = mutated[pos] ^ u8(0xFF)
		_ := font_test_try_parse(mutated)
	}
	// Strided flips across the whole file.
	mut pos := 401
	for pos < data.len {
		mut mutated2 := data.clone()
		mutated2[pos] = mutated2[pos] ^ u8(0xFF)
		_ := font_test_try_parse(mutated2)
		pos += 6131
	}
	// Zeroing the sfnt version must be rejected.
	mut bad_version := data.clone()
	for i in 0 .. 4 {
		bad_version[i] = 0
	}
	assert !font_test_try_parse(bad_version)
}

fn test_font_robust_bad_offsets() {
	data := font_test_real_bytes()
	// Locate the 'head' directory entry and corrupt its offset/length
	// fields with 0xFFFFFFFF: parsing must error, never panic.
	num_tables := (u64(data[4]) << 8) | u64(data[5])
	mut head_entry := -1
	for i in 0 .. int(num_tables) {
		dir := 12 + i * 16
		if dir + 16 <= data.len && data[dir] == u8(`h`) && data[dir + 1] == u8(`e`)
			&& data[dir + 2] == u8(`a`) && data[dir + 3] == u8(`d`) {
			head_entry = dir
			break
		}
	}
	assert head_entry >= 0
	// Offset = 0xFFFFFFFF.
	mut m1 := data.clone()
	for j in 0 .. 4 {
		m1[head_entry + 8 + j] = u8(0xFF)
	}
	assert !font_test_try_parse(m1)
	// Length = 0xFFFFFFFF.
	mut m2 := data.clone()
	for j in 0 .. 4 {
		m2[head_entry + 12 + j] = u8(0xFF)
	}
	assert !font_test_try_parse(m2)
	// Offset far beyond EOF and length 0 both lose the head table.
	mut m3 := data.clone()
	m3[head_entry + 8] = u8(0x7F)
	m3[head_entry + 9] = u8(0xFF)
	m3[head_entry + 10] = u8(0xFF)
	m3[head_entry + 11] = u8(0xFF)
	assert !font_test_try_parse(m3)
	mut m4 := data.clone()
	for j in 0 .. 4 {
		m4[head_entry + 12 + j] = 0
	}
	assert !font_test_try_parse(m4)
	// Absurd table count in the header.
	mut m5 := data.clone()
	m5[4] = u8(0xFF)
	m5[5] = u8(0xFF)
	assert !font_test_try_parse(m5)
	// Mutated cmap4 segment count (segCountX2) must error, not loop:
	// locate the cmap table, follow record 0 to its subtable, and blow
	// up the segment count field.
	mut cmap_entry := -1
	for i in 0 .. int(num_tables) {
		dir := 12 + i * 16
		if dir + 16 <= data.len && data[dir] == u8(`c`) && data[dir + 1] == u8(`m`)
			&& data[dir + 2] == u8(`a`) && data[dir + 3] == u8(`p`) {
			cmap_entry = dir
			break
		}
	}
	assert cmap_entry >= 0
	cmap_off := (u64(data[cmap_entry + 8]) << 24) | (u64(data[cmap_entry + 9]) << 16) |
		(u64(data[cmap_entry + 10]) << 8) | u64(data[cmap_entry + 11])
	rel := (u64(data[int(cmap_off) + 8]) << 24) | (u64(data[int(cmap_off) + 9]) << 16) |
		(u64(data[int(cmap_off) + 10]) << 8) | u64(data[int(cmap_off) + 11])
	sub := int(cmap_off + rel)
	mut m6 := data.clone()
	m6[sub + 6] = u8(0xFF)
	m6[sub + 7] = u8(0xFE)
	assert !font_test_try_parse(m6)
}

fn test_font_register_face_clones_caller_data() {
	// Caller mutations after registration must not corrupt the
	// stored face: widths/cmap maps and the raw slice are cloned.
	mut reg := new_registry()
	mut face := font_test_sample_face()
	face.raw = [u8(1), u8(2), u8(3)]
	register_face(mut reg, face)
	face.raw[0] = u8(0xEE)
	face.widths[u32(36)] = 1
	face.cmap[u32(65)] = 1
	assert reg.faces[0].raw[0] == u8(1)
	assert reg.faces[0].widths[u32(36)] == u64(667)
	assert reg.faces[0].cmap[u32(65)] == u32(36)
	assert font_test_parallel_lens(reg)
}

fn test_font_cidtogidmap_huge_max_clamped() {
	// max_cp is clamped to U+10FFFF so a huge value returns promptly
	// with (0x10FFFF + 1) * 2 bytes instead of looping unbounded.
	f := font_test_sample_face()
	m := cidtogidmap_bytes(f, 0xFFFFFFFFFFFFFFFF)
	assert m.len == 2228224
	assert cidtogidmap_bytes(f, 66).len == 134
}

fn test_font_tounicode_many_entries_linear() {
	// Regression for quadratic string building: 20000 distinct used
	// codepoints must produce a complete cmap promptly.
	f := font_test_sample_face()
	mut used := []u32{}
	for cp in 0 .. 20000 {
		used << u32(cp)
	}
	tu := tounicode_cmap(f, used).bytestr()
	assert tu.contains('20000 beginbfchar')
	assert tu.contains('<0000> <0000>')
	assert tu.contains('<4E1F> <4E1F>')
}

fn test_font_register_standard_reuse() {
	// Registering the same standard font twice returns the existing
	// index instead of re-parsing the TTF into a duplicate face.
	mut reg := new_registry()
	idx1 := register_standard(mut reg, 'Helvetica') or { panic(err.msg()) }
	assert idx1 == 0
	assert face_count(reg) == 1
	idx2 := register_standard(mut reg, 'Helvetica') or { panic(err.msg()) }
	assert idx2 == 0
	assert face_count(reg) == 1
	assert font_test_parallel_lens(reg)
	// A different resolved face still registers fresh.
	idx_bold := register_standard(mut reg, 'Helvetica-Bold') or { panic(err.msg()) }
	assert idx_bold == 1
	assert face_count(reg) == 2
	// Re-registering the first font still resolves to the first face.
	idx3 := register_standard(mut reg, 'Helvetica') or { panic(err.msg()) }
	assert idx3 == 0
	assert face_count(reg) == 2
	assert reg.faces[0].name == 'LiberationSans-Regular'
	assert reg.faces[1].name == 'LiberationSans-Bold'
	assert resource_name_for(reg, 'Helvetica') == 'F1'
	assert resource_name_for(reg, 'Helvetica-Bold') == 'F2'
	assert font_test_parallel_lens(reg)
	// The reused face remains fully usable.
	track_text(mut reg, 'Helvetica', 'A')
	assert reg.used[0].len == 1
}

fn test_font_emit_twice_fresh_registries() {
	// Emit in two fresh registries (the per-document render_note path):
	// the FontFile2 stream must decompress to the raw font both times,
	// be deflate level 1 (zlib header 0x7801), and a re-emit from the
	// same registry's cache must stay correct after the first doc's
	// stream is mutated (doc and cache own independent copies).
	mut face := font_test_sample_face()
	mut raw := []u8{}
	for _ in 0 .. 500 {
		raw << u8(1)
		raw << u8(2)
		raw << u8(3)
		raw << u8(4)
	}
	face.raw = raw
	for _ in 0 .. 2 {
		mut reg := new_registry()
		register_face(mut reg, face)
		track_text(mut reg, 'LiberationSans', 'AB')
		mut d := new_doc(mode_pdf20 | mode_embed_fonts)
		fonts := emit_fonts(mut d, mut reg, mode_pdf20 | mode_embed_fonts)
		assert fonts.len == 1
		assert d.objects.len == 6
		assert d.objects[0].stream[0] == u8(0x78)
		assert d.objects[0].stream[1] == u8(0x01)
		assert d.objects[0].dict.contains('/Length1 ${raw.len}')
		assert font_test_all_dicts(d).contains('/BaseFont /LiberationSans')
		back := zlib.decompress(d.objects[0].stream) or { panic(err.msg()) }
		assert back == raw
		// Mutate the doc-owned stream copy, then re-emit from cache.
		d.objects[0].stream[1] = u8(0xFF)
		mut d2 := new_doc(mode_pdf20 | mode_embed_fonts)
		fonts2 := emit_fonts(mut d2, mut reg, mode_pdf20 | mode_embed_fonts)
		assert fonts2.len == 1
		assert d2.objects[0].stream[1] == u8(0x01)
		back2 := zlib.decompress(d2.objects[0].stream) or { panic(err.msg()) }
		assert back2 == raw
	}
}

fn test_font_cidmap_cache_reuse_and_growth() {
	// CIDToGIDMap bytes depend only on cp->gid up to the max used cp,
	// so the cache (keyed by covered length) stays correct when the
	// used set changes under the same max, and grows only when a
	// larger cp appears.
	mut face := font_test_sample_face()
	face.cmap[u32(200)] = 37
	mut reg := new_registry()
	register_face(mut reg, face)
	track_text(mut reg, 'LiberationSans', 'A')
	mut d1 := new_doc(mode_pdf20 | mode_embed_fonts)
	emit_fonts(mut d1, mut reg, mode_pdf20 | mode_embed_fonts)
	// need = max(127, 65) -> 256 bytes (objects[2] is the CIDToGIDMap).
	assert d1.objects[2].stream.len == 256
	assert d1.objects[2].stream == cidtogidmap_bytes(reg.faces[0], 127)
	// Same max, different used set: cached map is still exactly right.
	clear_used(mut reg)
	track_text(mut reg, 'LiberationSans', 'B')
	mut d2 := new_doc(mode_pdf20 | mode_embed_fonts)
	emit_fonts(mut d2, mut reg, mode_pdf20 | mode_embed_fonts)
	assert d2.objects[2].stream.len == 256
	assert d2.objects[2].stream == cidtogidmap_bytes(reg.faces[0], 127)
	assert d2.objects[2].stream[132] == u8(0)
	assert d2.objects[2].stream[133] == u8(37)
	// A larger cp grows the cache: need = 200 -> 402 bytes.
	clear_used(mut reg)
	font_track_cp(mut reg, 0, u32(200))
	mut d3 := new_doc(mode_pdf20 | mode_embed_fonts)
	emit_fonts(mut d3, mut reg, mode_pdf20 | mode_embed_fonts)
	assert d3.objects[2].stream.len == 402
	assert d3.objects[2].stream[400] == u8(0)
	assert d3.objects[2].stream[401] == u8(37)
	// Back to small cps: the superset cache is reused as-is (not
	// re-trimmed), and the mapping for the used cp is intact.
	clear_used(mut reg)
	track_text(mut reg, 'LiberationSans', 'B')
	mut d4 := new_doc(mode_pdf20 | mode_embed_fonts)
	emit_fonts(mut d4, mut reg, mode_pdf20 | mode_embed_fonts)
	assert d4.objects[2].stream.len == 402
	assert d4.objects[2].stream[132] == u8(0)
	assert d4.objects[2].stream[133] == u8(37)
	assert d4.objects[2].stream[401] == u8(37)
}
