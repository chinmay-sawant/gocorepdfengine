module main

import compress.deflate
import os

// FontFace holds parsed TrueType metrics for one font.
// widths is keyed by glyph id, values already scaled to a 1000-unit em.
// cmap is keyed by codepoint, values are glyph ids.
pub struct FontFace {
pub mut:
	name         string
	units_per_em u64
	ascent       i64
	descent      i64
	bbox_xmin    i64
	bbox_ymin    i64
	bbox_xmax    i64
	bbox_ymax    i64
	italic_angle i64
	cap_height   i64
	stem_v       u64
	flags        u64
	num_glyphs   u64
	widths       map[u32]u64
	cmap         map[u32]u32
	raw          []u8
}

// FontRegistry is a per-document font registry. The parallel arrays
// faces / res_names / used / used_sets / compressed / cidmaps are kept
// at the same length by register_face (index i refers to faces[i]).
// compressed and cidmaps are emit caches and survive clear_used.
pub struct FontRegistry {
pub mut:
	faces      []FontFace
	res_names  []string
	used       [][]u32
	used_sets  []map[u32]bool
	counter    u64
	compressed [][]u8
	cidmaps    [][]u8
}

// Checked big-endian readers: every read is preceded by a subtraction-form
// length check, so a bad offset yields 0 instead of a panic. Callers that
// require a table validate its length before relying on these values.
fn font_rd16(data []u8, off u64) u64 {
	n := u64(data.len)
	if off > n || 2 > n - off {
		return 0
	}
	mut i := int(off)
	return (u64(data[i]) << 8) | u64(data[i + 1])
}

fn font_rd32(data []u8, off u64) u64 {
	n := u64(data.len)
	if off > n || 4 > n - off {
		return 0
	}
	mut i := int(off)
	return (u64(data[i]) << 24) | (u64(data[i + 1]) << 16) | (u64(data[i + 2]) << 8) | u64(data[i + 3])
}

fn font_rdi16(data []u8, off u64) i64 {
	v := font_rd16(data, off)
	if v >= 32768 {
		return i64(v) - 65536
	}
	return i64(v)
}

fn font_tag_match(data []u8, off u64, tag string) bool {
	tb := tag.bytes()
	if tb.len != 4 {
		return false
	}
	n := u64(data.len)
	if off > n || 4 > n - off {
		return false
	}
	mut i := int(off)
	for j in 0 .. 4 {
		if data[i + j] != tb[j] {
			return false
		}
	}
	return true
}

// font_find_table locates a table by 4-byte tag. Returns (0, 0) when the
// table is absent, or when its directory entry or declared extent runs
// past the end of the file (subtraction-form check, no overflow).
fn font_find_table(data []u8, tag string) (u64, u64) {
	if data.len < 12 {
		return u64(0), u64(0)
	}
	num := font_rd16(data, 4)
	n := u64(data.len)
	mut i := u64(0)
	for i < num {
		dir := u64(12) + i * 16
		if dir > n || 16 > n - dir {
			return u64(0), u64(0)
		}
		if font_tag_match(data, dir, tag) {
			off := font_rd32(data, dir + 8)
			ln := font_rd32(data, dir + 12)
			if off > n || ln > n - off {
				return u64(0), u64(0)
			}
			return off, ln
		}
		i += 1
	}
	return u64(0), u64(0)
}

fn font_scale1000(v i64, upe u64) i64 {
	if upe == 0 {
		return v
	}
	return (v * 1000) / i64(upe)
}

fn font_mod65536_i64(g i64) u64 {
	mut gg := g
	for gg < 0 {
		gg += 65536
	}
	for gg >= 65536 {
		gg -= 65536
	}
	return u64(gg)
}

fn font_hex4(v u64) string {
	mut s := ''
	for idx := 3; idx >= 0; idx-- {
		nib := (v >> u64(idx * 4)) & u64(15)
		digit := if nib < 10 { u8(48 + nib) } else { u8(55 + nib) }
		s += digit.ascii_str()
	}
	return s
}

