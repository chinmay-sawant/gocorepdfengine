//! Document shell + assembler (Blood `doc.blood`).

use crate::types::{CoreError, PdfDoc, PdfObj, Result};
use flate2::write::ZlibEncoder;
use flate2::Compression;
use std::borrow::Cow;
use std::io::Write;

// Fixed trailer /ID (Blood/Go: hex of sha256("gocorepdfengine") repeated).
const FIXED_ID_HEX: &str = "c55c5898dcdbf0678c0f2f7a7a525a62e5912e82c8aec6f1f520e05baed0ed56c55c5898dcdbf0678c0f2f7a7a525a62e5912e82c8aec6f1f520e05baed0ed56";

impl PdfDoc {
    pub fn new(mode: u32) -> Self {
        PdfDoc {
            mode,
            next_id: 1,
            catalog_id: 0,
            pages_id: 0,
            objects: Vec::new(),
        }
    }

    pub fn alloc_id(&mut self) -> u64 {
        let id = self.next_id;
        // Saturate at u64::MAX instead of wrapping/panicking (debug builds
        // panic on overflow; a hand-set or exhausted next_id must degrade
        // to duplicate-id rejection downstream, never a crash).
        self.next_id = self.next_id.saturating_add(1);
        id
    }

    fn insert_obj(&mut self, obj: PdfObj) -> Result<u64> {
        if obj.id == 0 {
            return Err(CoreError::InvalidArgument(
                "object id 0 is invalid".to_string(),
            ));
        }
        if self.objects.iter().any(|o| o.id == obj.id) {
            return Err(CoreError::InvalidArgument(format!(
                "duplicate object id {}",
                obj.id
            )));
        }
        let id = obj.id;
        self.objects.push(obj);
        if id >= self.next_id {
            self.next_id = id.saturating_add(1);
        }
        Ok(id)
    }

    pub fn add_obj(&mut self, dict: &str) -> u64 {
        let id = self.alloc_id();
        self.objects.push(PdfObj {
            id,
            dict: dict.to_string(),
            stream: Vec::new(),
            is_stream: false,
            compress: false,
        });
        id
    }

    pub fn add_obj_at(&mut self, id: u64, dict: &str) -> Result<u64> {
        self.insert_obj(PdfObj {
            id,
            dict: dict.to_string(),
            stream: Vec::new(),
            is_stream: false,
            compress: false,
        })
    }

    pub fn add_stream_obj(&mut self, dict: &str, stream: &[u8], compress: bool) -> u64 {
        let id = self.alloc_id();
        self.objects.push(PdfObj {
            id,
            dict: dict.to_string(),
            stream: stream.to_vec(),
            is_stream: true,
            compress,
        });
        id
    }

    pub fn add_stream_obj_at(
        &mut self,
        id: u64,
        dict: &str,
        stream: &[u8],
        compress: bool,
    ) -> Result<u64> {
        self.insert_obj(PdfObj {
            id,
            dict: dict.to_string(),
            stream: stream.to_vec(),
            is_stream: true,
            compress,
        })
    }

    pub fn has_mode(&self, mode: u32) -> bool {
        mode != 0 && (self.mode & mode) == mode
    }
}

fn deflate_level1(data: &[u8]) -> Result<Vec<u8>> {
    // NOTE: pre-sizing this Vec to the input length was measured much
    // slower (retail bench ~31 ms vs ~17 ms per 100 docs, interleaved
    // A/B): large fresh allocations per stream cost more than the
    // encoder buffer's regrowth. Keep Vec::new().
    let mut enc = ZlibEncoder::new(Vec::new(), Compression::fast());
    enc.write_all(data)?;
    Ok(enc.finish()?)
}

