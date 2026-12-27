module main

import compress.zlib

// Raster images for PDF XObjects (port of blood/image.blood).
// JPEG: original bytes pass through (/DCTDecode, assembler compress=false).
// PNG: only bit depth 8 and color types 0 (gray), 2 (RGB) and 6 (RGBA,
// alpha stripped) are supported; data is the unfiltered raw rows,
// filter /FlateDecode, compress=true (the assembler zlib-deflates it and
// adds /Filter /FlateDecode, so image_dict_inner omits /Filter for PNG).
// PNG chunk CRCs are NOT verified (documented limitation): chunk length
// bounds are checked, the 4 CRC bytes are skipped. Palette (3),
// gray+alpha (4), 16-bit and interlaced PNGs fail with an error.
//
// Deviations from Blood, made for V safety (Blood indexes unchecked and
// would panic on out-of-bounds in V):
// - Parser reads go through bounds-checked helpers, except in the PNG
//   IDAT copy and unfilter loops where lengths are validated upfront
//   (chunk length checked against remaining input; decompressed length
//   must equal the IHDR-derived expected size), making every index
//   provably in bounds; malformed input returns an error, never a panic.
// - PNG requires IEND (Blood accepted EOF exactly after IDAT), so every
//   proper prefix of a valid PNG is an error.
// - Decompressed PNG size is capped at 512MiB, checked with
//   overflow-checked multiplication BEFORE decompressing (Blood only
//   bounded inflate by the expected size, which huge IHDR dimensions
//   could make enormous).
// - image_dict_inner omits /Filter for an empty filter and for
//   slash-less "FlateDecode" too (Blood emitted those); strings produced
//   by these parsers ("/FlateDecode") behave exactly as in Blood.

pub struct PdfImage {
pub mut:
	w          u64
	h          u64
	colorspace string
	bpc        u64
	filter     string
	data       []u8
}

fn img_byte_at(data []u8, at int) !u8 {
	if at < 0 {
		return error('image: index ${at} out of bounds')
	}
	if at >= data.len {
		return error('image: index ${at} out of bounds (len ${data.len})')
	}
	return data[at]
}

fn img_be16_at(data []u8, at int) !u64 {
	if at < 0 {
		return error('image: index ${at} out of bounds')
	}
	if data.len - at < 2 {
		return error('image: truncated 16-bit value at ${at}')
	}
	return (u64(data[at]) << 8) | u64(data[at + 1])
}

fn img_be32_at(data []u8, at int) !u64 {
	if at < 0 {
		return error('image: index ${at} out of bounds')
	}
	if data.len - at < 4 {
		return error('image: truncated 32-bit value at ${at}')
	}
	return (u64(data[at]) << 24) | (u64(data[at + 1]) << 16) | (u64(data[at + 2]) << 8) | u64(data[at + 3])
}

fn img_mul_checked(a u64, b u64) !u64 {
	maxv := u64(0xFFFFFFFFFFFFFFFF)
	if a != 0 && b > maxv / a {
		return error('image: png size overflow')
	}
	return a * b
}

fn img_add_checked(a u64, b u64) !u64 {
	maxv := u64(0xFFFFFFFFFFFFFFFF)
	if b > maxv - a {
		return error('image: png size overflow')
	}
	return a + b
}

fn img_has_eoi(data []u8, from int) bool {
	if from < 0 {
		return false
	}
	mut j := from
	for j < data.len {
		if data.len - j < 2 {
			break
		}
		if data[j] == 0xFF && data[j + 1] == 0xD9 {
			return true
		}
		j += 1
	}
	return false
}