// Byte-buffer appends keep stream/dict building linear: V string
// `+=` in a loop recopies the whole string each iteration.
fn font_push_str(mut b []u8, s string) {
	for c in s.bytes() {
		b << c
	}
}

fn font_sorted_used(used []u32) []u32 {
	mut sorted := used.clone()
	sorted.sort()
	mut out := []u32{}
	for x in sorted {
		mut dup := false
		if out.len > 0 && out[out.len - 1] == x {
			dup = true
		}
		if !dup {
			out << x
		}
	}
	return out
}

fn font_pdf_name(s string) string {
	mut out := ''
	for b in s.bytes() {
		mut bad := false
		if b < 33 {
			bad = true
		}
		if b >= 127 {
			bad = true
		}
		if b == 35 || b == 37 || b == 40 || b == 41 || b == 47 || b == 60 || b == 62 || b == 91
			|| b == 93 || b == 123 || b == 125 {
			bad = true
		}
		if bad {
			out += '_'
		} else {
			out += b.ascii_str()
		}
	}
	if out.len == 0 {
		return 'Helvetica'
	}
	return out
}

fn font_standard_basefont(name string) string {
	serif := name.contains('Serif') || name.contains('Times')
	mono := name.contains('Mono') || name.contains('Courier')
	bold := name.contains('Bold')
	ital := name.contains('Italic') || name.contains('Oblique')
	if serif {
		if bold && ital {
			return 'Times-BoldItalic'
		}
		if bold {
			return 'Times-Bold'
		}
		if ital {
			return 'Times-Italic'
		}
		return 'Times-Roman'
	}
	base := if mono { 'Courier' } else { 'Helvetica' }
	if bold && ital {
		return '${base}-BoldOblique'
	}
	if bold {
		return '${base}-Bold'
	}
	if ital {
		return '${base}-Oblique'
	}
	return base
}

fn font_liberation_name(logical string) string {
	fam := if logical.contains('Times') || logical.contains('Serif') {
		'Serif'
	} else if logical.contains('Courier') || logical.contains('Mono') {
		'Mono'
	} else {
		'Sans'
	}
	bold := logical.contains('Bold')
	ital := logical.contains('Italic') || logical.contains('Oblique')
	suffix := if bold && ital {
		'BoldItalic'
	} else if bold {
		'Bold'
	} else if ital {
		'Italic'
	} else {
		'Regular'
	}
	return 'Liberation${fam}-${suffix}'
}

fn font_is_standard_logical(s string) bool {
	return s.starts_with('Helvetica') || s.starts_with('Times') || s.starts_with('Courier')
}

fn font_find_face(r FontRegistry, font string) int {
	for i in 0 .. r.faces.len {
		fname := r.faces[i].name
		rname := if i < r.res_names.len { r.res_names[i] } else { '' }
		if fname == font || rname == font {
			return i
		}
		if font_is_standard_logical(font) {
			if font_liberation_name(font) == fname {
				return i
			}
			if font_standard_basefont(fname) == font {
				return i
			}
		}
	}
	return -1
}

fn font_stem_v_for(name string, stem u64) u64 {
	if stem != 0 {
		return stem
	}
	if name.contains('Bold') {
		return 85
	}
	return 50
}

fn font_default_width(face FontFace) u64 {
	return face.widths[u32(0)] or { u64(1000) }
}

