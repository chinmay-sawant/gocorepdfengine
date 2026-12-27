//! PDF/UA-2 structure tree (Blood `structure.blood`).

use crate::types::{PdfDoc, PdfObj};
use crate::write::pdf_string;

#[derive(Debug, Clone, Default)]
pub struct StructElem {
    pub ty: String,
    pub parent: u64,
    pub kid_refs: Vec<u64>,
    pub mcids: Vec<u64>,
    pub objrs: Vec<u64>,
    pub page_id: u64,
    pub page_index: i64,
    pub alt: String,
    pub title: String,
}

/// Caps from the V port (`v/structure.v`): page and MCID values are
/// caller-controlled, and these signatures return plain ids with no error
/// channel. Above the caps, allocation is a no-op returning 0 and element
/// storage skips ParentTree recording, instead of growing vectors without
/// bound on inputs such as page_index 1e9.
const MAX_STRUCT_PAGE_INDEX: u64 = 1_000_000;
const MAX_STRUCT_MCID: u64 = 1_000_000;

#[derive(Debug, Clone, Default)]
pub struct StructManager {
    pub enabled: bool,
    pub ns_id: u64,
    pub root_id: u64,
    pub pt_id: u64,
    pub doc_id: u64,
    pub next_id: u64,
    pub elems: Vec<StructElem>,
    pub elem_ids: Vec<u64>,
    pub page_mcids: Vec<Vec<u64>>,
    pub page_elems: Vec<Vec<u64>>,
}

pub fn new_struct_manager(enabled: bool, doc: &mut PdfDoc) -> StructManager {
    let (ns_id, root_id, pt_id, doc_id) = if enabled {
        let ns_id = doc.alloc_id();
        let root_id = doc.alloc_id();
        let pt_id = doc.alloc_id();
        let doc_id = doc.alloc_id();
        (ns_id, root_id, pt_id, doc_id)
    } else {
        (0, 0, 0, 0)
    };
    StructManager {
        enabled,
        ns_id,
        root_id,
        pt_id,
        doc_id,
        next_id: doc.next_id,
        elems: Vec::new(),
        elem_ids: Vec::new(),
        page_mcids: Vec::new(),
        page_elems: Vec::new(),
    }
}

pub fn new_elem(ty: &str, parent: u64) -> StructElem {
    StructElem {
        ty: ty.to_string(),
        parent,
        kid_refs: Vec::new(),
        mcids: Vec::new(),
        objrs: Vec::new(),
        page_id: 0,
        page_index: -1,
        alt: String::new(),
        title: String::new(),
    }
}

/// Append a decimal u64 to `s` without allocating (linear-time building).
/// Hand-rolled digits into a stack buffer: `write!`'s fmt machinery is
/// pure overhead per ref in the ParentTree/elem dicts.
fn push_u64_dec(s: &mut String, value: u64) {
    if value == 0 {
        s.push('0');
        return;
    }
    let mut buf = [0u8; 20];
    let mut i = buf.len();
    let mut v = value;
    while v > 0 {
        i -= 1;
        buf[i] = b'0' + (v % 10) as u8;
        v /= 10;
    }
    // Digits are ASCII by construction; the fallback is unreachable.
    if let Ok(digits) = std::str::from_utf8(&buf[i..]) {
        s.push_str(digits);
    }
}

/// Append `<id> 0 R` to `s` without allocating.
fn push_ref(s: &mut String, id: u64) {
    push_u64_dec(s, id);
    s.push_str(" 0 R");
}

/// Grow page_mcids/page_elems in lockstep so `page` exists. Returns false
/// without growing when `page` is over the cap.
fn grow_page_vecs(m: &mut StructManager, page: u64) -> bool {
    if page > MAX_STRUCT_PAGE_INDEX {
        return false;
    }
    let Ok(page_sz) = usize::try_from(page) else {
        return false;
    };
    let Some(want) = page_sz.checked_add(1) else {
        return false;
    };
    while m.page_mcids.len() < want {
        m.page_mcids.push(Vec::new());
    }
    while m.page_elems.len() < want {
        m.page_elems.push(Vec::new());
    }
    true
}