// image_from_jpeg parses a JPEG (SOI, SOF0-2 scan, EOI required) and
// returns its bytes unchanged with filter /DCTDecode.
pub fn image_from_jpeg(data []u8) !PdfImage {
	n := data.len
	if n < 2 {
		return error('jpeg: missing SOI marker')
	}
	if data[0] != 0xFF || data[1] != 0xD8 {
		return error('jpeg: missing SOI marker')
	}
	mut width := u64(0)
	mut height := u64(0)
	mut precision := u64(0)
	mut cs := '/DeviceRGB'
	mut found := false
	mut i := 2
	for i < n {
		if data[i] != 0xFF {
			i += 1
			continue
		}
		i += 1
		if i >= n {
			return error('jpeg: truncated marker')
		}
		mb := img_byte_at(data, i)!
		if mb == 0 || mb == 0xFF {
			i += 1
			continue
		}
		marker := int(mb)
		if marker == 192 || marker == 193 || marker == 194 {
			// SOF: need bytes i+3..i+8. Subtraction form cannot
			// overflow (i < n); requires i+8 < n.
			if n - i <= 8 {
				return error('jpeg: truncated SOF segment')
			}
			precision = u64(img_byte_at(data, i + 3)!)
			height = img_be16_at(data, i + 4)!
			width = img_be16_at(data, i + 6)!
			comps := u64(img_byte_at(data, i + 8)!)
			if precision == 0 || width == 0 || height == 0 {
				return error('jpeg: invalid SOF fields')
			}
			if comps == 1 {
				cs = '/DeviceGray'
			} else if comps == 3 {
				cs = '/DeviceRGB'
			} else if comps == 4 {
				cs = '/DeviceCMYK'
			} else {
				return error('jpeg: unsupported component count ${comps}')
			}
			if !img_has_eoi(data, i + 1) {
				return error('jpeg: missing EOI marker')
			}
			found = true
			break
		}
		if marker == 217 {
			return error('jpeg: EOI before SOF')
		}
		if marker == 218 {
			return error('jpeg: SOS before SOF')
		}
		if marker == 1 || (marker >= 208 && marker <= 215) {
			i += 1
			continue
		}
		// Segment length at i+1..i+2; i < n so subtraction is safe.
		if n - i <= 2 {
			return error('jpeg: truncated segment length')
		}
		seglen := int(img_be16_at(data, i + 1)!)
		if seglen < 2 {
			return error('jpeg: invalid segment length')
		}
		i += 1 + seglen
	}
	if !found {
		return error('jpeg: SOF marker not found')
	}
	return PdfImage{
		w:          width
		h:          height
		colorspace: cs
		bpc:        precision
		filter:     '/DCTDecode'
		data:       data.clone()
	}
}

fn img_chunk_is(data []u8, at int, a u8, b u8, c u8, d u8) bool {
	if at < 0 {
		return false
	}
	if data.len - at < 4 {
		return false
	}
	return data[at] == a && data[at + 1] == b && data[at + 2] == c && data[at + 3] == d
}

fn img_paeth(a u8, b u8, c u8) u8 {
	p := int(a) + int(b) - int(c)
	pa_raw := p - int(a)
	pb_raw := p - int(b)
	pc_raw := p - int(c)
	pa := if pa_raw < 0 { -pa_raw } else { pa_raw }
	pb := if pb_raw < 0 { -pb_raw } else { pb_raw }
	pc := if pc_raw < 0 { -pc_raw } else { pc_raw }
	if pa <= pb && pa <= pc {
		return a
	} else if pb <= pc {
		return b
	}
	return c
}