// font_cmap_subtable picks the best cmap subtable of the wanted format.
// A record count that does not fit in the cmap table is rejected outright
// (returns (0, 0)) rather than looped over.
fn font_cmap_subtable(data []u8, cmap_off u64, cmap_len u64, want_format u64) (u64, u64) {
	dn := u64(data.len)
	if cmap_off > dn || cmap_len > dn - cmap_off {
		return u64(0), u64(0)
	}
	if cmap_len < 4 {
		return u64(0), u64(0)
	}
	num := font_rd16(data, cmap_off + 2)
	if num > (cmap_len - 4) / 8 {
		return u64(0), u64(0)
	}
	mut best_score := u64(0)
	mut best_off := u64(0)
	mut best_len := u64(0)
	cmap_end := cmap_off + cmap_len
	mut i := u64(0)
	for i < num {
		rec := cmap_off + 4 + i * 8
		if rec > cmap_end || 8 > cmap_end - rec {
			break
		}
		plat := font_rd16(data, rec)
		enc := font_rd16(data, rec + 2)
		rel := font_rd32(data, rec + 4)
		if rel <= cmap_len && 2 <= cmap_len - rel {
			fmt := font_rd16(data, cmap_off + rel)
			if fmt == want_format {
				mut score := u64(10)
				if plat == 3 && enc == 10 {
					score = 40
				} else if plat == 3 && enc == 1 {
					score = 35
				} else if plat == 0 {
					score = 30
				} else if plat == 3 {
					score = 20
				}
				if score > best_score {
					best_score = score
					best_off = cmap_off + rel
					mut raw_len := u64(0)
					if want_format == 12 {
						if 8 <= cmap_len - rel {
							raw_len = font_rd32(data, cmap_off + rel + 4)
						}
					} else {
						if 4 <= cmap_len - rel {
							raw_len = font_rd16(data, cmap_off + rel + 2)
						}
					}
					best_len = raw_len
					avail := cmap_len - rel
					if best_len > avail {
						best_len = avail
					}
				}
			}
		}
		i += 1
	}
	return best_off, best_len
}

fn font_parse_cmap12(data []u8, off u64, ln u64, mut cmap map[u32]u32) bool {
	dn := u64(data.len)
	if off > dn || ln > dn - off {
		return false
	}
	if ln < 16 {
		return false
	}
	groups := font_rd32(data, off + 12)
	// Entry-count cap: groups claiming more records than fit in the
	// subtable are a corrupt count; error out instead of looping.
	if groups > (ln - 16) / 12 {
		return false
	}
	mut inserted := false
	mut total := u64(0)
	end := off + ln
	mut i := u64(0)
	for i < groups {
		goff := off + 16 + i * 12
		if goff > end || 12 > end - goff {
			break
		}
		start := font_rd32(data, goff)
		endc := font_rd32(data, goff + 4)
		sgid := font_rd32(data, goff + 8)
		if endc >= start && endc - start <= 700000 {
			total += endc - start + 1
			if total > 4000000 {
				cmap.clear()
				return false
			}
			mut c := start
			for {
				gm := (sgid + (c - start)) % 65536
				if gm != 0 {
					cmap[u32(c)] = u32(gm)
					inserted = true
				}
				if c == endc {
					break
				}
				c += 1
			}
		}
		i += 1
	}
	return inserted
}

fn font_parse_cmap4(data []u8, off u64, ln u64, mut cmap map[u32]u32) bool {
	dn := u64(data.len)
	if off > dn || ln > dn - off {
		return false
	}
	if ln < 14 {
		return false
	}
	seg := font_rd16(data, off + 6) / 2
	if seg == 0 {
		return false
	}
	need := u64(16) + seg * 8
	if ln < need {
		return false
	}
	mut inserted := false
	mut total := u64(0)
	sub_end := off + ln
	mut si := u64(0)
	for si < seg {
		end_off := off + 14 + si * 2
		start_off := off + 16 + seg * 2 + si * 2
		delta_off := off + 16 + seg * 4 + si * 2
		range_entry := off + 16 + seg * 6 + si * 2
		startc := font_rd16(data, start_off)
		endc := font_rd16(data, end_off)
		delta := font_rdi16(data, delta_off)
		ro := font_rd16(data, range_entry)
		if startc != 65535 && endc != 65535 && startc <= endc {
			total += endc - startc + 1
			if total > 4000000 {
				cmap.clear()
				return false
			}
			mut c := startc
			for {
				mut gid := font_mod65536_i64(i64(c) + delta)
				if ro != 0 {
					goff := range_entry + ro + (c - startc) * 2
					if goff <= sub_end && 2 <= sub_end - goff {
						g0 := font_rd16(data, goff)
						if g0 != 0 {
							gid = font_mod65536_i64(i64(g0) + delta)
						} else {
							gid = 0
						}
					} else {
						gid = 0
					}
				}
				if gid != 0 {
					cmap[u32(c)] = u32(gid)
					inserted = true
				}
				if c == endc {
					break
				}
				c += 1
			}
		}
		si += 1
	}
	return inserted
}

