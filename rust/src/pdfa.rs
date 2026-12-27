//! PDF/A-4 OutputIntent + colorspace helpers (Blood `pdfa.blood`).

use crate::types::PdfDoc;

pub fn add_output_intent_obj(doc: &mut PdfDoc, icc_id: u64) -> u64 {
    doc.add_obj(&format!(
        "/Type /OutputIntent /S /GTS_PDFA1 /OutputConditionIdentifier (sRGB IEC61966-2.1) /RegistryName (http://www.color.org) /Info (sRGB IEC61966-2.1) /DestOutputProfile {icc_id} 0 R"
    ))
}

pub fn output_intents_entry(oi: u64) -> String {
    format!("/OutputIntents [{oi} 0 R] ")
}

pub fn page_colorspace_extra(srgb: u64, gray: u64) -> String {
    format!(
        "/ColorSpace << /DefaultRGB [/ICCBased {srgb} 0 R] /DefaultGray [/ICCBased {gray} 0 R] >>"
    )
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::color::{add_gray_obj, add_srgb_obj};
    use crate::doc::build_pdf;
    use crate::types::MODE_PDFA4;

    #[test]
    fn output_intent_object() {
        let mut d = PdfDoc::new(2);
        let oi = add_output_intent_obj(&mut d, 9);
        assert_eq!(oi, 1);
        assert_eq!(d.objects.len(), 1);
        let dict = d.objects[0].dict.clone();
        assert!(dict.contains("/Type /OutputIntent"));
        assert!(dict.contains("/S /GTS_PDFA1"));
        assert!(dict.contains("/OutputConditionIdentifier (sRGB IEC61966-2.1)"));
        assert!(dict.contains("/RegistryName (http://www.color.org)"));
        assert!(dict.contains("/Info (sRGB IEC61966-2.1)"));
        assert!(dict.contains("/DestOutputProfile 9 0 R"));
        assert_eq!(
            dict,
            "/Type /OutputIntent /S /GTS_PDFA1 /OutputConditionIdentifier (sRGB IEC61966-2.1) /RegistryName (http://www.color.org) /Info (sRGB IEC61966-2.1) /DestOutputProfile 9 0 R"
        );
        assert_eq!(output_intents_entry(oi), "/OutputIntents [1 0 R] ");
        assert_eq!(
            page_colorspace_extra(3, 4),
            "/ColorSpace << /DefaultRGB [/ICCBased 3 0 R] /DefaultGray [/ICCBased 4 0 R] >>"
        );
    }

    #[test]
    fn dict_strings_exact() {
        assert_eq!(output_intents_entry(42), "/OutputIntents [42 0 R] ");
        assert_eq!(output_intents_entry(0), "/OutputIntents [0 0 R] ");
        assert_eq!(
            page_colorspace_extra(1, 2),
            "/ColorSpace << /DefaultRGB [/ICCBased 1 0 R] /DefaultGray [/ICCBased 2 0 R] >>"
        );
        assert_eq!(
            page_colorspace_extra(10, 20),
            "/ColorSpace << /DefaultRGB [/ICCBased 10 0 R] /DefaultGray [/ICCBased 20 0 R] >>"
        );
    }

    #[test]
    fn output_intent_in_real_doc_and_build_pdf() {
        let mut d = PdfDoc::new(MODE_PDFA4);
        let catalog = d.alloc_id();
        d.catalog_id = catalog;
        let srgb = add_srgb_obj(&mut d);
        let gray = add_gray_obj(&mut d);
        let oi = add_output_intent_obj(&mut d, srgb);
        assert_eq!((srgb, gray, oi), (2, 3, 4));
        assert_eq!(output_intents_entry(oi), "/OutputIntents [4 0 R] ");
        assert_eq!(
            page_colorspace_extra(srgb, gray),
            "/ColorSpace << /DefaultRGB [/ICCBased 2 0 R] /DefaultGray [/ICCBased 3 0 R] >>"
        );
        let pdf = build_pdf(&d).unwrap();
        let s = String::from_utf8_lossy(&pdf);
        assert!(s.contains("/Type /OutputIntent"));
        assert!(s.contains("/DestOutputProfile 2 0 R"));
        assert!(s.contains("/Filter /FlateDecode"));
    }
}
