//! Optional product features (Blood `extra.blood`).

use crate::types::{PdfDoc, Rect};
use crate::write::{fmt_num, pdf_string};

#[derive(Debug, Clone, Default)]
pub struct Bookmark {
    pub title: String,
    pub page_id: u64,
    pub y: f64,
}

fn candidates_valid(doc: &PdfDoc, candidates: &[u64]) -> bool {
    for (i, &cid) in candidates.iter().enumerate() {
        if cid == 0 {
            return false;
        }
        if candidates[..i].contains(&cid) {
            return false;
        }
        if doc.objects.iter().any(|o| o.id == cid) {
            return false;
        }
    }
    true
}

pub fn add_outline(doc: &mut PdfDoc, items: &[Bookmark]) -> u64 {
    if items.is_empty() {
        return 0;
    }
    let n = items.len();
    let count = match u64::try_from(n).ok().and_then(|v| v.checked_add(1)) {
        Some(v) => v,
        None => return 0,
    };
    // Pre-validate the ids alloc_id would hand out (root first, then every
    // item) BEFORE writing any object, so a hand-built doc whose next_id
    // trails existing objects (or wraps past u64::MAX) fails cleanly with
    // no partial outline. `checked_add(count)` also guarantees the final
    // alloc_id increment cannot overflow.
    let start = doc.next_id;
    if start == 0 || start.checked_add(count).is_none() {
        return 0;
    }
    let mut candidates: Vec<u64> = Vec::with_capacity(n + 1);
    for offset in 0..count {
        match start.checked_add(offset) {
            Some(id) => candidates.push(id),
            None => return 0,
        }
    }
    if !candidates_valid(doc, &candidates) {
        return 0;
    }

    let orig_len = doc.objects.len();
    let root_id = doc.alloc_id();
    let mut ids: Vec<u64> = Vec::with_capacity(n);
    for _ in 0..n {
        ids.push(doc.alloc_id());
    }
    let (first_id, last_id) = match (ids.first(), ids.last()) {
        (Some(&f), Some(&l)) => (f, l),
        _ => {
            doc.objects.truncate(orig_len);
            return 0;
        }
    };
    let root_dict = format!("/Type /Outlines /Count {n} /First {first_id} 0 R /Last {last_id} 0 R");
    if doc.add_obj_at(root_id, &root_dict).is_err() {
        doc.objects.truncate(orig_len);
        return 0;
    }
    for (i, item) in items.iter().enumerate() {
        let mut dict = format!("/Title {} /Parent {root_id} 0 R", pdf_string(&item.title));
        if i > 0 {
            if let Some(&prev_id) = ids.get(i - 1) {
                dict.push_str(&format!(" /Prev {prev_id} 0 R"));
            }
        }
        if i + 1 < n {
            if let Some(&next_id) = ids.get(i + 1) {
                dict.push_str(&format!(" /Next {next_id} 0 R"));
            }
        }
        dict.push_str(&format!(
            " /Dest [{} 0 R /XYZ 0 {} null]",
            item.page_id,
            fmt_num(item.y)
        ));
        let item_id = match ids.get(i) {
            Some(&id) => id,
            None => {
                doc.objects.truncate(orig_len);
                return 0;
            }
        };
        if doc.add_obj_at(item_id, &dict).is_err() {
            doc.objects.truncate(orig_len);
            return 0;
        }
    }
    root_id
}

pub fn outline_catalog_extra(root_id: u64) -> String {
    // Blood-exact: trailing space, no leading space.
    if root_id > 0 {
        format!("/Outlines {root_id} 0 R ")
    } else {
        String::new()
    }
}