// font_from_bytes parses a TrueType font from raw bytes (full embed data
// is kept in raw). Corrupt or truncated input returns an error, never panics.
pub fn font_from_bytes(name string, data []u8) !FontFace {
	if data.len < 12 {
		return error('font data too short')
	}
	sfv := font_rd32(data, 0)
	otto := u64(1330926671)
	if sfv != 65536 && sfv != otto {
		return error('unsupported sfnt version')
	}
	// Table directory validation: the directory itself must fit.
	num_tables := font_rd16(data, 4)
	if num_tables > (u64(data.len) - 12) / 16 {
		return error('truncated table directory')
	}
	head_off, head_len := font_find_table(data, 'head')
	if head_len < 54 {
		return error('missing or short head table')
	}
	units_per_em := font_rd16(data, head_off + 18)
	if units_per_em == 0 {
		return error('zero units_per_em')
	}
	bbox_xmin := font_rdi16(data, head_off + 36)
	bbox_ymin := font_rdi16(data, head_off + 38)
	bbox_xmax := font_rdi16(data, head_off + 40)
	bbox_ymax := font_rdi16(data, head_off + 42)
	maxp_off, maxp_len := font_find_table(data, 'maxp')
	if maxp_len < 6 {
		return error('missing or short maxp table')
	}
	num_glyphs := font_rd16(data, maxp_off + 4)
	hhea_off, hhea_len := font_find_table(data, 'hhea')
	if hhea_len < 36 {
		return error('missing or short hhea table')
	}
	ascent := font_rdi16(data, hhea_off + 4)
	descent := font_rdi16(data, hhea_off + 6)
	num_h_metrics := font_rd16(data, hhea_off + 34)
	hmtx_off, hmtx_len := font_find_table(data, 'hmtx')
	if hmtx_len < 2 {
		return error('missing or short hmtx table')
	}
	mut widths := map[u32]u64{}
	num_h := if num_h_metrics == 0 { num_glyphs } else { num_h_metrics }
	hmtx_end := hmtx_off + hmtx_len
	mut last_adv := u64(0)
	mut gi := u64(0)
	for gi < num_glyphs {
		mut adv := last_adv
		if gi < num_h {
			o := hmtx_off + gi * 4
			if o <= hmtx_end && 2 <= hmtx_end - o {
				adv = font_rd16(data, o)
				last_adv = adv
			}
		}
		scaled := (adv * 1000 + units_per_em / 2) / units_per_em
		widths[u32(gi)] = scaled
		gi += 1
	}
	cmap_off, cmap_len := font_find_table(data, 'cmap')
	if cmap_len < 4 {
		return error('missing or short cmap table')
	}
	mut cmap := map[u32]u32{}
	mut got_cmap := false
	sub12_off, sub12_len := font_cmap_subtable(data, cmap_off, cmap_len, 12)
	if sub12_len > 0 {
		got_cmap = font_parse_cmap12(data, sub12_off, sub12_len, mut cmap)
	}
	if !got_cmap {
		sub4_off, sub4_len := font_cmap_subtable(data, cmap_off, cmap_len, 4)
		if sub4_len > 0 {
			got_cmap = font_parse_cmap4(data, sub4_off, sub4_len, mut cmap)
		}
	}
	if cmap.len == 0 {
		return error('empty cmap')
	}
	mut cap_height := ascent * 7 / 10
	mut flags := u64(0)
	os2_off, os2_len := font_find_table(data, 'OS/2')
	if os2_len >= 86 {
		flags |= 4
		fssel := font_rd16(data, os2_off + 62)
		if fssel & 1 != 0 {
			flags |= 1
		}
		if fssel & 8 != 0 {
			flags |= 2
		}
		if fssel & 32 != 0 {
			flags |= 32
		}
		ver := font_rd16(data, os2_off)
		if ver >= 2 && os2_len >= 90 {
			capv := font_rdi16(data, os2_off + 88)
			if capv > 0 {
				cap_height = capv
			}
		}
	}
	mut italic_angle := i64(0)
	post_off, post_len := font_find_table(data, 'post')
	if post_len >= 8 {
		italic_angle = font_rdi16(data, post_off + 4)
	}
	stem_v := font_stem_v_for(name, 0)
	return FontFace{
		name:         name
		units_per_em: units_per_em
		ascent:       ascent
		descent:      descent
		bbox_xmin:    bbox_xmin
		bbox_ymin:    bbox_ymin
		bbox_xmax:    bbox_xmax
		bbox_ymax:    bbox_ymax
		italic_angle: italic_angle
		cap_height:   cap_height
		stem_v:       stem_v
		flags:        flags
		num_glyphs:   num_glyphs
		widths:       widths
		cmap:         cmap
		raw:          data.clone()
	}
}

