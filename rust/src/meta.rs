//! XMP metadata (Blood `meta.blood`).

use crate::types::PdfDoc;
use std::time::{SystemTime, UNIX_EPOCH};

#[derive(Debug, Clone, Copy)]
pub struct XmpCfg<'a> {
    pub title: &'a str,
    pub author: &'a str,
    pub subject: &'a str,
    pub keywords: &'a str,
    pub creator: &'a str,
    pub producer: &'a str,
    pub pdfa: bool,
    pub pdfua: bool,
    pub date: &'a str,
    pub document_id: &'a str,
    pub instance_id: &'a str,
}

/// Append `s` to `out` XML-escaped, in a single pass. Unescaped runs are
/// copied in bulk; only the five special characters are replaced.
fn push_escaped(out: &mut Vec<u8>, s: &str) {
    let bytes = s.as_bytes();
    let mut run = 0usize;
    for (i, &b) in bytes.iter().enumerate() {
        let rep: &[u8] = match b {
            b'&' => b"&amp;",
            b'<' => b"&lt;",
            b'>' => b"&gt;",
            b'"' => b"&quot;",
            b'\'' => b"&apos;",
            _ => continue,
        };
        if run < i {
            out.extend_from_slice(&bytes[run..i]);
        }
        out.extend_from_slice(rep);
        run = i + 1;
    }
    if run < bytes.len() {
        out.extend_from_slice(&bytes[run..]);
    }
}

/// Append `id` escaped, with a `uuid:` prefix unless the id is empty or
/// already prefixed (Blood `uuid_prefixed` + escape).
fn push_escaped_uuid(out: &mut Vec<u8>, id: &str) {
    if id.is_empty() {
        return;
    }
    if !id.starts_with("uuid:") {
        out.extend_from_slice(b"uuid:");
    }
    push_escaped(out, id);
}