// image_from_png decodes an 8-bit gray/RGB/RGBA PNG (alpha stripped)
// to raw unfiltered rows with filter /FlateDecode.
pub fn image_from_png(data []u8) !PdfImage {
	n := data.len
	if n < 8 {
		return error('png: truncated signature')
	}
	sig := [u8(137), u8(80), u8(78), u8(71), u8(13), u8(10), u8(26), u8(10)]
	for k in 0 .. 8 {
		if data[k] != sig[k] {
			return error('png: bad signature')
		}
	}
	mut w := u64(0)
	mut h := u64(0)
	mut colortype := u64(0)
	mut cs := '/DeviceRGB'
	mut seen_ihdr := false
	mut seen_idat := false
	mut seen_iend := false
	mut idat := []u8{}
	mut pos := 8
	for pos < n && !seen_iend {
		// Chunk header: 4 length + 4 type bytes. pos < n here, so
		// the subtraction cannot overflow.
		if n - pos < 8 {
			return error('png: truncated chunk header')
		}
		clen64 := img_be32_at(data, pos)!
		remaining := n - pos
		// Chunk is 4 len + 4 type + clen data + 4 CRC. Subtraction
		// form: never add clen to pos before this check.
		if remaining < 12 {
			return error('png: truncated chunk')
		}
		if clen64 > u64(remaining - 12) {
			return error('png: chunk length exceeds input')
		}
		clen := int(clen64)
		// Now in bounds: type at pos+4..pos+7, data at
		// pos+8..pos+8+clen, CRC at pos+8+clen..pos+11+clen.
		if img_chunk_is(data, pos + 4, u8(73), u8(72), u8(68), u8(82)) {
			// IHDR
			if clen != 13 {
				return error('png: bad IHDR length ${clen}')
			}
			w = img_be32_at(data, pos + 8)!
			h = img_be32_at(data, pos + 12)!
			bitdepth := u64(img_byte_at(data, pos + 16)!)
			colortype = u64(img_byte_at(data, pos + 17)!)
			compression := u64(img_byte_at(data, pos + 18)!)
			filter_method := u64(img_byte_at(data, pos + 19)!)
			interlace := u64(img_byte_at(data, pos + 20)!)
			if w == 0 || h == 0 || w > u64(16777216) || h > u64(16777216) {
				return error('png: invalid dimensions ${w}x${h}')
			}
			if bitdepth != 8 || compression != 0 || filter_method != 0 || interlace != 0 {
				return error('png: unsupported IHDR (bitdepth ${bitdepth}, compression ${compression}, filter ${filter_method}, interlace ${interlace})')
			}
			if colortype == 0 {
				cs = '/DeviceGray'
			} else if colortype == 2 || colortype == 6 {
				cs = '/DeviceRGB'
			} else {
				return error('png: unsupported color type ${colortype}')
			}
			seen_ihdr = true
		} else if img_chunk_is(data, pos + 4, u8(73), u8(68), u8(65), u8(84)) {
			// IDAT
			if !seen_ihdr {
				return error('png: IDAT before IHDR')
			}
			seen_idat = true
			// Bounds were validated above: pos+8+clen <= n-4, so this
			// slice is in bounds; bulk-append beats a helper call per byte.
			idat << data[pos + 8..pos + 8 + clen]
		} else if img_chunk_is(data, pos + 4, u8(73), u8(69), u8(78), u8(68)) {
			// IEND
			seen_iend = true
		}
		// CRC bytes are skipped without verification (Blood
		// limitation); their presence was bounds-checked above.
		pos += 12 + clen
	}
	if !seen_ihdr || !seen_idat || !seen_iend {
		return error('png: missing IHDR/IDAT/IEND (ihdr=${seen_ihdr} idat=${seen_idat} iend=${seen_iend})')
	}
	bpp64 := if colortype == 0 {
		u64(1)
	} else if colortype == 2 {
		u64(3)
	} else {
		u64(4)
	}
	stride64 := img_mul_checked(w, bpp64)!
	row_bytes64 := img_add_checked(stride64, 1)!
	expected64 := img_mul_checked(h, row_bytes64)!
	// Cap BEFORE decompressing or allocating any output sized by
	// the header: a tiny crafted PNG cannot force a huge allocation.
	if expected64 > u64(512 * 1024 * 1024) {
		return error('png: decompressed size exceeds 512MiB cap')
	}
	expected := int(expected64)
	stride := int(stride64)
	bpp := int(bpp64)
	raw := zlib.decompress_bounded(idat, expected) or {
		return error('png: zlib decompress failed: ${err.msg()}')
	}
	if raw.len != expected {
		return error('png: decompressed length ${raw.len} != expected ${expected}')
	}
	// Output rows strip the alpha channel for type 6 (3 bytes/pixel);
	// every other supported type keeps its full stride.
	out_row := if colortype == 6 { int(w) * 3 } else { stride }
	mut out := []u8{len: out_row * int(h)}
	// prev holds the previous unfiltered row (all zero for row 0); row is
	// reused for every row (each pass writes all stride bytes before
	// reading any). All indexes below are provably in bounds without a
	// per-byte helper: raw.len == expected == h*(stride+1) was checked
	// above, row and prev have len stride, and idx < stride, so
	// base+1+idx < raw.len and idx-bpp < stride.
	mut prev := []u8{len: stride}
	mut row := []u8{len: stride}
	for y in 0 .. int(h) {
		base := y * (stride + 1)
		ftype := raw[base]
		if ftype > 4 {
			return error('png: invalid filter type ${ftype}')
		}
		for idx in 0 .. stride {
			filt := raw[base + 1 + idx]
			left := if idx >= bpp { row[idx - bpp] } else { u8(0) }
			up := if y > 0 { prev[idx] } else { u8(0) }
			up_left := if idx >= bpp && y > 0 { prev[idx - bpp] } else { u8(0) }
			pred := match int(ftype) {
				0 { u8(0) }
				1 { left }
				2 { up }
				3 { u8((int(left) + int(up)) / 2) }
				else { img_paeth(left, up, up_left) }
			}
			row[idx] = u8((int(filt) + int(pred)) % 256)
		}
		out_base := y * out_row
		if colortype == 6 {
			for px in 0 .. int(w) {
				src := px * 4
				dst := out_base + px * 3
				out[dst] = row[src]
				out[dst + 1] = row[src + 1]
				out[dst + 2] = row[src + 2]
			}
		} else {
			for idx in 0 .. stride {
				out[out_base + idx] = row[idx]
			}
		}
		for idx in 0 .. stride {
			prev[idx] = row[idx]
		}
	}
	return PdfImage{
		w:          w
		h:          h
		colorspace: cs
		bpc:        8
		filter:     '/FlateDecode'
		data:       out
	}
}