// font_from_path loads and parses a TrueType font from a file path.
pub fn font_from_path(name string, path string) !FontFace {
	data := os.read_bytes(path)!
	return font_from_bytes(name, data)
}

// liberation_path maps a standard logical font name to the Liberation
// face file under /usr/share/fonts/truetype/liberation/.
pub fn liberation_path(logical string) string {
	return '/usr/share/fonts/truetype/liberation/${font_liberation_name(logical)}.ttf'
}

// new_registry creates an empty per-document font registry.
pub fn new_registry() FontRegistry {
	return FontRegistry{
		faces:      []FontFace{}
		res_names:  []string{}
		used:       [][]u32{}
		used_sets:  []map[u32]bool{}
		counter:    0
		compressed: [][]u8{}
		cidmaps:    [][]u8{}
	}
}

// register_face appends a face and keeps every parallel array the same
// length (faces/res_names/used/used_sets/compressed/cidmaps). Returns the
// 0-based index of the new face.
pub fn register_face(mut r FontRegistry, face FontFace) u64 {
	r.counter += 1
	r.res_names << 'F${r.counter}'
	r.used << []u32{}
	r.used_sets << map[u32]bool{}
	r.compressed << []u8{}
	r.cidmaps << []u8{}
	// Clone the caller's maps and raw bytes: a struct copy shares map
	// and slice backing, so later caller mutations would otherwise
	// silently corrupt the registered face.
	mut stored := face
	stored.widths = face.widths.clone()
	stored.cmap = face.cmap.clone()
	stored.raw = face.raw.clone()
	r.faces << stored
	return r.counter - 1
}

// register_standard registers a standard logical font (Helvetica, Times-*,
// Courier, ...) as its Liberation counterpart loaded from disk. If the
// resolved Liberation face is already registered, its existing index is
// returned instead of re-parsing the TTF file (Blood/Go reuse guard).
pub fn register_standard(mut r FontRegistry, logical string) !u64 {
	resolved := font_liberation_name(logical)
	for i in 0 .. r.faces.len {
		if r.faces[i].name == resolved {
			return u64(i)
		}
	}
	path := liberation_path(logical)
	face := font_from_path(resolved, path)!
	return register_face(mut r, face)
}

fn font_track_cp(mut r FontRegistry, i int, cp u32) {
	if i < 0 || i >= r.used.len {
		return
	}
	if i < r.used_sets.len {
		if cp in r.used_sets[i] {
			return
		}
		r.used_sets[i][cp] = true
		r.used[i] << cp
		return
	}
	mut found := false
	for x in r.used[i] {
		if x == cp {
			found = true
			break
		}
	}
	if !found {
		r.used[i] << cp
	}
}