pub fn xmp_bytes(cfg: &XmpCfg) -> Vec<u8> {
    // Template + 2048-byte pad exceeds 2.8KB even with empty fields.
    let cap = 4096usize
        .saturating_add(cfg.title.len())
        .saturating_add(cfg.author.len())
        .saturating_add(cfg.subject.len())
        .saturating_add(cfg.keywords.len())
        .saturating_add(cfg.creator.len())
        .saturating_add(cfg.producer.len())
        .saturating_add(cfg.date.len().saturating_mul(3))
        .saturating_add(cfg.document_id.len())
        .saturating_add(cfg.instance_id.len());
    let mut out: Vec<u8> = Vec::with_capacity(cap);

    // BOM, xpacket begin, RDF header.
    out.extend_from_slice(&[0xEFu8, 0xBB, 0xBF]);
    out.extend_from_slice(b"<?xpacket begin=\"");
    out.extend_from_slice(&[0xEFu8, 0xBB, 0xBF]);
    out.extend_from_slice(
        b"\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n\
          <x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n\
          \x20 <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n\
          \x20   <rdf:Description rdf:about=\"\"\n\
          \x20     xmlns:xmp=\"http://ns.adobe.com/xap/1.0/\"\n\
          \x20     xmlns:dc=\"http://purl.org/dc/elements/1.1/\"\n\
          \x20     xmlns:pdf=\"http://ns.adobe.com/pdf/1.3/\"\n\
          \x20     xmlns:xmpMM=\"http://ns.adobe.com/xap/1.0/mm/\"",
    );
    if cfg.pdfa {
        out.extend_from_slice(b"\n      xmlns:pdfaid=\"http://www.aiim.org/pdfa/ns/id/\"");
    }
    if cfg.pdfua {
        out.extend_from_slice(
            b"\n      xmlns:pdfuaid=\"http://www.aiim.org/pdfua/ns/id/\"\
              \n      xmlns:pdfaExtension=\"http://www.aiim.org/pdfa/ns/extension/\"",
        );
    }
    // Date is emitted raw, as in Blood (and V/Go). Other fields are escaped.
    out.extend_from_slice(b">\n      <xmp:CreateDate>");
    out.extend_from_slice(cfg.date.as_bytes());
    out.extend_from_slice(b"</xmp:CreateDate>\n      <xmp:ModifyDate>");
    out.extend_from_slice(cfg.date.as_bytes());
    out.extend_from_slice(b"</xmp:ModifyDate>\n      <xmp:MetadataDate>");
    out.extend_from_slice(cfg.date.as_bytes());
    out.extend_from_slice(b"</xmp:MetadataDate>\n      <xmp:CreatorTool>");
    push_escaped(&mut out, cfg.creator);
    out.extend_from_slice(b"</xmp:CreatorTool>\n      <dc:format>application/pdf</dc:format>\n");

    if !cfg.title.is_empty() {
        out.extend_from_slice(
            b"      <dc:title>\n        <rdf:Alt>\n          <rdf:li xml:lang=\"x-default\">",
        );
        push_escaped(&mut out, cfg.title);
        out.extend_from_slice(b"</rdf:li>\n        </rdf:Alt>\n      </dc:title>\n");
    }
    if !cfg.author.is_empty() {
        out.extend_from_slice(b"      <dc:creator>\n        <rdf:Seq>\n          <rdf:li>");
        push_escaped(&mut out, cfg.author);
        out.extend_from_slice(b"</rdf:li>\n        </rdf:Seq>\n      </dc:creator>\n");
    }
    if !cfg.subject.is_empty() {
        out.extend_from_slice(
            b"      <dc:description>\n        <rdf:Alt>\n          <rdf:li xml:lang=\"x-default\">",
        );
        push_escaped(&mut out, cfg.subject);
        out.extend_from_slice(b"</rdf:li>\n        </rdf:Alt>\n      </dc:description>\n");
    }
    if !cfg.keywords.is_empty() {
        out.extend_from_slice(b"      <pdf:Keywords>");
        push_escaped(&mut out, cfg.keywords);
        out.extend_from_slice(b"</pdf:Keywords>\n");
    }

    out.extend_from_slice(b"      <pdf:Producer>");
    push_escaped(&mut out, cfg.producer);
    out.extend_from_slice(b"</pdf:Producer>\n      <xmpMM:DocumentID>");
    push_escaped_uuid(&mut out, cfg.document_id);
    out.extend_from_slice(b"</xmpMM:DocumentID>\n      <xmpMM:InstanceID>");
    push_escaped_uuid(&mut out, cfg.instance_id);
    out.extend_from_slice(b"</xmpMM:InstanceID>\n");

    if cfg.pdfa {
        out.extend_from_slice(
            b"      <pdfaid:part>4</pdfaid:part>\n      <pdfaid:rev>2020</pdfaid:rev>\n",
        );
    }
    if cfg.pdfua {
        out.extend_from_slice(
            b"      <pdfuaid:part>2</pdfuaid:part>\n\
              \x20     <pdfuaid:rev>2024</pdfuaid:rev>\n\
              \x20     <pdfaExtension:schemas>\n\
              \x20       <rdf:Bag>\n\
              \x20         <rdf:li rdf:parseType=\"Resource\">\n\
              \x20           <pdfaExtension:namespaceURI>http://www.aiim.org/pdfua/ns/id/</pdfaExtension:namespaceURI>\n\
              \x20           <pdfaExtension:prefix>pdfuaid</pdfaExtension:prefix>\n\
              \x20           <pdfaExtension:property>\n\
              \x20             <rdf:Seq>\n\
              \x20               <rdf:li rdf:parseType=\"Resource\">\n\
              \x20                 <pdfaExtension:name>part</pdfaExtension:name>\n\
              \x20                 <pdfaExtension:valueType>Integer</pdfaExtension:valueType>\n\
              \x20                 <pdfaExtension:category>internal</pdfaExtension:category>\n\
              \x20                 <pdfaExtension:description>Part of PDF UA standard</pdfaExtension:description>\n\
              \x20               </rdf:li>\n\
              \x20               <rdf:li rdf:parseType=\"Resource\">\n\
              \x20                 <pdfaExtension:name>rev</pdfaExtension:name>\n\
              \x20                 <pdfaExtension:valueType>Integer</pdfaExtension:valueType>\n\
              \x20                 <pdfaExtension:category>internal</pdfaExtension:category>\n\
              \x20                 <pdfaExtension:description>Revision of PDF UA standard</pdfaExtension:description>\n\
              \x20               </rdf:li>\n\
              \x20             </rdf:Seq>\n\
              \x20           </pdfaExtension:property>\n\
              \x20         </rdf:li>\n\
              \x20       </rdf:Bag>\n\
              \x20     </pdfaExtension:schemas>\n",
        );
    }

    out.extend_from_slice(b"    </rdf:Description>\n  </rdf:RDF>\n</x:xmpmeta>\n");

    // 2048 bytes of padding: 80 spaces + '\n' repeating, truncated. Push the
    // 81-byte line in bulk (25 lines + 23 spaces) instead of byte by byte.
    let mut pad_line = [b' '; 81];
    pad_line[80] = b'\n';
    let mut remaining = 2048usize;
    while remaining >= pad_line.len() {
        out.extend_from_slice(&pad_line);
        remaining -= pad_line.len();
    }
    if remaining != 0 {
        out.extend_from_slice(&pad_line[..remaining]);
    }

    out.extend_from_slice(b"<?xpacket end=\"w\"?>");
    out
}