/// Extend `page`'s slots up to and including `mcid`, filling mcids with
/// their index and elems with doc_id (Blood `ensure_mcid_slot`). Returns
/// false without growing when `mcid` or `page` is over its cap.
fn ensure_mcid_slot(m: &mut StructManager, page: u64, mcid: u64) -> bool {
    if mcid > MAX_STRUCT_MCID {
        return false;
    }
    if !grow_page_vecs(m, page) {
        return false;
    }
    let Ok(page_sz) = usize::try_from(page) else {
        return false;
    };
    let Ok(mcid_sz) = usize::try_from(mcid) else {
        return false;
    };
    if let Some(mcids) = m.page_mcids.get_mut(page_sz) {
        while mcids.len() <= mcid_sz {
            let Ok(n) = u64::try_from(mcids.len()) else {
                break;
            };
            mcids.push(n);
        }
    } else {
        return false;
    }
    let doc_id = m.doc_id;
    if let Some(elems) = m.page_elems.get_mut(page_sz) {
        while elems.len() <= mcid_sz {
            elems.push(doc_id);
        }
    } else {
        return false;
    }
    true
}

impl StructManager {
    /// Next per-page MCID counting from 0, recorded against the Document
    /// elem until `add_element` claims the slot. Disabled managers,
    /// page indexes over the cap, and pages whose next MCID would exceed
    /// the cap return 0 without growing the MCID slots.
    pub fn alloc_mcid(&mut self, page_index: u64) -> u64 {
        if !self.enabled {
            return 0;
        }
        if !grow_page_vecs(self, page_index) {
            return 0;
        }
        let Ok(page_sz) = usize::try_from(page_index) else {
            return 0;
        };
        let cur_len = self.page_mcids.get(page_sz).map_or(0, Vec::len);
        let Ok(mcid) = u64::try_from(cur_len) else {
            return 0;
        };
        if mcid > MAX_STRUCT_MCID {
            return 0;
        }
        if let Some(mcids) = self.page_mcids.get_mut(page_sz) {
            mcids.push(mcid);
        } else {
            return 0;
        }
        let doc_id = self.doc_id;
        if let Some(elems) = self.page_elems.get_mut(page_sz) {
            elems.push(doc_id);
        }
        mcid
    }

    /// Move `elem` into the manager and return its object id. The first
    /// Document elem reuses the reserved doc_id; other elems allocate from
    /// `doc`. Disabled managers store nothing and return 0. Elems whose
    /// page or MCIDs are over the caps are still stored, but their
    /// ParentTree slots are not recorded.
    pub fn add_element(&mut self, doc: &mut PdfDoc, elem: StructElem) -> u64 {
        if !self.enabled {
            return 0;
        }
        let id =
            if elem.ty == "Document" && self.doc_id != 0 && !self.elem_ids.contains(&self.doc_id) {
                self.doc_id
            } else {
                doc.alloc_id()
            };
        let page_index = elem.page_index;
        self.elems.push(elem);
        self.elem_ids.push(id);
        self.next_id = doc.next_id;
        if page_index >= 0 {
            if let Ok(page) = u64::try_from(page_index) {
                if page <= MAX_STRUCT_PAGE_INDEX {
                    let Some(elem_idx) = self.elems.len().checked_sub(1) else {
                        return id;
                    };
                    let n_mcids = self.elems.get(elem_idx).map_or(0, |e| e.mcids.len());
                    for i in 0..n_mcids {
                        let Some(mcid) = self
                            .elems
                            .get(elem_idx)
                            .and_then(|e| e.mcids.get(i).copied())
                        else {
                            break;
                        };
                        if ensure_mcid_slot(self, page, mcid) {
                            let Ok(page_sz) = usize::try_from(page) else {
                                continue;
                            };
                            let Ok(mcid_sz) = usize::try_from(mcid) else {
                                continue;
                            };
                            if let Some(slot) = self
                                .page_elems
                                .get_mut(page_sz)
                                .and_then(|v| v.get_mut(mcid_sz))
                            {
                                *slot = id;
                            }
                        }
                    }
                }
            }
        }
        id
    }

