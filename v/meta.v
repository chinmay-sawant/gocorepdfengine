module main

import time

pub struct XmpCfg {
pub:
	title       string
	author      string
	subject     string
	keywords    string
	creator     string
	producer    string
	pdfa        bool
	pdfua       bool
	date        string
	document_id string
	instance_id string
}

// xmp_push_str appends s by index (s[i] is a u8), avoiding the
// .bytes() array copy the old loop allocated per literal segment.
fn xmp_push_str(mut out []u8, s string) {
	for i in 0 .. s.len {
		out << s[i]
	}
}

// xmp_push_escaped appends s XML-escaped in a single pass. This is
// byte-identical to the old chained replaces (& first, then < > " '):
// emitted entities are never rescanned in either version. The old
// code allocated an escaped string per field (8 fields, 5 replace
// scans each) and then interpolated it into a temp string.
fn xmp_push_escaped(mut out []u8, s string) {
	for i in 0 .. s.len {
		c := s[i]
		if c == `&` {
			xmp_push_str(mut out, '&amp;')
		} else if c == `<` {
			xmp_push_str(mut out, '&lt;')
		} else if c == `>` {
			xmp_push_str(mut out, '&gt;')
		} else if c == `"` {
			xmp_push_str(mut out, '&quot;')
		} else if c == `'` {
			xmp_push_str(mut out, '&apos;')
		} else {
			out << c
		}
	}
}

// xmp_push_uuid appends id escaped, with a 'uuid:' prefix unless the
// id is empty or already prefixed (the old uuid_prefixed + escape;
// the prefix contains no chars that need escaping).
fn xmp_push_uuid(mut out []u8, id string) {
	if id == '' {
		return
	}
	if !id.starts_with('uuid:') {
		xmp_push_str(mut out, 'uuid:')
	}
	xmp_push_escaped(mut out, id)
}