pub fn add_xmp_obj(doc: &mut PdfDoc, cfg: &XmpCfg) -> u64 {
    doc.add_stream_obj("/Type /Metadata /Subtype /XML", &xmp_bytes(cfg), false)
}

/// Format unix seconds (UTC) as `YYYY-MM-DDTHH:MM:SSZ` using the
/// civil-from-days algorithm (Howard Hinnant). `i128` keeps the era
/// arithmetic overflow-free for any `i64` second count.
fn iso8601_from_unix_seconds(secs: i128) -> String {
    let days = secs.div_euclid(86400);
    let secs_of_day = secs.rem_euclid(86400);
    let hour = secs_of_day / 3600;
    let minute = (secs_of_day % 3600) / 60;
    let second = secs_of_day % 60;

    let z = days + 719468;
    let era = z.div_euclid(146097);
    let doe = z - era * 146097; // [0, 146096]
    let yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365; // [0, 399]
    let mut year = yoe + era * 400;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100); // [0, 365]
    let mp = (5 * doy + 2) / 153; // [0, 11]
    let day = doy - (153 * mp + 2) / 5 + 1; // [1, 31]
    let month = if mp < 10 { mp + 3 } else { mp - 9 }; // [1, 12]
    if month <= 2 {
        year += 1;
    }

    format!("{year:04}-{month:02}-{day:02}T{hour:02}:{minute:02}:{second:02}Z")
}

pub fn now_iso8601() -> String {
    let secs: i128 = match SystemTime::now().duration_since(UNIX_EPOCH) {
        Ok(d) => i128::from(d.as_secs()),
        Err(e) => {
            let d = e.duration();
            let s = i128::from(d.as_secs());
            if d.subsec_nanos() > 0 {
                -s - 1
            } else {
                -s
            }
        }
    };
    iso8601_from_unix_seconds(secs)
}