// track_text records the codepoints of text as used by the named font
// (matched by face name, resource name, or standard logical name).
pub fn track_text(mut r FontRegistry, font string, text string) {
	idx := font_find_face(r, font)
	if idx < 0 {
		return
	}
	for ch in text.runes() {
		font_track_cp(mut r, idx, u32(ch))
	}
}

// ensure_ascii marks printable ASCII (32..126) as used by the named font.
pub fn ensure_ascii(mut r FontRegistry, font string) {
	idx := font_find_face(r, font)
	if idx < 0 {
		return
	}
	mut cp := u32(32)
	for cp <= 126 {
		font_track_cp(mut r, idx, cp)
		cp += 1
	}
}

// clear_used resets usage tracking only. Faces and the compressed/cidmaps
// emit caches intentionally persist across generations.
pub fn clear_used(mut r FontRegistry) {
	for i in 0 .. r.used.len {
		r.used[i] = []u32{}
		if i < r.used_sets.len {
			r.used_sets[i].clear()
		}
	}
}

// Returns an owned copy on every path: add_stream_obj_at clones again
// into the doc, so this clone is what keeps the cache independent of
// the caller's temporary. Returning the cached slice directly would
// mix fresh and borrowed returns under V ownership semantics.
fn font_cached_zlib(mut r FontRegistry, i int, face FontFace) []u8 {
	if i < r.compressed.len && r.compressed[i].len > 0 {
		return r.compressed[i].clone()
	}
	// Level 1 like Blood (deflate_zlib_level(.., 1)): pure-V deflate at
	// the default level 6 dominated per-document generation on the
	// fresh-registry render_note path. Output grows a few percent.
	mut z := deflate.compress(face.raw, format: .zlib, level: 1) or { face.raw.clone() }
	for r.compressed.len <= i {
		r.compressed << []u8{}
	}
	r.compressed[i] = z.clone()
	return z
}

fn font_cached_cidmap(mut r FontRegistry, i int, face FontFace, used []u32) []u8 {
	mut need := u64(127)
	for cp in used {
		if u64(cp) > need {
			need = u64(cp)
		}
	}
	if i < r.cidmaps.len && r.cidmaps[i].len > need * 2 {
		return r.cidmaps[i].clone()
	}
	m := cidtogidmap_bytes(face, need)
	for r.cidmaps.len <= i {
		r.cidmaps << []u8{}
	}
	r.cidmaps[i] = m.clone()
	return m
}

// resource_name_for returns the PDF resource name (F1, F2, ...) for a font
// matched by face name, resource name, or standard logical name. Unknown
// fonts return ''.
pub fn resource_name_for(r FontRegistry, font string) string {
	idx := font_find_face(r, font)
	if idx < 0 {
		return ''
	}
	if idx >= r.res_names.len {
		return ''
	}
	return r.res_names[idx]
}

// face_count returns the number of registered faces.
pub fn face_count(r FontRegistry) u64 {
	return u64(r.faces.len)
}

// gid_for returns the glyph id for a codepoint, or 0 (.notdef) when the
// codepoint is unmapped or out of u32 range.
pub fn gid_for(face FontFace, cp u64) u32 {
	if cp > 4294967295 {
		return 0
	}
	return face.cmap[u32(cp)] or { u32(0) }
}

// width1000 returns the advance width scaled to a 1000-unit em for a
// codepoint: via its glyph id, then by codepoint-as-gid, then gid 0,
// falling back to 1000.
pub fn width1000(face FontFace, cp u64) u64 {
	gid := gid_for(face, cp)
	if gid in face.widths {
		return face.widths[gid]
	}
	if cp <= 4294967295 && u32(cp) in face.widths {
		return face.widths[u32(cp)]
	}
	if u32(0) in face.widths {
		return face.widths[u32(0)]
	}
	return 1000
}