// xmp_bytes: XMP packet stream bytes (BOM + xpacket + RDF + 2048B padding).
// Fields are pushed (escaped where the old code escaped) segment by
// segment instead of interpolated temp strings; cfg.date stays raw,
// exactly as before. Output is byte-identical (pinned by checksum
// asserts in meta_test.v). The []u8 appends are amortized, so the
// packet build is linear, not quadratic.
pub fn xmp_bytes(cfg XmpCfg) []u8 {
	mut out := []u8{}
	out.ensure_cap(4096 + cfg.title.len + cfg.author.len + cfg.subject.len + cfg.keywords.len +
		cfg.creator.len + cfg.producer.len + cfg.date.len * 3 + cfg.document_id.len +
		cfg.instance_id.len)
	out << u8(0xEF)
	out << u8(0xBB)
	out << u8(0xBF)
	xmp_push_str(mut out, '<?xpacket begin="')
	out << u8(0xEF)
	out << u8(0xBB)
	out << u8(0xBF)
	xmp_push_str(mut out, '" id="W5M0MpCehiHzreSzNTczkc9d"?>\n')
	xmp_push_str(mut out, '<x:xmpmeta xmlns:x="adobe:ns:meta/">\n')
	xmp_push_str(mut out, '  <rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#">\n')
	xmp_push_str(mut out, '    <rdf:Description rdf:about=""\n')
	xmp_push_str(mut out, '      xmlns:xmp="http://ns.adobe.com/xap/1.0/"\n')
	xmp_push_str(mut out, '      xmlns:dc="http://purl.org/dc/elements/1.1/"\n')
	xmp_push_str(mut out, '      xmlns:pdf="http://ns.adobe.com/pdf/1.3/"\n')
	xmp_push_str(mut out, '      xmlns:xmpMM="http://ns.adobe.com/xap/1.0/mm/"')
	if cfg.pdfa {
		xmp_push_str(mut out, '\n      xmlns:pdfaid="http://www.aiim.org/pdfa/ns/id/"')
	}
	if cfg.pdfua {
		xmp_push_str(mut out, '\n      xmlns:pdfuaid="http://www.aiim.org/pdfua/ns/id/"')
		xmp_push_str(mut out, '\n      xmlns:pdfaExtension="http://www.aiim.org/pdfa/ns/extension/"')
	}
	xmp_push_str(mut out, '>\n')
	xmp_push_str(mut out, '      <xmp:CreateDate>')
	xmp_push_str(mut out, cfg.date)
	xmp_push_str(mut out, '</xmp:CreateDate>\n')
	xmp_push_str(mut out, '      <xmp:ModifyDate>')
	xmp_push_str(mut out, cfg.date)
	xmp_push_str(mut out, '</xmp:ModifyDate>\n')
	xmp_push_str(mut out, '      <xmp:MetadataDate>')
	xmp_push_str(mut out, cfg.date)
	xmp_push_str(mut out, '</xmp:MetadataDate>\n')
	xmp_push_str(mut out, '      <xmp:CreatorTool>')
	xmp_push_escaped(mut out, cfg.creator)
	xmp_push_str(mut out, '</xmp:CreatorTool>\n')
	xmp_push_str(mut out, '      <dc:format>application/pdf</dc:format>\n')
	if cfg.title.len > 0 {
		xmp_push_str(mut out, '      <dc:title>\n')
		xmp_push_str(mut out, '        <rdf:Alt>\n')
		xmp_push_str(mut out, '          <rdf:li xml:lang="x-default">')
		xmp_push_escaped(mut out, cfg.title)
		xmp_push_str(mut out, '</rdf:li>\n')
		xmp_push_str(mut out, '        </rdf:Alt>\n')
		xmp_push_str(mut out, '      </dc:title>\n')
	}
	if cfg.author.len > 0 {
		xmp_push_str(mut out, '      <dc:creator>\n')
		xmp_push_str(mut out, '        <rdf:Seq>\n')
		xmp_push_str(mut out, '          <rdf:li>')
		xmp_push_escaped(mut out, cfg.author)
		xmp_push_str(mut out, '</rdf:li>\n')
		xmp_push_str(mut out, '        </rdf:Seq>\n')
		xmp_push_str(mut out, '      </dc:creator>\n')
	}
	if cfg.subject.len > 0 {
		xmp_push_str(mut out, '      <dc:description>\n')
		xmp_push_str(mut out, '        <rdf:Alt>\n')
		xmp_push_str(mut out, '          <rdf:li xml:lang="x-default">')
		xmp_push_escaped(mut out, cfg.subject)
		xmp_push_str(mut out, '</rdf:li>\n')
		xmp_push_str(mut out, '        </rdf:Alt>\n')
		xmp_push_str(mut out, '      </dc:description>\n')
	}
	if cfg.keywords.len > 0 {
		xmp_push_str(mut out, '      <pdf:Keywords>')
		xmp_push_escaped(mut out, cfg.keywords)
		xmp_push_str(mut out, '</pdf:Keywords>\n')
	}
	xmp_push_str(mut out, '      <pdf:Producer>')
	xmp_push_escaped(mut out, cfg.producer)
	xmp_push_str(mut out, '</pdf:Producer>\n')
	xmp_push_str(mut out, '      <xmpMM:DocumentID>')
	xmp_push_uuid(mut out, cfg.document_id)
	xmp_push_str(mut out, '</xmpMM:DocumentID>\n')
	xmp_push_str(mut out, '      <xmpMM:InstanceID>')
	xmp_push_uuid(mut out, cfg.instance_id)
	xmp_push_str(mut out, '</xmpMM:InstanceID>\n')
	if cfg.pdfa {
		xmp_push_str(mut out, '      <pdfaid:part>4</pdfaid:part>\n')
		xmp_push_str(mut out, '      <pdfaid:rev>2020</pdfaid:rev>\n')
	}
	if cfg.pdfua {
		xmp_push_str(mut out, '      <pdfuaid:part>2</pdfuaid:part>\n')
		xmp_push_str(mut out, '      <pdfuaid:rev>2024</pdfuaid:rev>\n')
		xmp_push_str(mut out, '      <pdfaExtension:schemas>\n')
		xmp_push_str(mut out, '        <rdf:Bag>\n')
		xmp_push_str(mut out, '          <rdf:li rdf:parseType="Resource">\n')
		xmp_push_str(mut out, '            <pdfaExtension:namespaceURI>http://www.aiim.org/pdfua/ns/id/</pdfaExtension:namespaceURI>\n')
		xmp_push_str(mut out, '            <pdfaExtension:prefix>pdfuaid</pdfaExtension:prefix>\n')
		xmp_push_str(mut out, '            <pdfaExtension:property>\n')
		xmp_push_str(mut out, '              <rdf:Seq>\n')
		xmp_push_str(mut out, '                <rdf:li rdf:parseType="Resource">\n')
		xmp_push_str(mut out, '                  <pdfaExtension:name>part</pdfaExtension:name>\n')
		xmp_push_str(mut out, '                  <pdfaExtension:valueType>Integer</pdfaExtension:valueType>\n')
		xmp_push_str(mut out, '                  <pdfaExtension:category>internal</pdfaExtension:category>\n')
		xmp_push_str(mut out, '                  <pdfaExtension:description>Part of PDF UA standard</pdfaExtension:description>\n')
		xmp_push_str(mut out, '                </rdf:li>\n')
		xmp_push_str(mut out, '                <rdf:li rdf:parseType="Resource">\n')
		xmp_push_str(mut out, '                  <pdfaExtension:name>rev</pdfaExtension:name>\n')
		xmp_push_str(mut out, '                  <pdfaExtension:valueType>Integer</pdfaExtension:valueType>\n')
		xmp_push_str(mut out, '                  <pdfaExtension:category>internal</pdfaExtension:category>\n')
		xmp_push_str(mut out, '                  <pdfaExtension:description>Revision of PDF UA standard</pdfaExtension:description>\n')
		xmp_push_str(mut out, '                </rdf:li>\n')
		xmp_push_str(mut out, '              </rdf:Seq>\n')
		xmp_push_str(mut out, '            </pdfaExtension:property>\n')
		xmp_push_str(mut out, '          </rdf:li>\n')
		xmp_push_str(mut out, '        </rdf:Bag>\n')
		xmp_push_str(mut out, '      </pdfaExtension:schemas>\n')
	}
	xmp_push_str(mut out, '    </rdf:Description>\n')
	xmp_push_str(mut out, '  </rdf:RDF>\n')
	xmp_push_str(mut out, '</x:xmpmeta>\n')
	pad_start := out.len
	for out.len < pad_start + 2048 {
		for _ in 0 .. 80 {
			out << u8(32)
		}
		out << u8(10)
	}
	out = out[..pad_start + 2048]
	xmp_push_str(mut out, '<?xpacket end="w"?>')
	return out
}