    pub fn build_structure_objects(&self) -> Vec<PdfObj> {
        if !self.enabled {
            return Vec::new();
        }
        let mut objs = Vec::with_capacity(self.elems.len().saturating_add(3));
        objs.push(PdfObj {
            id: self.ns_id,
            dict: format!(
                "/Type /Namespace /NS {}",
                pdf_string("http://iso.org/pdf2/ssn")
            ),
            stream: Vec::new(),
            is_stream: false,
            compress: false,
        });
        let mut root = String::with_capacity(96);
        root.push_str("/Type /StructTreeRoot /K ");
        push_ref(&mut root, self.doc_id);
        root.push_str(" /ParentTree ");
        push_ref(&mut root, self.pt_id);
        root.push_str(" /Namespaces [");
        push_ref(&mut root, self.ns_id);
        root.push(']');
        objs.push(PdfObj {
            id: self.root_id,
            dict: root,
            stream: Vec::new(),
            is_stream: false,
            compress: false,
        });
        objs.push(PdfObj {
            id: self.pt_id,
            dict: self.parent_tree_dict(),
            stream: Vec::new(),
            is_stream: false,
            compress: false,
        });
        for (elem, id) in self.elems.iter().zip(self.elem_ids.iter()) {
            objs.push(PdfObj {
                id: *id,
                dict: elem_dict(self, elem),
                stream: Vec::new(),
                is_stream: false,
                compress: false,
            });
        }
        objs
    }

    fn parent_tree_dict(&self) -> String {
        // Saturating capacity estimate, capped so a bogus slot count cannot
        // force an absurd up-front allocation. Appends below are linear.
        let mut slots: usize = 0;
        for mcids in &self.page_mcids {
            slots = slots.saturating_add(mcids.len());
        }
        let est = slots.saturating_mul(16).saturating_add(16).min(1 << 20);
        let mut pt = String::with_capacity(est);
        pt.push_str("/Nums [");
        for (p, mcids) in self.page_mcids.iter().enumerate() {
            if mcids.is_empty() {
                continue;
            }
            pt.push(' ');
            push_u64_dec(&mut pt, u64::try_from(p).unwrap_or(u64::MAX));
            pt.push_str(" [");
            for j in 0..mcids.len() {
                let eid = self
                    .page_elems
                    .get(p)
                    .and_then(|v| v.get(j))
                    .copied()
                    .filter(|&x| x != 0)
                    .unwrap_or(self.doc_id);
                pt.push(' ');
                push_ref(&mut pt, eid);
            }
            pt.push_str(" ]");
        }
        pt.push_str(" ]");
        pt
    }

    pub fn catalog_ua_extra(&self) -> String {
        if !self.enabled {
            return String::new();
        }
        let mut s = String::with_capacity(128);
        s.push_str(
            "/MarkInfo << /Marked true >> /Lang (en-US) \
             /ViewerPreferences << /DisplayDocTitle true >> /StructTreeRoot ",
        );
        push_ref(&mut s, self.root_id);
        s.push(' ');
        s
    }
}