pub fn add_link_annot(doc: &mut PdfDoc, _page_id: u64, r: Rect, uri: &str) -> u64 {
    // Blood-exact: _page_id is unused and there is no /P entry.
    let candidate = doc.next_id;
    if candidate == 0 || candidate == u64::MAX {
        return 0;
    }
    if doc.objects.iter().any(|o| o.id == candidate) {
        return 0;
    }
    let x1 = fmt_num(r.x);
    let y1 = fmt_num(r.y);
    let x2 = fmt_num(r.x + r.w);
    let y2 = fmt_num(r.y + r.h);
    let dict = format!(
        "/Type /Annot /Subtype /Link /Rect [{x1} {y1} {x2} {y2}] /Border [0 0 0] \
         /A << /S /URI /URI {} >>",
        pdf_string(uri)
    );
    doc.add_obj_at(candidate, &dict).unwrap_or_default()
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::types::MODE_PDF20;

    fn dict_of(doc: &PdfDoc, id: u64) -> String {
        doc.objects
            .iter()
            .find(|o| o.id == id)
            .expect("object present")
            .dict
            .clone()
    }

    #[test]
    fn empty_outline_returns_zero() {
        let mut doc = PdfDoc::new(MODE_PDF20);
        assert_eq!(add_outline(&mut doc, &[]), 0);
        assert!(doc.objects.is_empty());
        assert_eq!(outline_catalog_extra(0), "");
    }

    #[test]
    fn outline_three_bookmarks_exact_dicts() {
        let mut doc = PdfDoc::new(MODE_PDF20);
        let items = vec![
            Bookmark {
                title: "Chapter (One)".to_string(),
                page_id: 10,
                y: 700.0,
            },
            Bookmark {
                title: "A \\ B".to_string(),
                page_id: 11,
                y: 650.5,
            },
            Bookmark {
                title: "Chapter Three".to_string(),
                page_id: 12,
                y: 600.25,
            },
        ];
        let before: Vec<(String, u64, f64)> = items
            .iter()
            .map(|b| (b.title.clone(), b.page_id, b.y))
            .collect();
        let root = add_outline(&mut doc, &items);
        assert_eq!(root, 1);
        assert_eq!(outline_catalog_extra(root), "/Outlines 1 0 R ");
        assert_eq!(doc.objects.len(), 4);
        assert_eq!(
            dict_of(&doc, 1),
            "/Type /Outlines /Count 3 /First 2 0 R /Last 4 0 R"
        );
        assert_eq!(
            dict_of(&doc, 2),
            "/Title (Chapter \\(One\\)) /Parent 1 0 R /Next 3 0 R \
             /Dest [10 0 R /XYZ 0 700 null]"
        );
        assert_eq!(
            dict_of(&doc, 3),
            "/Title (A \\\\ B) /Parent 1 0 R /Prev 2 0 R /Next 4 0 R \
             /Dest [11 0 R /XYZ 0 650.5 null]"
        );
        assert_eq!(
            dict_of(&doc, 4),
            "/Title (Chapter Three) /Parent 1 0 R /Prev 3 0 R \
             /Dest [12 0 R /XYZ 0 600.25 null]"
        );
        // Borrowed items are never mutated.
        let after: Vec<(String, u64, f64)> = items
            .iter()
            .map(|b| (b.title.clone(), b.page_id, b.y))
            .collect();
        assert_eq!(before, after);
    }

    #[test]
    fn outline_catalog_extra_zero_vs_root() {
        assert_eq!(outline_catalog_extra(0), "");
        assert_eq!(outline_catalog_extra(1), "/Outlines 1 0 R ");
        assert_eq!(outline_catalog_extra(42), "/Outlines 42 0 R ");
    }

    #[test]
    fn link_annot_rect_and_uri_escaping() {
        let mut doc = PdfDoc::new(MODE_PDF20);
        let r = Rect {
            x: 10.0,
            y: 20.0,
            w: 100.0,
            h: 30.0,
        };
        let id = add_link_annot(&mut doc, 7, r, "https://example.com/a(b)\\c");
        assert_eq!(id, 1);
        assert_eq!(doc.objects.len(), 1);
        assert_eq!(
            dict_of(&doc, 1),
            "/Type /Annot /Subtype /Link /Rect [10 20 110 50] /Border [0 0 0] \
             /A << /S /URI /URI (https://example.com/a\\(b\\)\\\\c) >>"
        );
        // Blood-exact: page_id is unused (no /P), even when 0.
        let r2 = Rect {
            x: 0.5,
            y: 0.25,
            w: 1.5,
            h: 2.0,
        };
        let id2 = add_link_annot(&mut doc, 0, r2, "https://example.com/");
        assert_eq!(id2, 2);
        assert_eq!(
            dict_of(&doc, 2),
            "/Type /Annot /Subtype /Link /Rect [0.5 0.25 2 2.25] /Border [0 0 0] \
             /A << /S /URI /URI (https://example.com/) >>"
        );
        assert!(!dict_of(&doc, 1).contains("/P "));
        assert!(!dict_of(&doc, 2).contains("/P "));
    }

    #[test]
    fn outline_collision_no_partial_and_recovers() {
        let mut doc = PdfDoc::new(MODE_PDF20);
        let existing = doc.add_obj("/Type /Page");
        assert_eq!(existing, 1);
        // Hand-set next_id trailing the existing object.
        doc.next_id = 1;
        let items = vec![
            Bookmark {
                title: "One".to_string(),
                page_id: 1,
                y: 700.0,
            },
            Bookmark {
                title: "Two".to_string(),
                page_id: 1,
                y: 600.0,
            },
        ];
        assert_eq!(add_outline(&mut doc, &items), 0);
        assert_eq!(doc.objects.len(), 1);
        assert_eq!(dict_of(&doc, 1), "/Type /Page");
        assert!(!doc.objects.iter().any(|o| o.dict.contains("/Outlines")));

        // Recovery cycle: fixing next_id lets the same call succeed and
        // leaves the pre-existing object untouched.
        doc.next_id = 2;
        let root = add_outline(&mut doc, &items);
        assert_eq!(root, 2);
        assert_eq!(doc.objects.len(), 4);
        assert_eq!(dict_of(&doc, 1), "/Type /Page");
        assert_eq!(
            dict_of(&doc, 2),
            "/Type /Outlines /Count 2 /First 3 0 R /Last 4 0 R"
        );
    }

    #[test]
    fn outline_wrap_and_zero_next_id_return_zero() {
        let items = vec![Bookmark {
            title: "One".to_string(),
            page_id: 1,
            y: 700.0,
        }];
        let mut doc = PdfDoc::new(MODE_PDF20);
        doc.next_id = u64::MAX;
        assert_eq!(add_outline(&mut doc, &items), 0);
        assert!(doc.objects.is_empty());

        let mut doc = PdfDoc::new(MODE_PDF20);
        doc.next_id = u64::MAX - 1;
        assert_eq!(add_outline(&mut doc, &items), 0);
        assert!(doc.objects.is_empty());

        let mut doc = PdfDoc::new(MODE_PDF20);
        doc.next_id = 0;
        assert_eq!(add_outline(&mut doc, &items), 0);
        assert!(doc.objects.is_empty());
    }

    #[test]
    fn outline_repeated_calls_chain_has_no_cycle() {
        let mut doc = PdfDoc::new(MODE_PDF20);
        let items = vec![
            Bookmark {
                title: "One".to_string(),
                page_id: 10,
                y: 700.0,
            },
            Bookmark {
                title: "Two".to_string(),
                page_id: 11,
                y: 650.0,
            },
        ];
        let root1 = add_outline(&mut doc, &items);
        let root2 = add_outline(&mut doc, &items);
        assert_eq!(root1, 1);
        assert_eq!(root2, 4);
        assert_eq!(doc.objects.len(), 6);
        // First chain: 2 -> 3 terminates (3 has no /Next); walk Prev back.
        assert!(!dict_of(&doc, 3).contains("/Next"));
        assert!(!dict_of(&doc, 2).contains("/Prev"));
        // Second chain is independent and also terminates.
        assert_eq!(
            dict_of(&doc, 4),
            "/Type /Outlines /Count 2 /First 5 0 R /Last 6 0 R"
        );
        assert!(!dict_of(&doc, 6).contains("/Next"));
        assert!(!dict_of(&doc, 5).contains("/Prev"));
        assert!(dict_of(&doc, 5).contains("/Parent 4 0 R"));
        assert!(dict_of(&doc, 6).contains("/Parent 4 0 R"));
    }
}