// add_xmp_obj: add the uncompressed /Type /Metadata /Subtype /XML stream.
pub fn add_xmp_obj(mut d PdfDoc, cfg XmpCfg) u64 {
	return add_stream_obj(mut d, '/Type /Metadata /Subtype /XML', xmp_bytes(cfg), false)
}

fn pad_num(v int, width int) string {
	mut s := '${v}'
	for s.len < width {
		s = '0${s}'
	}
	return s
}

// now_iso8601: current UTC time as YYYY-MM-DDTHH:MM:SSZ.
pub fn now_iso8601() string {
	t := time.utc()
	return '${pad_num(t.year, 4)}-${pad_num(t.month, 2)}-${pad_num(t.day, 2)}T${pad_num(t.hour, 2)}:${pad_num(t.minute, 2)}:${pad_num(t.second, 2)}Z'
}

fn splitmix_next(state u64) (u64, u64) {
	s := state + 0x9E3779B97F4A7C15
	z1 := (s ^ (s >> 30)) * 0xBF58476D1CE4E5B9
	z2 := (z1 ^ (z1 >> 27)) * 0x94D049BB133111EB
	return s, z2 ^ (z2 >> 31)
}

// uuid_from: deterministic bare UUID (splitmix64, v4/variant bits set).
pub fn uuid_from(seed u64) string {
	s1, a0 := splitmix_next(seed)
	_, b0 := splitmix_next(s1)
	a := (a0 & ~u64(0x000000000000F000)) | u64(0x0000000000004000)
	b := (b0 & ~u64(0xC000000000000000)) | u64(0x8000000000000000)
	return '${a >> 32:08x}-${(a >> 16) & 0xFFFF:04x}-${a & 0xFFFF:04x}-${b >> 48:04x}-${b & 0xFFFFFFFFFFFF:012x}'
}