fn elem_dict(m: &StructManager, e: &StructElem) -> String {
    let refs = e
        .mcids
        .len()
        .saturating_add(e.kid_refs.len())
        .saturating_add(e.objrs.len());
    let cap = 64usize
        .saturating_add(e.ty.len())
        .saturating_add(e.alt.len())
        .saturating_add(e.title.len())
        .saturating_add(refs.saturating_mul(24))
        .min(1 << 20);
    let mut s = String::with_capacity(cap);
    s.push_str("/Type /StructElem /S /");
    s.push_str(&e.ty);
    if e.parent > 0 {
        s.push_str(" /P ");
        push_ref(&mut s, e.parent);
    }
    if e.ty == "Document" && m.ns_id > 0 {
        s.push_str(" /NS ");
        push_ref(&mut s, m.ns_id);
    }
    if e.page_id > 0 {
        s.push_str(" /Pg ");
        push_ref(&mut s, e.page_id);
    }
    if !e.alt.is_empty() {
        s.push_str(" /Alt ");
        s.push_str(&pdf_string(&e.alt));
    }
    if !e.title.is_empty() {
        s.push_str(" /T ");
        s.push_str(&pdf_string(&e.title));
    }
    if !e.mcids.is_empty() || !e.kid_refs.is_empty() || !e.objrs.is_empty() {
        s.push_str(" /K [");
        for &mcid in &e.mcids {
            s.push(' ');
            push_u64_dec(&mut s, mcid);
        }
        for &kid in &e.kid_refs {
            s.push(' ');
            push_ref(&mut s, kid);
        }
        for &o in &e.objrs {
            s.push_str(" << /Type /OBJR /Obj ");
            push_ref(&mut s, o);
            s.push_str(" /Pg ");
            push_ref(&mut s, e.page_id);
            s.push_str(" >>");
        }
        s.push_str(" ]");
    }
    s
}