// tounicode_cmap builds a ToUnicode CMap stream. Content streams emit
// codepoints as CIDs, so each used CID maps to the same Unicode codepoint.
// Entries are emitted in sorted codepoint order.
pub fn tounicode_cmap(face FontFace, used []u32) []u8 {
	entries := font_sorted_used(used)
	mut s := []u8{}
	font_push_str(mut s, '/CIDInit /ProcSet findresource begin\n')
	font_push_str(mut s, '12 dict begin\n')
	font_push_str(mut s, 'begincmap\n')
	font_push_str(mut s, '/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def\n')
	font_push_str(mut s, '/CMapName /Adobe-Identity-UCS def\n')
	font_push_str(mut s, '/CMapType 2 def\n')
	font_push_str(mut s, '1 begincodespacerange\n')
	font_push_str(mut s, '<0000> <FFFF>\n')
	font_push_str(mut s, 'endcodespacerange\n')
	mut n := 0
	for cp in entries {
		if cp <= 65535 {
			n += 1
		}
	}
	if n > 0 {
		font_push_str(mut s, '${n} beginbfchar\n')
		for cp in entries {
			if cp <= 65535 {
				font_push_str(mut s, '<${font_hex4(u64(cp))}> <${font_hex4(u64(cp))}>\n')
			}
		}
		font_push_str(mut s, 'endbfchar\n')
	}
	font_push_str(mut s, 'endcmap\n')
	font_push_str(mut s, 'CMapName currentdict /CMap defineresource pop\n')
	font_push_str(mut s, 'end\n')
	font_push_str(mut s, 'end\n')
	return s
}

// cidtogidmap_bytes builds a CIDToGIDMap stream: one big-endian u16 per
// CID from 0 through max_cp inclusive (gid 0 for unmapped codepoints).
// max_cp is clamped to U+10FFFF: CIDs in this engine are unicode
// codepoints (content and track_text only produce values in that
// range), and an unclamped huge max_cp would loop and allocate
// without bound (2 bytes per codepoint, forever).
pub fn cidtogidmap_bytes(face FontFace, max_cp u64) []u8 {
	effective_max := if max_cp > 0x10FFFF { u64(0x10FFFF) } else { max_cp }
	mut b := []u8{}
	mut cp := u64(0)
	for {
		gid := gid_for(face, cp)
		b << u8((gid >> 8) & 255)
		b << u8(gid & 255)
		if cp == effective_max {
			break
		}
		cp += 1
	}
	return b
}

fn font_widths_entry(face FontFace, used []u32) string {
	entries := font_sorted_used(used)
	mut out := []u8{}
	mut group_start := u64(0)
	mut group_widths := []u8{}
	mut has_group := false
	mut next_cp := u64(0)
	for cp in entries {
		if cp <= 65535 {
			w := width1000(face, u64(cp))
			if !has_group || u64(cp) != next_cp {
				if has_group {
					font_push_str(mut out, ' ${group_start} [')
					for b in group_widths {
						out << b
					}
					font_push_str(mut out, ']')
				}
				group_start = u64(cp)
				group_widths = []u8{}
				font_push_str(mut group_widths, '${w}')
				has_group = true
			} else {
				font_push_str(mut group_widths, ' ${w}')
			}
			next_cp = u64(cp) + 1
		}
	}
	if has_group {
		font_push_str(mut out, ' ${group_start} [')
		for b in group_widths {
			out << b
		}
		font_push_str(mut out, ']')
	}
	if out.len == 0 {
		return ''
	}
	return '/W [${out.bytestr()} ]'
}

