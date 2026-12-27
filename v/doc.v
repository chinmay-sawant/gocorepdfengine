module main

import compress.deflate

// Fixed trailer /ID (Blood/Go): hex of sha256("gocorepdfengine") repeated.
const fixed_id_hex = 'c55c5898dcdbf0678c0f2f7a7a525a62e5912e82c8aec6f1f520e05baed0ed56c55c5898dcdbf0678c0f2f7a7a525a62e5912e82c8aec6f1f520e05baed0ed56'

pub fn new_doc(mode u64) PdfDoc {
	return PdfDoc{
		mode:    mode
		next_id: 1
	}
}

pub fn alloc_id(mut d PdfDoc) u64 {
	id := d.next_id
	d.next_id += 1
	return id
}

fn insert_obj(mut d PdfDoc, obj PdfObj) !u64 {
	for o in d.objects {
		if o.id == obj.id {
			return error('duplicate object id ${obj.id}')
		}
	}
	d.objects << obj
	if obj.id >= d.next_id {
		d.next_id = obj.id + 1
	}
	return obj.id
}

pub fn add_obj(mut d PdfDoc, dict string) u64 {
	id := alloc_id(mut d)
	// id is fresh from the allocator, cannot collide.
	d.objects << PdfObj{
		id:   id
		dict: dict
	}
	return id
}

pub fn add_obj_at(mut d PdfDoc, id u64, dict string) !u64 {
	if id == 0 {
		return error('object id 0 is invalid')
	}
	return insert_obj(mut d, PdfObj{
		id:   id
		dict: dict
	})
}

pub fn add_stream_obj(mut d PdfDoc, dict string, stream []u8, compress bool) u64 {
	id := alloc_id(mut d)
	d.objects << PdfObj{
		id:        id
		dict:      dict
		stream:    stream.clone()
		is_stream: true
		compress:  compress
	}
	return id
}

pub fn add_stream_obj_at(mut d PdfDoc, id u64, dict string, stream []u8, compress bool) !u64 {
	if id == 0 {
		return error('object id 0 is invalid')
	}
	return insert_obj(mut d, PdfObj{
		id:        id
		dict:      dict
		stream:    stream.clone()
		is_stream: true
		compress:  compress
	})
}

pub fn has_mode(d PdfDoc, mode u64) bool {
	return mode != 0 && (d.mode & mode) == mode
}

fn push_str(mut out []u8, s string) {
	out << s.bytes()
}

fn pad10(v u64) string {
	mut s := '${v}'
	for s.len < 10 {
		s = '0${s}'
	}
	return s
}

// build_pdf: assembler. Objects sorted by id, xref with 10-digit offsets,
// trailer /Size /Root /ID, startxref, %%EOF. Streams with compress=true
// are zlib-deflated here (assembler adds /Length and /Filter).
pub fn build_pdf(d PdfDoc) ![]u8 {
	// Collect ids, max id and a capacity estimate in one pass (Blood:
	// est = 1024 + sum(dict.len + stream.len + 128), plus the xref table
	// at 20 bytes per entry and the trailer). Sorting ids instead of
	// cloning d.objects avoids a deep copy of every stream per build.
	mut ids := []u64{}
	mut max_id := u64(0)
	mut est := 1024 + 256
	for o in d.objects {
		ids << o.id
		if o.id > max_id {
			max_id = o.id
		}
		est += o.dict.len + o.stream.len + 128
	}
	if max_id > 100_000_000 {
		return error('object id range too large: ${max_id}')
	}
	est += int(max_id + 1) * 21
	ids.sort()
	mut offsets := map[u64]u64{}
	mut out := []u8{}
	out.ensure_cap(est)
	push_str(mut out, '%PDF-2.0\n%')
	for _ in 0 .. 4 {
		out << u8(0x80)
	}
	push_str(mut out, '\n')
	// `used` tracks objects already emitted so duplicate ids (only
	// reachable by appending to d.objects directly) emit in their
	// original relative order, as the old clone+stable-sort did.
	mut used := []bool{len: d.objects.len}
	for oid in ids {
		mut found := false
		mut oi := 0
		for i, cand in d.objects {
			if cand.id == oid && !(used[i] or { true }) {
				oi = i
				found = true
				break
			}
		}
		if !found {
			continue
		}
		used[oi] = true
		o := d.objects[oi] or { continue }
		offsets[o.id] = u64(out.len)
		push_str(mut out, '${o.id} 0 obj\n')
		if !o.is_stream {
			push_str(mut out, '<< ${o.dict} >>\nendobj\n')
		} else {
			// Level 1 like Blood: pure-V deflate at default level 6 dominated
			// generation time on large documents. The uncompressed branch
			// aliases o.stream (read-only here); `out << data` below copies
			// the bytes into the output, so no clone is needed either way.
			data := if o.compress && o.stream.len > 0 {
				deflate.compress(o.stream, format: .zlib, level: 1)!
			} else {
				o.stream
			}
			push_str(mut out, '<< ')
			if o.dict.len > 0 {
				push_str(mut out, '${o.dict} ')
			}
			push_str(mut out, '/Length ${data.len}')
			if o.compress {
				push_str(mut out, ' /Filter /FlateDecode')
			}
			push_str(mut out, ' >>\nstream\n')
			out << data
			push_str(mut out, '\nendstream\nendobj\n')
		}
	}
	xref_off := out.len
	push_str(mut out, 'xref\n0 ${max_id + 1}\n0000000000 65535 f \n')
	for id in u64(1) .. max_id + 1 {
		off := offsets[id] or { u64(0) }
		push_str(mut out, '${pad10(off)} 00000 n \n')
	}
	push_str(mut out, 'trailer\n<< /Size ${max_id + 1} /Root ${d.catalog_id} 0 R /ID [<${fixed_id_hex}><${fixed_id_hex}>] >>\nstartxref\n${xref_off}\n%%EOF\n')
	return out
}