/// Blood takes only `page_index` (u64) and returns it as i64; the caller
/// gates on the manager being enabled. The Rust scaffold takes i64, so a
/// negative index (no StructParents) maps to -1 and non-negative indexes
/// pass through unchanged.
pub fn page_struct_parents(page_index: i64) -> i64 {
    if page_index < 0 {
        -1
    } else {
        page_index
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::types::{MODE_PDF20, MODE_PDFUA2};

    fn assert_parallel(m: &StructManager) {
        assert_eq!(m.elems.len(), m.elem_ids.len());
        assert_eq!(m.page_mcids.len(), m.page_elems.len());
        for (mcids, elems) in m.page_mcids.iter().zip(m.page_elems.iter()) {
            assert_eq!(mcids.len(), elems.len());
        }
    }

    #[test]
    fn disabled_manager() {
        let mut d = PdfDoc::new(MODE_PDF20);
        let mut m = new_struct_manager(false, &mut d);
        assert_eq!(m.ns_id, 0);
        assert_eq!(m.root_id, 0);
        assert_eq!(m.pt_id, 0);
        assert_eq!(m.doc_id, 0);
        assert_eq!(m.next_id, 1);
        assert_eq!(m.alloc_mcid(0), 0);
        assert_eq!(m.alloc_mcid(9_999_999), 0);
        assert!(m.page_mcids.is_empty());
        assert!(m.page_elems.is_empty());
        assert_eq!(m.add_element(&mut d, new_elem("Document", 0)), 0);
        assert!(m.elems.is_empty());
        assert!(m.elem_ids.is_empty());
        assert_eq!(d.next_id, 1);
        assert_eq!(m.next_id, 1);
        assert!(m.build_structure_objects().is_empty());
        assert_eq!(m.catalog_ua_extra(), "");
        assert_parallel(&m);
    }

    #[test]
    fn structure_tree_exact_dicts() {
        let mut d = PdfDoc::new(MODE_PDF20 | MODE_PDFUA2);
        let mut m = new_struct_manager(true, &mut d);
        assert_eq!(m.ns_id, 1);
        assert_eq!(m.root_id, 2);
        assert_eq!(m.pt_id, 3);
        assert_eq!(m.doc_id, 4);
        assert_eq!(m.next_id, 5);
        let page_id = 99;

        let doc_id = m.add_element(&mut d, new_elem("Document", m.root_id));
        assert_eq!(doc_id, m.doc_id);
        assert_eq!(d.next_id, 5);

        let mut p = new_elem("P", doc_id);
        p.page_id = page_id;
        p.page_index = 0;
        let mcid_p = m.alloc_mcid(0);
        assert_eq!(mcid_p, 0);
        p.mcids.push(mcid_p);
        let p_id = m.add_element(&mut d, p);
        assert_eq!(p_id, 5);

        let tbl_id = m.add_element(&mut d, new_elem("Table", doc_id));
        assert_eq!(tbl_id, 6);
        let tr_id = m.add_element(&mut d, new_elem("TR", tbl_id));
        assert_eq!(tr_id, 7);

        let mut td = new_elem("TD", tr_id);
        td.page_id = page_id;
        td.page_index = 0;
        td.alt = "cell".to_string();
        td.title = "t".to_string();
        let mcid_td = m.alloc_mcid(0);
        assert_eq!(mcid_td, 1);
        td.mcids.push(mcid_td);
        let td_id = m.add_element(&mut d, td);
        assert_eq!(td_id, 8);

        let mut link = new_elem("Link", doc_id);
        link.page_id = page_id;
        link.page_index = 0;
        let mcid_link = m.alloc_mcid(0);
        assert_eq!(mcid_link, 2);
        link.mcids.push(mcid_link);
        link.objrs.push(77);
        let link_id = m.add_element(&mut d, link);
        assert_eq!(link_id, 9);

        m.elems[0].kid_refs.push(p_id);
        m.elems[0].kid_refs.push(tbl_id);
        m.elems[0].kid_refs.push(link_id);
        m.elems[2].kid_refs.push(tr_id);
        m.elems[3].kid_refs.push(td_id);

        assert_eq!(m.page_mcids[0], vec![0, 1, 2]);
        assert_eq!(m.page_elems[0], vec![p_id, td_id, link_id]);
        assert_eq!(m.next_id, d.next_id);
        assert_eq!(d.next_id, 10);
        assert_parallel(&m);

        let objs = m.build_structure_objects();
        assert_eq!(objs.len(), 9);
        for o in &objs {
            assert!(o.stream.is_empty());
            assert!(!o.is_stream);
            assert!(!o.compress);
        }
        assert_eq!(objs[0].id, m.ns_id);
        assert_eq!(
            objs[0].dict,
            "/Type /Namespace /NS (http://iso.org/pdf2/ssn)"
        );
        assert_eq!(objs[1].id, m.root_id);
        assert_eq!(
            objs[1].dict,
            "/Type /StructTreeRoot /K 4 0 R /ParentTree 3 0 R /Namespaces [1 0 R]"
        );
        assert_eq!(objs[2].id, m.pt_id);
        assert_eq!(objs[2].dict, "/Nums [ 0 [ 5 0 R 8 0 R 9 0 R ] ]");
        assert_eq!(objs[3].id, doc_id);
        assert_eq!(
            objs[3].dict,
            "/Type /StructElem /S /Document /P 2 0 R /NS 1 0 R /K [ 5 0 R 6 0 R 9 0 R ]"
        );
        assert_eq!(objs[4].id, p_id);
        assert_eq!(
            objs[4].dict,
            "/Type /StructElem /S /P /P 4 0 R /Pg 99 0 R /K [ 0 ]"
        );
        assert_eq!(objs[5].id, tbl_id);
        assert_eq!(
            objs[5].dict,
            "/Type /StructElem /S /Table /P 4 0 R /K [ 7 0 R ]"
        );
        assert_eq!(objs[6].id, tr_id);
        assert_eq!(
            objs[6].dict,
            "/Type /StructElem /S /TR /P 6 0 R /K [ 8 0 R ]"
        );
        assert_eq!(objs[7].id, td_id);
        assert_eq!(
            objs[7].dict,
            "/Type /StructElem /S /TD /P 7 0 R /Pg 99 0 R /Alt (cell) /T (t) /K [ 1 ]"
        );
        assert_eq!(objs[8].id, link_id);
        assert_eq!(
            objs[8].dict,
            "/Type /StructElem /S /Link /P 4 0 R /Pg 99 0 R /K [ 2 << /Type /OBJR /Obj 77 0 R /Pg 99 0 R >> ]"
        );

        assert_eq!(
            m.catalog_ua_extra(),
            "/MarkInfo << /Marked true >> /Lang (en-US) \
             /ViewerPreferences << /DisplayDocTitle true >> /StructTreeRoot 2 0 R "
        );
    }

    #[test]
    fn second_document_allocates_fresh_id() {
        let mut d = PdfDoc::new(MODE_PDF20 | MODE_PDFUA2);
        let mut m = new_struct_manager(true, &mut d);
        let first = m.add_element(&mut d, new_elem("Document", m.root_id));
        assert_eq!(first, m.doc_id);
        let second = m.add_element(&mut d, new_elem("Document", m.root_id));
        assert_eq!(second, 5);
        assert_eq!(m.elem_ids, vec![m.doc_id, 5]);
        assert_parallel(&m);
    }

    #[test]
    fn mcid_per_page_independence() {
        let mut d = PdfDoc::new(MODE_PDF20 | MODE_PDFUA2);
        let mut m = new_struct_manager(true, &mut d);
        let doc_id = m.add_element(&mut d, new_elem("Document", m.root_id));
        assert_eq!(m.alloc_mcid(0), 0);
        assert_eq!(m.alloc_mcid(0), 1);
        assert_eq!(m.alloc_mcid(1), 0);
        assert_eq!(m.alloc_mcid(1), 1);
        assert_eq!(m.alloc_mcid(2), 0);
        assert_eq!(m.page_mcids.len(), 3);
        assert_eq!(m.page_mcids[0], vec![0, 1]);
        assert_eq!(m.page_mcids[1], vec![0, 1]);
        assert_eq!(m.page_mcids[2], vec![0]);
        assert_eq!(m.page_elems[0], vec![doc_id, doc_id]);
        assert_eq!(m.page_elems[1], vec![doc_id, doc_id]);
        assert_eq!(m.page_elems[2], vec![doc_id]);
        assert_parallel(&m);

        // Claiming an alloc'd slot on page 1 replaces only that slot.
        let mut p = new_elem("P", doc_id);
        p.page_id = 42;
        p.page_index = 1;
        p.mcids.push(1);
        let p_id = m.add_element(&mut d, p);
        assert_eq!(m.page_elems[1], vec![doc_id, p_id]);
        assert_parallel(&m);
    }

    #[test]
    fn mcid_gap_backfill() {
        let mut d = PdfDoc::new(MODE_PDF20 | MODE_PDFUA2);
        let mut m = new_struct_manager(true, &mut d);
        let doc_id = m.add_element(&mut d, new_elem("Document", m.root_id));

        // No alloc_mcid call: slots 0 and 1 are gap-filled with doc_id.
        let mut td = new_elem("TD", doc_id);
        td.page_id = 42;
        td.page_index = 1;
        td.mcids.push(2);
        let td_id = m.add_element(&mut d, td);
        assert_eq!(m.page_mcids.len(), 2);
        assert_eq!(m.page_elems.len(), 2);
        assert!(m.page_mcids[0].is_empty());
        assert!(m.page_elems[0].is_empty());
        assert_eq!(m.page_mcids[1], vec![0, 1, 2]);
        assert_eq!(m.page_elems[1], vec![doc_id, doc_id, td_id]);
        assert_parallel(&m);

        let objs = m.build_structure_objects();
        assert_eq!(
            objs[2].dict,
            format!("/Nums [ 1 [ {doc_id} 0 R {doc_id} 0 R {td_id} 0 R ] ]")
        );

        // A later elem can claim a gap slot.
        let mut p = new_elem("P", doc_id);
        p.page_id = 42;
        p.page_index = 1;
        p.mcids.push(0);
        let p_id = m.add_element(&mut d, p);
        assert_eq!(m.page_elems[1], vec![p_id, doc_id, td_id]);
        assert_parallel(&m);
    }

    #[test]
    fn page_struct_parents_cases() {
        assert_eq!(page_struct_parents(0), 0);
        assert_eq!(page_struct_parents(3), 3);
        assert_eq!(page_struct_parents(-1), -1);
        assert_eq!(page_struct_parents(-42), -1);
    }

    #[test]
    fn cap_behavior() {
        let mut d = PdfDoc::new(MODE_PDF20 | MODE_PDFUA2);
        let mut m = new_struct_manager(true, &mut d);
        let doc_id = m.add_element(&mut d, new_elem("Document", m.root_id));

        // Page over the cap: no growth, no hang.
        assert_eq!(m.alloc_mcid(1_000_001), 0);
        assert_eq!(m.alloc_mcid(u64::MAX), 0);
        assert!(m.page_mcids.is_empty());
        assert!(m.page_elems.is_empty());

        // Elems over the caps are stored but record no ParentTree slots.
        let mut huge_page = new_elem("P", doc_id);
        huge_page.page_id = 99;
        huge_page.page_index = 1_000_001;
        huge_page.mcids.push(0);
        let huge_page_id = m.add_element(&mut d, huge_page);
        assert_ne!(huge_page_id, 0);
        assert!(m.page_mcids.is_empty());
        assert!(m.page_elems.is_empty());

        let mut huge_mcid = new_elem("P", doc_id);
        huge_mcid.page_id = 99;
        huge_mcid.page_index = 0;
        huge_mcid.mcids.push(1_000_001);
        let huge_mcid_id = m.add_element(&mut d, huge_mcid);
        assert_ne!(huge_mcid_id, 0);
        assert!(m.page_mcids.is_empty());
        assert!(m.page_elems.is_empty());
        assert_eq!(m.elems.len(), 3);
        assert_parallel(&m);

        // MCIDs run 0..=1_000_000; the next allocation is capped.
        for expected in 0..=1_000_000u64 {
            assert_eq!(m.alloc_mcid(0), expected);
        }
        assert_eq!(m.page_mcids[0].len(), 1_000_001);
        assert_eq!(m.page_elems[0].len(), 1_000_001);
        assert_eq!(m.alloc_mcid(0), 0);
        assert_eq!(m.page_mcids[0].len(), 1_000_001);
        assert_eq!(m.page_elems[0].len(), 1_000_001);
        assert_parallel(&m);
    }

    #[test]
    fn empty_and_mismatched_manager_no_panic() {
        let empty = StructManager::default();
        assert!(!empty.enabled);
        assert!(empty.build_structure_objects().is_empty());
        assert_eq!(empty.catalog_ua_extra(), "");

        let mut d = PdfDoc::new(MODE_PDF20 | MODE_PDFUA2);
        let mut m = new_struct_manager(true, &mut d);
        let objs = m.build_structure_objects();
        assert_eq!(objs.len(), 3);
        assert_eq!(objs[2].dict, "/Nums [ ]");

        // elems without elem_ids: the elem object is skipped, not panicked on.
        m.elems.push(new_elem("P", m.doc_id));
        assert_eq!(m.build_structure_objects().len(), 3);

        // page_mcids without page_elems: slots fall back to doc_id.
        m.page_mcids.push(vec![0, 1]);
        let objs = m.build_structure_objects();
        assert_eq!(
            objs[2].dict,
            format!("/Nums [ 0 [ {} 0 R {} 0 R ] ]", m.doc_id, m.doc_id)
        );
    }

    #[test]
    fn repeated_cycles() {
        for _ in 0..32 {
            let mut d = PdfDoc::new(MODE_PDF20 | MODE_PDFUA2);
            let mut m = new_struct_manager(true, &mut d);
            assert_eq!((m.ns_id, m.root_id, m.pt_id, m.doc_id), (1, 2, 3, 4));
            let doc_id = m.add_element(&mut d, new_elem("Document", m.root_id));
            let mut p = new_elem("P", doc_id);
            p.page_id = 7;
            p.page_index = 0;
            p.mcids.push(m.alloc_mcid(0));
            let p_id = m.add_element(&mut d, p);
            m.elems[0].kid_refs.push(p_id);
            let first = m.build_structure_objects();
            let second = m.build_structure_objects();
            assert_eq!(first.len(), 5);
            assert_eq!(first[2].dict, second[2].dict);
            assert_eq!(first[4].dict, second[4].dict);
            assert!(!m.catalog_ua_extra().is_empty());
            assert_parallel(&m);
        }
    }
}
