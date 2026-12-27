//! Page/pages/catalog/info dict builders (Blood `page.blood`).

use crate::types::PageSpec;
use crate::write::{fmt_num, pdf_string};

pub fn page_dict(spec: &PageSpec, pages_id: u64, content_id: u64) -> String {
    let mut cap = 128usize;
    cap = cap.saturating_add(spec.colorspace_extra.len().saturating_add(1));
    for f in &spec.fonts {
        cap = cap.saturating_add(f.name.len().saturating_add(24));
    }
    for im in &spec.images {
        cap = cap.saturating_add(im.name.len().saturating_add(24));
    }
    cap = cap.saturating_add(spec.annots.len().saturating_mul(24));

    let mut out = String::with_capacity(cap);
    out.push_str("/Type /Page /Parent ");
    out.push_str(&pages_id.to_string());
    out.push_str(" 0 R /MediaBox [0 0 ");
    out.push_str(&fmt_num(spec.w));
    out.push(' ');
    out.push_str(&fmt_num(spec.h));
    out.push_str("] /Contents ");
    out.push_str(&content_id.to_string());
    out.push_str(" 0 R /Resources <<");
    if !spec.colorspace_extra.is_empty() {
        out.push(' ');
        out.push_str(&spec.colorspace_extra);
    }
    if !spec.fonts.is_empty() {
        out.push_str(" /Font <<");
        for f in &spec.fonts {
            out.push_str(" /");
            out.push_str(&f.name);
            out.push(' ');
            out.push_str(&f.obj.to_string());
            out.push_str(" 0 R");
        }
        out.push_str(" >>");
    }
    if !spec.images.is_empty() {
        out.push_str(" /XObject <<");
        for im in &spec.images {
            out.push_str(" /");
            out.push_str(&im.name);
            out.push(' ');
            out.push_str(&im.obj.to_string());
            out.push_str(" 0 R");
        }
        out.push_str(" >>");
    }
    out.push_str(" >>");
    if spec.struct_parents >= 0 {
        out.push_str(" /StructParents ");
        out.push_str(&spec.struct_parents.to_string());
    }
    if spec.tabs_s {
        out.push_str(" /Tabs /S");
    }
    if !spec.annots.is_empty() {
        out.push_str(" /Annots [");
        for a in &spec.annots {
            out.push(' ');
            out.push_str(&a.to_string());
            out.push_str(" 0 R");
        }
        out.push_str(" ]");
    }
    out
}

pub fn pages_dict(kids: &[u64]) -> String {
    let mut out = String::with_capacity(32usize.saturating_add(kids.len().saturating_mul(24)));
    out.push_str("/Type /Pages /Kids [");
    for k in kids {
        out.push(' ');
        out.push_str(&k.to_string());
        out.push_str(" 0 R");
    }
    out.push_str(" ] /Count ");
    out.push_str(&kids.len().to_string());
    out
}

pub fn catalog_dict(pages_id: u64, extra: &str) -> String {
    let mut out = String::with_capacity(48usize.saturating_add(extra.len().saturating_add(1)));
    out.push_str("/Type /Catalog /Pages ");
    out.push_str(&pages_id.to_string());
    out.push_str(" 0 R");
    if !extra.is_empty() {
        out.push(' ');
        out.push_str(extra);
    }
    out
}