// emit_fonts writes the font objects for every registered face into d and
// returns their resource entries. In embed mode (mode_embed_fonts) each
// face becomes a full-embed Type0/CIDFontType2/FontDescriptor/FontFile2
// chain (raw font bytes zlib-deflated, cached in the registry — no
// subsetting, matching Blood); otherwise a bare Type1 placeholder naming
// the standard base font. An empty registry emits a Helvetica Type1
// fallback named F1.
pub fn emit_fonts(mut d PdfDoc, mut r FontRegistry, mode u64) []FontRes {
	mut out := []FontRes{}
	if r.faces.len == 0 {
		fallback_id := add_obj(mut d, '/Type /Font /Subtype /Type1 /BaseFont /Helvetica')
		out << FontRes{
			name: 'F1'
			obj:  fallback_id
		}
		return out
	}
	embed := (mode & mode_embed_fonts) != 0
	for i in 0 .. r.faces.len {
		face := r.faces[i]
		res := if i < r.res_names.len { r.res_names[i] } else { 'F${i + 1}' }
		used := if i < r.used.len { r.used[i].clone() } else { []u32{} }
		if embed {
			// Allocation order matches Blood exactly: type0, cidfont,
			// descriptor, fontfile, tounicode, cidtogidmap.
			type0_id := alloc_id(mut d)
			cidfont_id := alloc_id(mut d)
			desc_id := alloc_id(mut d)
			fontfile_id := alloc_id(mut d)
			tu_id := alloc_id(mut d)
			map_id := alloc_id(mut d)
			safe_name := font_pdf_name(face.name)
			ff_bytes := font_cached_zlib(mut r, i, face)
			ff_dict := '/Length1 ${face.raw.len} /Filter /FlateDecode'
			add_stream_obj_at(mut d, fontfile_id, ff_dict, ff_bytes, false) or {}
			tu := tounicode_cmap(face, used.clone())
			add_stream_obj_at(mut d, tu_id, '', tu, false) or {}
			mp := font_cached_cidmap(mut r, i, face, used.clone())
			add_stream_obj_at(mut d, map_id, '', mp, true) or {}
			flags_v := if face.flags == 0 { u64(32) } else { face.flags }
			stem_v := font_stem_v_for(face.name, face.stem_v)
			cap_raw := if face.cap_height == 0 {
				face.ascent * 7 / 10
			} else {
				face.cap_height
			}
			bbox0 := font_scale1000(face.bbox_xmin, face.units_per_em)
			bbox1 := font_scale1000(face.bbox_ymin, face.units_per_em)
			bbox2 := font_scale1000(face.bbox_xmax, face.units_per_em)
			bbox3 := font_scale1000(face.bbox_ymax, face.units_per_em)
			ascent_s := font_scale1000(face.ascent, face.units_per_em)
			descent_s := font_scale1000(face.descent, face.units_per_em)
			cap_s := font_scale1000(cap_raw, face.units_per_em)
			desc := '/Type /Font /Subtype /FontDescriptor /FontName /${safe_name} /Flags ${flags_v} /FontBBox [${bbox0} ${bbox1} ${bbox2} ${bbox3}] /ItalicAngle ${face.italic_angle} /Ascent ${ascent_s} /Descent ${descent_s} /CapHeight ${cap_s} /StemV ${stem_v} /FontFile2 ${fontfile_id} 0 R'
			add_obj_at(mut d, desc_id, desc) or {}
			w_str := font_widths_entry(face, used.clone())
			dw := font_default_width(face)
			mut cid := '/Type /Font /Subtype /CIDFontType2 /BaseFont /${safe_name} /CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) /Supplement 0 >> /CIDToGIDMap ${map_id} 0 R /DW ${dw}'
			if w_str.len > 0 {
				cid += w_str
			}
			cid += ' /FontDescriptor ${desc_id} 0 R'
			add_obj_at(mut d, cidfont_id, cid) or {}
			t0 := '/Type /Font /Subtype /Type0 /BaseFont /${safe_name} /Encoding /Identity-H /DescendantFonts [${cidfont_id} 0 R] /ToUnicode ${tu_id} 0 R'
			add_obj_at(mut d, type0_id, t0) or {}
			out << FontRes{
				name: res
				obj:  type0_id
			}
		} else {
			base := font_standard_basefont(face.name)
			id := add_obj(mut d, '/Type /Font /Subtype /Type1 /BaseFont /${base}')
			out << FontRes{
				name: res
				obj:  id
			}
		}
	}
	return out
}