/// Assembler: objects sorted by id, xref with 10-digit offsets, trailer
/// `/Size`, `/Root <catalog_id>`, fixed `/ID`, `startxref`, `%%EOF`.
/// Streams with `compress=true` are zlib-deflated at level 1 here.
/// Capacity is estimated up front (Blood `Bytes.with_capacity` pattern).
pub fn build_pdf(d: &PdfDoc) -> Result<Vec<u8>> {
    // Sorted object indices by id (single pass; duplicates keep input order).
    let mut order: Vec<usize> = (0..d.objects.len()).collect();
    order.sort_by_key(|&i| d.objects[i].id);
    let max_id = order.iter().map(|&i| d.objects[i].id).max().unwrap_or(0);
    if max_id > 100_000_000 {
        return Err(CoreError::Range(format!(
            "object id range too large: {max_id}"
        )));
    }
    // Reject id 0 and duplicate ids: direct `objects.push` callers (render/
    // engine/bench structure objects) bypass insert_obj's checks, and the
    // xref pass below assumes strictly increasing unique ids (entry 0 is
    // the mandatory free entry). Sorted order makes this a linear scan.
    let mut prev_id: Option<u64> = None;
    for &i in &order {
        let id = d.objects[i].id;
        if id == 0 {
            return Err(CoreError::InvalidArgument(
                "object id 0 is invalid".to_string(),
            ));
        }
        if prev_id == Some(id) {
            return Err(CoreError::InvalidArgument(format!(
                "duplicate object id {id}"
            )));
        }
        prev_id = Some(id);
    }
    let mut est: usize = 1024 + 256;
    for o in &d.objects {
        est = est
            .saturating_add(o.dict.len())
            .saturating_add(o.stream.len())
            .saturating_add(128);
    }
    est = est.saturating_add((max_id as usize + 1) * 21);
    let mut out: Vec<u8> = Vec::with_capacity(est);
    out.extend_from_slice(b"%PDF-2.0\n%");
    out.extend_from_slice(&[0x80u8; 4]);
    out.push(b'\n');
    // (offset, id) in sorted order for the xref pass.
    let mut offsets: Vec<(u64, usize)> = Vec::with_capacity(order.len());
    for &oi in &order {
        let o = &d.objects[oi];
        offsets.push((o.id, out.len()));
        out.extend_from_slice(format!("{} 0 obj\n", o.id).as_bytes());
        if !o.is_stream {
            out.extend_from_slice(b"<< ");
            out.extend_from_slice(o.dict.as_bytes());
            out.extend_from_slice(b" >>\nendobj\n");
        } else {
            // Borrow uncompressed streams (incl. pre-compressed font files):
            // cloning here would copy e.g. ~99 KB per font per document
            // straight into a throwaway Vec before the extend below.
            let data: Cow<'_, [u8]> = if o.compress && !o.stream.is_empty() {
                Cow::Owned(deflate_level1(&o.stream)?)
            } else {
                Cow::Borrowed(&o.stream)
            };
            out.extend_from_slice(b"<< ");
            if !o.dict.is_empty() {
                out.extend_from_slice(o.dict.as_bytes());
                out.push(b' ');
            }
            out.extend_from_slice(format!("/Length {}", data.len()).as_bytes());
            if o.compress {
                out.extend_from_slice(b" /Filter /FlateDecode");
            }
            out.extend_from_slice(b" >>\nstream\n");
            out.extend_from_slice(&data);
            out.extend_from_slice(b"\nendstream\nendobj\n");
        }
    }
    let xref_off = out.len();
    out.extend_from_slice(format!("xref\n0 {}\n0000000000 65535 f \n", max_id + 1).as_bytes());
    let mut next_id: u64 = 1;
    for &(id, off) in &offsets {
        while next_id < id {
            out.extend_from_slice(b"0000000000 65535 f \n");
            next_id += 1;
        }
        out.extend_from_slice(format!("{off:010} 00000 n \n").as_bytes());
        next_id += 1;
    }
    while next_id <= max_id {
        out.extend_from_slice(b"0000000000 65535 f \n");
        next_id += 1;
    }
    out.extend_from_slice(
        format!(
            "trailer\n<< /Size {} /Root {} 0 R /ID [<{}><{}>] >>\nstartxref\n{}\n%%EOF\n",
            max_id + 1,
            d.catalog_id,
            FIXED_ID_HEX,
            FIXED_ID_HEX,
            xref_off
        )
        .as_bytes(),
    );
    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::types::{CoreError, MODE_PDF20};

    #[test]
    fn doc_assembler() {
        let mut d = PdfDoc::new(MODE_PDF20);
        let catalog = d.alloc_id();
        let pages = d.alloc_id();
        let page = d.alloc_id();
        let content = d.alloc_id();
        d.catalog_id = catalog;
        d.pages_id = pages;
        // Insert out of order on purpose.
        d.add_obj_at(
            page,
            "/Type /Page /Parent 2 0 R /MediaBox [0 0 595.28 841.89] /Contents 4 0 R /Resources << >>",
        )
        .unwrap();
        d.add_obj_at(catalog, "/Type /Catalog /Pages 2 0 R")
            .unwrap();
        d.add_stream_obj_at(content, "", b"BT /F1 24 Tf (hi) Tj ET", true)
            .unwrap();
        d.add_obj_at(pages, "/Type /Pages /Kids [3 0 R] /Count 1")
            .unwrap();
        assert!(matches!(
            d.add_obj_at(catalog, "/Type /Catalog"),
            Err(CoreError::InvalidArgument(_))
        ));
        let pdf = build_pdf(&d).unwrap();
        let s = String::from_utf8_lossy(&pdf);
        assert!(s.starts_with("%PDF-2.0\n"));
        assert!(s.contains("/Root 1 0 R"));
        assert!(s.contains("/Size 5"));
        assert!(s.contains("startxref"));
        assert!(s.contains("%%EOF"));
        assert!(s.contains("/Filter /FlateDecode"));
    }

    #[test]
    fn doc_assembler_uncompressed_and_empty_streams() {
        // Uncompressed streams are emitted verbatim (borrowed, not cloned);
        // an empty stream emits /Length 0, with /Filter only when the
        // object is marked compressible.
        let mut d = PdfDoc::new(MODE_PDF20);
        let catalog = d.alloc_id();
        let raw_id = d.alloc_id();
        let empty_raw_id = d.alloc_id();
        let empty_zlib_id = d.alloc_id();
        d.catalog_id = catalog;
        d.add_obj_at(catalog, "/Type /Catalog").unwrap();
        let raw = b"precompressed-bytes\x00\xff";
        d.add_stream_obj_at(raw_id, "/Length1 3", raw, false)
            .unwrap();
        d.add_stream_obj_at(empty_raw_id, "", b"", false).unwrap();
        d.add_stream_obj_at(empty_zlib_id, "", b"", true).unwrap();
        let pdf = build_pdf(&d).unwrap();
        let text = String::from_utf8_lossy(&pdf);
        assert!(text.contains("/Length1 3 /Length 21"));
        assert!(pdf.windows(raw.len()).any(|w| w == raw));
        // Empty raw stream: Length 0 and no FlateDecode before next object;
        // empty compressible stream: Length 0 with FlateDecode.
        assert_eq!(text.matches("/Length 0").count(), 2);
        let zlib_pos = text.find(&format!("{empty_zlib_id} 0 obj")).unwrap();
        assert!(text[zlib_pos..].contains("/Length 0 /Filter /FlateDecode"));
        let raw_pos = text.find(&format!("{empty_raw_id} 0 obj")).unwrap();
        let segment = &text[raw_pos..zlib_pos];
        assert!(segment.contains("/Length 0"));
        assert!(!segment.contains("/Filter"));
    }

    #[test]
    fn alloc_id_saturates_at_max_no_panic() {
        // Debug builds panic on `next_id += 1` at u64::MAX; allocation must
        // saturate instead (duplicates are rejected downstream).
        let mut d = PdfDoc::new(MODE_PDF20);
        d.next_id = u64::MAX;
        assert_eq!(d.alloc_id(), u64::MAX);
        assert_eq!(d.alloc_id(), u64::MAX);
        assert_eq!(d.next_id, u64::MAX);
        // insert_obj at MAX must not overflow on id + 1 either.
        let mut d2 = PdfDoc::new(MODE_PDF20);
        d2.add_obj_at(u64::MAX, "/X").unwrap();
        assert_eq!(d2.next_id, u64::MAX);
    }

    #[test]
    fn build_pdf_rejects_zero_duplicate_and_huge_ids() {
        // Id 0 via direct push (bypassing insert checks) is an error, not a
        // corrupt xref.
        let mut d = PdfDoc::new(MODE_PDF20);
        d.objects.push(PdfObj {
            id: 0,
            dict: "/Type /Catalog".to_string(),
            stream: Vec::new(),
            is_stream: false,
            compress: false,
        });
        assert!(matches!(build_pdf(&d), Err(CoreError::InvalidArgument(_))));

        // Duplicate ids via direct push likewise.
        let mut d = PdfDoc::new(MODE_PDF20);
        for _ in 0..2 {
            d.objects.push(PdfObj {
                id: 5,
                dict: "/X".to_string(),
                stream: Vec::new(),
                is_stream: false,
                compress: false,
            });
        }
        assert!(matches!(build_pdf(&d), Err(CoreError::InvalidArgument(_))));

        // Over-cap ids error with Range before any huge xref loop/alloc.
        for big in [100_000_001u64, u64::MAX] {
            let mut d = PdfDoc::new(MODE_PDF20);
            d.objects.push(PdfObj {
                id: 1,
                dict: "/Type /Catalog".to_string(),
                stream: Vec::new(),
                is_stream: false,
                compress: false,
            });
            d.objects.push(PdfObj {
                id: big,
                dict: "/X".to_string(),
                stream: Vec::new(),
                is_stream: false,
                compress: false,
            });
            assert!(
                matches!(build_pdf(&d), Err(CoreError::Range(_))),
                "id {big}"
            );
        }
    }
}