fn img_is_flate_filter(filter string) bool {
	return filter == '/FlateDecode' || filter == 'FlateDecode'
}

// image_dict_inner returns the XObject dict inner text (no << >>, no
// /Length). /Filter is omitted for FlateDecode images; the assembler adds it.
pub fn image_dict_inner(img PdfImage, colorspace string) string {
	cs := if colorspace == '' { img.colorspace } else { colorspace }
	mut dict := '/Type /XObject /Subtype /Image /Width ${img.w} /Height ${img.h} /ColorSpace ${cs} /BitsPerComponent ${img.bpc}'
	if img.filter.len > 0 && !img_is_flate_filter(img.filter) {
		dict += ' /Filter ${img.filter}'
	}
	return dict
}

// add_image_obj stores img as a stream object in d and returns its id.
pub fn add_image_obj(mut d PdfDoc, img PdfImage, colorspace string) u64 {
	dict := image_dict_inner(img, colorspace)
	compress := img_is_flate_filter(img.filter)
	// No clone here: img is by value, so img.data shares the caller's
	// backing array, but add_stream_obj (doc.v) clones the stream on
	// store, giving the doc its own independent copy in one clone.
	// (An earlier img.data.clone() here made a redundant second copy.)
	return add_stream_obj(mut d, dict, img.data, compress)
}

// image_name returns the resource name for image object n, e.g. "Im3".
pub fn image_name(n u64) string {
	return 'Im${n}'
}

// draw_image_ops appends q/cm/Do/Q operators drawing name at (x, y) sized w x h.
pub fn draw_image_ops(content string, name string, x f64, y f64, w f64, h f64) string {
	mut out := content
	out += 'q\n'
	out += '${fmt_num(w)} 0 0 ${fmt_num(h)} ${fmt_num(x)} ${fmt_num(y)} cm\n'
	out += '/${name} Do\n'
	out += 'Q\n'
	return out
}