fn splitmix_next(state: &mut u64) -> u64 {
    *state = state.wrapping_add(0x9E37_79B9_7F4A_7C15);
    let mut z = *state;
    z = (z ^ (z >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
    z = (z ^ (z >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
    z ^ (z >> 31)
}

pub fn uuid_from(seed: u64) -> String {
    let mut state = seed;
    let a0 = splitmix_next(&mut state);
    let b0 = splitmix_next(&mut state);
    let a = (a0 & !0x0000_0000_0000_F000u64) | 0x0000_0000_0000_4000u64;
    let b = (b0 & !0xC000_0000_0000_0000u64) | 0x8000_0000_0000_0000u64;
    format!(
        "{:08x}-{:04x}-{:04x}-{:04x}-{:012x}",
        a >> 32,
        (a >> 16) & 0xFFFF,
        a & 0xFFFF,
        b >> 48,
        b & 0xFFFF_FFFF_FFFF
    )
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::doc::build_pdf;
    use crate::types::MODE_PDF20;

    fn sample_cfg(pdfa: bool, pdfua: bool) -> XmpCfg<'static> {
        XmpCfg {
            title: "A & B",
            author: "Jane Doe",
            subject: "Quarterly",
            keywords: "alpha, beta",
            creator: "Creator & Co",
            producer: "Producer > X",
            pdfa,
            pdfua,
            date: "2026-01-02T03:04:05Z",
            document_id: "11111111-2222-4333-8444-555555555555",
            instance_id: "aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee",
        }
    }

    fn contains(hay: &[u8], needle: &str) -> bool {
        let n = needle.as_bytes();
        if n.is_empty() {
            return true;
        }
        if n.len() > hay.len() {
            return false;
        }
        hay.windows(n.len()).any(|w| w == n)
    }

    fn check_common(bs: &[u8]) {
        assert_eq!(&bs[..3], &[0xEFu8, 0xBB, 0xBF]);
        assert!(contains(
            bs,
            "<?xpacket begin=\"\u{feff}\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>"
        ));
        assert!(contains(bs, "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">"));
        assert!(contains(bs, "<dc:format>application/pdf</dc:format>"));
        assert!(contains(
            bs,
            "<xmp:CreateDate>2026-01-02T03:04:05Z</xmp:CreateDate>"
        ));
        assert!(contains(
            bs,
            "<xmp:ModifyDate>2026-01-02T03:04:05Z</xmp:ModifyDate>"
        ));
        assert!(contains(
            bs,
            "<xmp:MetadataDate>2026-01-02T03:04:05Z</xmp:MetadataDate>"
        ));
        assert!(contains(bs, "A &amp; B"));
        assert!(contains(bs, "Creator &amp; Co"));
        assert!(contains(bs, "Producer &gt; X"));
        assert!(contains(
            bs,
            "<xmpMM:DocumentID>uuid:11111111-2222-4333-8444-555555555555</xmpMM:DocumentID>"
        ));
        assert!(contains(
            bs,
            "<xmpMM:InstanceID>uuid:aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee</xmpMM:InstanceID>"
        ));
        assert!(contains(bs, "<?xpacket end=\"w\"?>"));
        assert!(bs.ends_with(b"<?xpacket end=\"w\"?>"));
    }

    #[test]
    fn flag_combos_match_blood_lengths() {
        let bs = xmp_bytes(&sample_cfg(true, false));
        assert_eq!(bs.len(), 3572);
        check_common(&bs);
        assert!(contains(
            &bs,
            "xmlns:pdfaid=\"http://www.aiim.org/pdfa/ns/id/\""
        ));
        assert!(contains(&bs, "<pdfaid:part>4</pdfaid:part>"));
        assert!(contains(&bs, "<pdfaid:rev>2020</pdfaid:rev>"));
        assert!(!contains(&bs, "pdfuaid:part"));
        assert!(!contains(&bs, "pdfaExtension:schemas"));
        assert!(!contains(&bs, "xmlns:pdfuaid"));

        let bs = xmp_bytes(&sample_cfg(false, true));
        assert_eq!(bs.len(), 4881);
        check_common(&bs);
        assert!(contains(
            &bs,
            "xmlns:pdfuaid=\"http://www.aiim.org/pdfua/ns/id/\""
        ));
        assert!(contains(
            &bs,
            "xmlns:pdfaExtension=\"http://www.aiim.org/pdfa/ns/extension/\""
        ));
        assert!(contains(&bs, "<pdfuaid:part>2</pdfuaid:part>"));
        assert!(contains(&bs, "<pdfuaid:rev>2024</pdfuaid:rev>"));
        assert!(contains(&bs, "<pdfaExtension:schemas>"));
        assert!(contains(
            &bs,
            "<pdfaExtension:name>part</pdfaExtension:name>"
        ));
        assert!(contains(
            &bs,
            "<pdfaExtension:name>rev</pdfaExtension:name>"
        ));
        assert!(!contains(&bs, "<pdfaid:part>"));
        assert!(!contains(&bs, "xmlns:pdfaid"));

        let bs = xmp_bytes(&sample_cfg(true, true));
        assert_eq!(bs.len(), 5005);
        check_common(&bs);
        assert!(contains(&bs, "<pdfaid:part>4</pdfaid:part>"));
        assert!(contains(&bs, "<pdfuaid:part>2</pdfuaid:part>"));

        let bs = xmp_bytes(&sample_cfg(false, false));
        assert_eq!(bs.len(), 3448);
        check_common(&bs);
        assert!(!contains(&bs, "pdfaid:part"));
        assert!(!contains(&bs, "pdfuaid:part"));
        assert!(!contains(&bs, "pdfaExtension:schemas"));
        assert!(!contains(&bs, "xmlns:pdfaid"));
        assert!(!contains(&bs, "xmlns:pdfuaid"));
    }

    #[test]
    fn escapes_all_five_chars_in_title() {
        let mut cfg = sample_cfg(false, false);
        cfg.title = "A & <B> \"q\" 'a'";
        cfg.creator = "<C>&\"'";
        let bs = xmp_bytes(&cfg);
        assert!(contains(
            &bs,
            "A &amp; &lt;B&gt; &quot;q&quot; &apos;a&apos;"
        ));
        assert!(!contains(&bs, "<B>"));
        assert!(contains(&bs, "&lt;C&gt;&amp;&quot;&apos;"));

        // Unprefixed ids gain uuid: and are escaped.
        let mut cfg = sample_cfg(false, false);
        cfg.document_id = "x&y";
        let bs = xmp_bytes(&cfg);
        assert!(contains(
            &bs,
            "<xmpMM:DocumentID>uuid:x&amp;y</xmpMM:DocumentID>"
        ));
    }

    #[test]
    fn empty_fields_do_not_panic() {
        let cfg = XmpCfg {
            title: "",
            author: "",
            subject: "",
            keywords: "",
            creator: "gocorepdfengine",
            producer: "gocorepdfengine",
            pdfa: false,
            pdfua: false,
            date: "2026-01-02T03:04:05Z",
            document_id: "uuid:11111111-2222-4333-8444-555555555555",
            instance_id: "uuid:aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee",
        };
        let bs = xmp_bytes(&cfg);
        assert!(!contains(&bs, "<dc:title>"));
        assert!(!contains(&bs, "<dc:creator>"));
        assert!(!contains(&bs, "<dc:description>"));
        assert!(!contains(&bs, "<pdf:Keywords>"));
        assert!(contains(
            &bs,
            "<xmp:CreatorTool>gocorepdfengine</xmp:CreatorTool>"
        ));
        assert!(contains(
            &bs,
            "<pdf:Producer>gocorepdfengine</pdf:Producer>"
        ));
        assert!(contains(
            &bs,
            "<xmpMM:DocumentID>uuid:11111111-2222-4333-8444-555555555555</xmpMM:DocumentID>"
        ));
        assert!(!contains(&bs, "uuid:uuid:"));

        let empty = XmpCfg {
            title: "",
            author: "",
            subject: "",
            keywords: "",
            creator: "",
            producer: "",
            pdfa: false,
            pdfua: false,
            date: "",
            document_id: "",
            instance_id: "",
        };
        let bs = xmp_bytes(&empty);
        assert!(!bs.is_empty());
        assert_eq!(&bs[..3], &[0xEFu8, 0xBB, 0xBF]);
        assert!(contains(&bs, "<xmp:CreateDate></xmp:CreateDate>"));
        assert!(contains(&bs, "<xmpMM:DocumentID></xmpMM:DocumentID>"));
        assert!(contains(&bs, "<xmpMM:InstanceID></xmpMM:InstanceID>"));
    }

    #[test]
    fn uuid_from_seed42_golden() {
        let u = uuid_from(42);
        assert_eq!(u, "bdd73226-2feb-4e95-a8ef-e333b266f103");
        assert_eq!(u.len(), 36);
        assert_eq!(u, uuid_from(42));
        assert_ne!(u, uuid_from(43));
        let b = u.as_bytes();
        assert_eq!(b[8], b'-');
        assert_eq!(b[13], b'-');
        assert_eq!(b[14], b'4');
        assert_eq!(b[18], b'-');
        assert!(matches!(b[19], b'8' | b'9' | b'a' | b'b'));
    }

    #[test]
    fn now_iso8601_shape() {
        let s = now_iso8601();
        assert_eq!(s.len(), 20);
        assert!(s.ends_with('Z'));
        let b = s.as_bytes();
        assert_eq!(b[4], b'-');
        assert_eq!(b[7], b'-');
        assert_eq!(b[10], b'T');
        assert_eq!(b[13], b':');
        assert_eq!(b[16], b':');
        for (i, &c) in b.iter().enumerate() {
            if matches!(i, 4 | 7 | 10 | 13 | 16 | 19) {
                continue;
            }
            assert!(c.is_ascii_digit(), "byte {i} is not a digit");
        }
    }

    #[test]
    fn iso8601_conversion_known_values() {
        assert_eq!(iso8601_from_unix_seconds(0), "1970-01-01T00:00:00Z");
        assert_eq!(iso8601_from_unix_seconds(-1), "1969-12-31T23:59:59Z");
        assert_eq!(
            iso8601_from_unix_seconds(951_782_400),
            "2000-02-29T00:00:00Z"
        );
        assert_eq!(
            iso8601_from_unix_seconds(1_767_323_045),
            "2026-01-02T03:04:05Z"
        );
    }

    #[test]
    fn add_xmp_obj_into_doc_and_build() {
        let cfg = sample_cfg(true, false);
        let mut doc = PdfDoc::new(MODE_PDF20);
        let id = add_xmp_obj(&mut doc, &cfg);
        assert_eq!(id, 1);
        assert_eq!(doc.objects.len(), 1);
        let obj = &doc.objects[0];
        assert_eq!(obj.id, 1);
        assert!(obj.is_stream);
        assert!(!obj.compress);
        assert!(obj.dict.contains("/Type /Metadata"));
        assert!(obj.dict.contains("/Subtype /XML"));
        assert_eq!(obj.stream.len(), 3572);
        assert_eq!(obj.stream, xmp_bytes(&cfg));

        let pdf = build_pdf(&doc).unwrap();
        assert!(contains(&pdf, "/Type /Metadata"));
        assert!(contains(&pdf, "/Subtype /XML"));
        assert!(contains(&pdf, "id=\"W5M0MpCehiHzreSzNTczkc9d\""));
        assert!(contains(&pdf, "<?xpacket end=\"w\"?>"));
        assert!(!contains(&pdf, "/Filter /FlateDecode"));
    }
}