pub fn info_dict(title: &str, author: &str) -> String {
    let mut cap = 128usize;
    cap = cap.saturating_add(title.len().saturating_mul(4));
    cap = cap.saturating_add(author.len().saturating_mul(4));
    let mut out = String::with_capacity(cap);
    if !title.is_empty() {
        out.push_str("/Title ");
        out.push_str(&pdf_string(title));
        out.push(' ');
    }
    if !author.is_empty() {
        out.push_str("/Author ");
        out.push_str(&pdf_string(author));
        out.push(' ');
    }
    out.push_str("/Creator (gocorepdfengine) /Producer (gocorepdfengine)");
    out
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::types::{FontRes, ImageRes};

    #[test]
    fn page_dict_full_exact() {
        let mut spec = PageSpec::new(595.28, 841.89);
        spec.fonts.push(FontRes {
            name: "F1".to_string(),
            obj: 7,
        });
        spec.fonts.push(FontRes {
            name: "F2".to_string(),
            obj: 8,
        });
        spec.images.push(ImageRes {
            name: "Im1".to_string(),
            obj: 9,
        });
        spec.annots.push(11);
        spec.struct_parents = 0;
        spec.tabs_s = true;
        spec.colorspace_extra = "/ColorSpace << /DefaultRGB [/ICCBased 3 0 R] >>".to_string();
        assert_eq!(
            page_dict(&spec, 2, 5),
            "/Type /Page /Parent 2 0 R /MediaBox [0 0 595.28 841.89] /Contents 5 0 R \
             /Resources << /ColorSpace << /DefaultRGB [/ICCBased 3 0 R] >> \
             /Font << /F1 7 0 R /F2 8 0 R >> /XObject << /Im1 9 0 R >> >> \
             /StructParents 0 /Tabs /S /Annots [ 11 0 R ]"
        );
    }

    #[test]
    fn page_dict_minimal_exact() {
        let spec = PageSpec::new(100.0, 200.0);
        assert_eq!(
            page_dict(&spec, 2, 5),
            "/Type /Page /Parent 2 0 R /MediaBox [0 0 100 200] /Contents 5 0 R /Resources << >>"
        );
    }

    #[test]
    fn page_dict_optional_keys_and_number_edges() {
        let mut spec = PageSpec::new(1e30, f64::NAN);
        spec.struct_parents = 3;
        spec.annots.push(11);
        spec.annots.push(12);
        assert_eq!(
            page_dict(&spec, 2, 5),
            "/Type /Page /Parent 2 0 R /MediaBox [0 0 90000000000000000 0] /Contents 5 0 R \
             /Resources << >> /StructParents 3 /Annots [ 11 0 R 12 0 R ]"
        );
        // Negative struct_parents and tabs_s=false omit their keys (checked above
        // in the minimal case); fonts-only and images-only resources.
        let mut spec = PageSpec::new(10.0, 20.0);
        spec.fonts.push(FontRes {
            name: "F1".to_string(),
            obj: 7,
        });
        assert_eq!(
            page_dict(&spec, 2, 5),
            "/Type /Page /Parent 2 0 R /MediaBox [0 0 10 20] /Contents 5 0 R \
             /Resources << /Font << /F1 7 0 R >> >>"
        );
        let mut spec = PageSpec::new(10.0, 20.0);
        spec.images.push(ImageRes {
            name: "Im1".to_string(),
            obj: 9,
        });
        spec.tabs_s = true;
        assert_eq!(
            page_dict(&spec, 2, 5),
            "/Type /Page /Parent 2 0 R /MediaBox [0 0 10 20] /Contents 5 0 R \
             /Resources << /XObject << /Im1 9 0 R >> >> /Tabs /S"
        );
    }

    #[test]
    fn pages_catalog_info_exact() {
        assert_eq!(
            pages_dict(&[3, 4]),
            "/Type /Pages /Kids [ 3 0 R 4 0 R ] /Count 2"
        );
        assert_eq!(pages_dict(&[]), "/Type /Pages /Kids [ ] /Count 0");
        assert_eq!(catalog_dict(2, ""), "/Type /Catalog /Pages 2 0 R");
        assert_eq!(
            catalog_dict(2, "/Info 9 0 R "),
            "/Type /Catalog /Pages 2 0 R /Info 9 0 R "
        );
        assert_eq!(
            info_dict("", ""),
            "/Creator (gocorepdfengine) /Producer (gocorepdfengine)"
        );
        assert_eq!(
            info_dict("My (Title)", "Ann"),
            "/Title (My \\(Title\\)) /Author (Ann) \
             /Creator (gocorepdfengine) /Producer (gocorepdfengine)"
        );
        assert_eq!(
            info_dict("T", ""),
            "/Title (T) /Creator (gocorepdfengine) /Producer (gocorepdfengine)"
        );
        assert_eq!(
            info_dict("", "Ann"),
            "/Author (Ann) /Creator (gocorepdfengine) /Producer (gocorepdfengine)"
        );
    }

    #[test]
    fn info_dict_pdf_string_escapes() {
        // Tab, CR, backslash, parens via pdf_string; non-ASCII and control
        // characters become octal escapes.
        assert_eq!(
            info_dict("a\tb\rc\\d(e)\u{1}", "Café"),
            "/Title (a\\tb\\rc\\\\d\\(e\\)\\001) /Author (Caf\\351) \
             /Creator (gocorepdfengine) /Producer (gocorepdfengine)"
        );
    }
}
