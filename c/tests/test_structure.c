#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "doc.h"
#include "structure.h"

static bool buf_contains(const corepdf_buf_t *buf, const char *needle) {
    size_t nlen = strlen(needle);
    if (buf->len < nlen) return false;
    for (size_t i = 0; i + nlen <= buf->len; i++) {
        if (memcmp(buf->data + i, needle, nlen) == 0) return true;
    }
    return false;
}

static char *xstrdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *copy = (char *)malloc(n);
    assert(copy != NULL);
    memcpy(copy, s, n);
    return copy;
}

static void set_mcids_one(corepdf_struct_elem_t *elem, uint64_t mcid) {
    free(elem->mcids);
    elem->mcids = (uint64_t *)malloc(sizeof(uint64_t));
    assert(elem->mcids != NULL);
    elem->mcids[0] = mcid;
    elem->n_mcids = 1;
}

static void set_objrs_one(corepdf_struct_elem_t *elem, uint64_t objr) {
    free(elem->objrs);
    elem->objrs = (uint64_t *)malloc(sizeof(uint64_t));
    assert(elem->objrs != NULL);
    elem->objrs[0] = objr;
    elem->n_objrs = 1;
}

static void set_kid_refs(corepdf_struct_elem_t *elem, const uint64_t *vals, size_t n) {
    free(elem->kid_refs);
    elem->kid_refs = NULL;
    elem->n_kid_refs = 0;
    if (n != 0) {
        elem->kid_refs = (uint64_t *)malloc(n * sizeof(uint64_t));
        assert(elem->kid_refs != NULL);
        memcpy(elem->kid_refs, vals, n * sizeof(uint64_t));
        elem->n_kid_refs = n;
    }
}

static uint64_t last_elem_id(const corepdf_struct_manager_t *mgr) {
    assert(mgr->n_elems != 0);
    return mgr->elem_ids[mgr->n_elems - 1];
}

static void test_disabled(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);

    corepdf_struct_manager_t mgr;
    assert(corepdf_struct_manager_init(&mgr, false, &doc) == COREPDF_OK);
    assert(!mgr.enabled);
    assert(mgr.ns_id == 0 && mgr.root_id == 0 && mgr.pt_id == 0 && mgr.doc_id == 0);
    assert(mgr.next_id == 1 && doc.next_id == 1);

    uint64_t mcid = 42;
    assert(corepdf_struct_alloc_mcid(&mgr, 0, &mcid) == COREPDF_OK);
    assert(mcid == 0);
    assert(mgr.n_pages == 0);

    /* Disabled add succeeds, consumes (frees) the element, stores nothing,
     * and allocates no ids. */
    corepdf_struct_elem_t elem;
    assert(corepdf_struct_new_elem(&elem, "Document", 0) == COREPDF_OK);
    assert(elem.page_index == -1);
    assert(corepdf_struct_add_element(&mgr, &doc, &elem) == COREPDF_OK);
    assert(elem.ty == NULL && elem.page_index == -1);
    assert(mgr.n_elems == 0 && doc.next_id == 1);

    corepdf_obj_t *objs = NULL;
    size_t n_objs = 77;
    assert(corepdf_struct_build_objects(&mgr, &objs, &n_objs) == COREPDF_OK);
    assert(objs == NULL && n_objs == 0);
    corepdf_struct_free_objects(objs, n_objs);

    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_struct_catalog_extra(&buf, &mgr) == COREPDF_OK);
    assert(buf.len == 0);
    corepdf_buf_free(&buf);

    assert(corepdf_struct_page_parents(&mgr, 0) == -1);
    assert(corepdf_struct_page_parents(&mgr, 3) == -1);

    corepdf_struct_manager_free(&mgr);
    assert(!mgr.enabled && mgr.n_elems == 0 && mgr.n_pages == 0);
    corepdf_doc_free(&doc);
}

static void test_mcid_independence(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, (corepdf_mode_t)(COREPDF_MODE_PDF20 | COREPDF_MODE_PDFUA2));

    corepdf_struct_manager_t mgr;
    assert(corepdf_struct_manager_init(&mgr, true, &doc) == COREPDF_OK);
    assert(mgr.ns_id == 1 && mgr.root_id == 2 && mgr.pt_id == 3 && mgr.doc_id == 4);
    assert(mgr.next_id == 5 && doc.next_id == 5);

    uint64_t mcid = 99;
    assert(corepdf_struct_alloc_mcid(&mgr, 0, &mcid) == COREPDF_OK && mcid == 0);
    assert(corepdf_struct_alloc_mcid(&mgr, 0, &mcid) == COREPDF_OK && mcid == 1);
    assert(corepdf_struct_alloc_mcid(&mgr, 0, &mcid) == COREPDF_OK && mcid == 2);
    /* Page 1 counts from 0 independently of page 0. */
    assert(corepdf_struct_alloc_mcid(&mgr, 1, &mcid) == COREPDF_OK && mcid == 0);
    assert(corepdf_struct_alloc_mcid(&mgr, 1, &mcid) == COREPDF_OK && mcid == 1);
    assert(corepdf_struct_alloc_mcid(&mgr, 0, &mcid) == COREPDF_OK && mcid == 3);

    assert(mgr.n_pages == 2);
    assert(mgr.page_mcids_len[0] == 4 && mgr.page_mcids_len[1] == 2);
    assert(mgr.page_mcids[0][2] == 2 && mgr.page_mcids[1][1] == 1);
    assert(mgr.page_elems[0][0] == mgr.doc_id && mgr.page_elems[1][1] == mgr.doc_id);

    /* Checked growth: an overflowing page index is rejected, untouched. */
    mcid = 999;
    assert(corepdf_struct_alloc_mcid(&mgr, UINT64_MAX, &mcid) == COREPDF_ERR_RANGE);
    assert(mcid == 999 && mgr.n_pages == 2);

    corepdf_struct_manager_free(&mgr);
    corepdf_doc_free(&doc);
}

static void test_tree_and_build(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, (corepdf_mode_t)(COREPDF_MODE_PDF20 | COREPDF_MODE_PDFUA2));

    corepdf_struct_manager_t mgr;
    assert(corepdf_struct_manager_init(&mgr, true, &doc) == COREPDF_OK);

    corepdf_struct_elem_t elem;

    assert(corepdf_struct_new_elem(&elem, "Document", mgr.root_id) == COREPDF_OK);
    assert(corepdf_struct_add_element(&mgr, &doc, &elem) == COREPDF_OK);
    uint64_t doc_id = last_elem_id(&mgr);
    assert(doc_id == mgr.doc_id && doc_id == 4);

    assert(corepdf_struct_new_elem(&elem, "P", doc_id) == COREPDF_OK);
    elem.page_id = UINT64_C(99);
    elem.page_index = 0;
    uint64_t mcid = 0;
    assert(corepdf_struct_alloc_mcid(&mgr, 0, &mcid) == COREPDF_OK && mcid == 0);
    set_mcids_one(&elem, mcid);
    assert(corepdf_struct_add_element(&mgr, &doc, &elem) == COREPDF_OK);
    uint64_t p_id = last_elem_id(&mgr);
    assert(p_id == 5);

    assert(corepdf_struct_new_elem(&elem, "Table", doc_id) == COREPDF_OK);
    assert(corepdf_struct_add_element(&mgr, &doc, &elem) == COREPDF_OK);
    uint64_t tbl_id = last_elem_id(&mgr);
    assert(tbl_id == 6);

    assert(corepdf_struct_new_elem(&elem, "TR", tbl_id) == COREPDF_OK);
    assert(corepdf_struct_add_element(&mgr, &doc, &elem) == COREPDF_OK);
    uint64_t tr_id = last_elem_id(&mgr);
    assert(tr_id == 7);

    assert(corepdf_struct_new_elem(&elem, "TD", tr_id) == COREPDF_OK);
    elem.page_id = UINT64_C(99);
    elem.page_index = 0;
    elem.alt = xstrdup("cell");
    elem.title = xstrdup("t");
    assert(corepdf_struct_alloc_mcid(&mgr, 0, &mcid) == COREPDF_OK && mcid == 1);
    set_mcids_one(&elem, mcid);
    assert(corepdf_struct_add_element(&mgr, &doc, &elem) == COREPDF_OK);
    uint64_t td_id = last_elem_id(&mgr);
    assert(td_id == 8);

    assert(corepdf_struct_new_elem(&elem, "Link", doc_id) == COREPDF_OK);
    elem.page_id = UINT64_C(99);
    elem.page_index = 0;
    assert(corepdf_struct_alloc_mcid(&mgr, 0, &mcid) == COREPDF_OK && mcid == 2);
    set_mcids_one(&elem, mcid);
    set_objrs_one(&elem, UINT64_C(77));
    assert(corepdf_struct_add_element(&mgr, &doc, &elem) == COREPDF_OK);
    uint64_t link_id = last_elem_id(&mgr);
    assert(link_id == 9);

    set_kid_refs(&mgr.elems[0], (const uint64_t[]){p_id, tbl_id, link_id}, 3);
    set_kid_refs(&mgr.elems[2], (const uint64_t[]){tr_id}, 1);
    set_kid_refs(&mgr.elems[3], (const uint64_t[]){td_id}, 1);

    corepdf_obj_t *objs = NULL;
    size_t n_objs = 0;
    assert(corepdf_struct_build_objects(&mgr, &objs, &n_objs) == COREPDF_OK);
    assert(n_objs == 9);
    assert(objs[0].id == mgr.ns_id && objs[1].id == mgr.root_id && objs[2].id == mgr.pt_id);
    assert(objs[3].id == doc_id && objs[4].id == p_id && objs[5].id == tbl_id);
    assert(objs[6].id == tr_id && objs[7].id == td_id && objs[8].id == link_id);
    for (size_t i = 0; i < n_objs; i++) {
        assert(objs[i].dict != NULL && objs[i].stream == NULL && objs[i].stream_len == 0);
        assert(!objs[i].is_stream && !objs[i].compress);
    }
    assert(strcmp(objs[0].dict, "/Type /Namespace /NS (http://iso.org/pdf2/ssn)") == 0);
    assert(strcmp(objs[1].dict,
                  "/Type /StructTreeRoot /K 4 0 R /ParentTree 3 0 R /Namespaces [1 0 R]") == 0);
    assert(strcmp(objs[2].dict, "/Nums [ 0 [ 5 0 R 8 0 R 9 0 R ] ]") == 0);
    assert(strcmp(objs[3].dict,
                  "/Type /StructElem /S /Document /P 2 0 R /NS 1 0 R /K [ 5 0 R 6 0 R 9 0 R ]") == 0);
    assert(strcmp(objs[4].dict,
                  "/Type /StructElem /S /P /P 4 0 R /Pg 99 0 R /K [ 0 ]") == 0);
    assert(strstr(objs[5].dict, "/S /Table") != NULL);
    assert(strstr(objs[5].dict, "/K [ 7 0 R ]") != NULL);
    assert(strstr(objs[6].dict, "/K [ 8 0 R ]") != NULL);
    assert(strcmp(objs[7].dict,
                  "/Type /StructElem /S /TD /P 7 0 R /Pg 99 0 R /Alt (cell) /T (t) /K [ 1 ]") == 0);
    assert(strcmp(objs[8].dict,
                  "/Type /StructElem /S /Link /P 4 0 R /Pg 99 0 R "
                  "/K [ 2 << /Type /OBJR /Obj 77 0 R /Pg 99 0 R >> ]") == 0);
    corepdf_struct_free_objects(objs, n_objs);

    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_struct_catalog_extra(&buf, &mgr) == COREPDF_OK);
    assert(buf_contains(&buf, "/MarkInfo << /Marked true >>"));
    assert(buf_contains(&buf, "/Lang (en-US)"));
    assert(buf_contains(&buf, "/ViewerPreferences << /DisplayDocTitle true >>"));
    assert(buf_contains(&buf, "/StructTreeRoot 2 0 R "));
    corepdf_buf_free(&buf);

    assert(corepdf_struct_page_parents(&mgr, 0) == 0);
    assert(corepdf_struct_page_parents(&mgr, 3) == 3);
    assert(corepdf_struct_page_parents(&mgr, -1) == -1);

    corepdf_struct_manager_free(&mgr);
    corepdf_doc_free(&doc);
}

static void test_gap(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, (corepdf_mode_t)(COREPDF_MODE_PDF20 | COREPDF_MODE_PDFUA2));

    corepdf_struct_manager_t mgr;
    assert(corepdf_struct_manager_init(&mgr, true, &doc) == COREPDF_OK);

    corepdf_struct_elem_t elem;
    assert(corepdf_struct_new_elem(&elem, "Document", mgr.root_id) == COREPDF_OK);
    assert(corepdf_struct_add_element(&mgr, &doc, &elem) == COREPDF_OK);
    uint64_t doc_id = last_elem_id(&mgr);

    /* MCID 2 on page 1 without prior alloc_mcid: slots 0 and 1 are
     * backfilled with the Document id (Blood structure_gap). */
    assert(corepdf_struct_new_elem(&elem, "TD", doc_id) == COREPDF_OK);
    elem.page_id = UINT64_C(42);
    elem.page_index = 1;
    set_mcids_one(&elem, UINT64_C(2));
    assert(corepdf_struct_add_element(&mgr, &doc, &elem) == COREPDF_OK);
    uint64_t td_id = last_elem_id(&mgr);
    assert(td_id == 5);

    assert(mgr.n_pages == 2);
    assert(mgr.page_mcids_len[0] == 0 && mgr.page_mcids_len[1] == 3);
    assert(mgr.page_elems[1][0] == doc_id);
    assert(mgr.page_elems[1][1] == doc_id);
    assert(mgr.page_elems[1][2] == td_id);

    corepdf_obj_t *objs = NULL;
    size_t n_objs = 0;
    assert(corepdf_struct_build_objects(&mgr, &objs, &n_objs) == COREPDF_OK);
    assert(n_objs == 5);
    assert(strcmp(objs[2].dict, "/Nums [ 1 [ 4 0 R 4 0 R 5 0 R ] ]") == 0);
    assert(strstr(objs[4].dict, "/Pg 42 0 R") != NULL);
    assert(strstr(objs[4].dict, "/K [ 2 ]") != NULL);
    corepdf_struct_free_objects(objs, n_objs);

    corepdf_struct_manager_free(&mgr);
    corepdf_doc_free(&doc);
}

static void test_null_args(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, (corepdf_mode_t)(COREPDF_MODE_PDF20 | COREPDF_MODE_PDFUA2));

    corepdf_struct_manager_t mgr;
    assert(corepdf_struct_manager_init(&mgr, true, &doc) == COREPDF_OK);

    assert(corepdf_struct_manager_init(NULL, true, &doc) == COREPDF_ERR_INVALID);
    assert(corepdf_struct_manager_init(&mgr, true, NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_struct_manager_init(&mgr, false, NULL) == COREPDF_ERR_INVALID);
    /* Failed init leaves the existing manager untouched. */
    assert(mgr.enabled && mgr.doc_id == 4);

    corepdf_struct_elem_t elem;
    memset(&elem, 0, sizeof(elem));
    assert(corepdf_struct_new_elem(NULL, "P", 0) == COREPDF_ERR_INVALID);
    assert(corepdf_struct_new_elem(&elem, NULL, 0) == COREPDF_ERR_INVALID);
    assert(elem.ty == NULL);

    uint64_t mcid = 0;
    assert(corepdf_struct_alloc_mcid(NULL, 0, &mcid) == COREPDF_ERR_INVALID);
    assert(corepdf_struct_alloc_mcid(&mgr, 0, NULL) == COREPDF_ERR_INVALID);

    /* On failure ownership stays with the caller. */
    assert(corepdf_struct_new_elem(&elem, "P", mgr.doc_id) == COREPDF_OK);
    assert(corepdf_struct_add_element(&mgr, NULL, &elem) == COREPDF_ERR_INVALID);
    assert(elem.ty != NULL && strcmp(elem.ty, "P") == 0);
    corepdf_struct_elem_free(&elem);
    assert(elem.ty == NULL && elem.page_index == -1);

    assert(corepdf_struct_new_elem(&elem, "P", mgr.doc_id) == COREPDF_OK);
    assert(corepdf_struct_add_element(NULL, &doc, &elem) == COREPDF_ERR_INVALID);
    assert(elem.ty != NULL && strcmp(elem.ty, "P") == 0);
    corepdf_struct_elem_free(&elem);

    assert(corepdf_struct_add_element(&mgr, &doc, NULL) == COREPDF_ERR_INVALID);

    memset(&elem, 0, sizeof(elem));
    assert(corepdf_struct_add_element(&mgr, &doc, &elem) == COREPDF_ERR_INVALID);

    /* Overflowing MCID: rejected before allocation, ownership stays. */
    assert(corepdf_struct_new_elem(&elem, "TD", mgr.doc_id) == COREPDF_OK);
    elem.page_index = 0;
    set_mcids_one(&elem, UINT64_MAX);
    assert(corepdf_struct_add_element(&mgr, &doc, &elem) == COREPDF_ERR_RANGE);
    assert(elem.ty != NULL && strcmp(elem.ty, "TD") == 0);
    corepdf_struct_elem_free(&elem);

    corepdf_obj_t *objs = NULL;
    size_t n_objs = 0;
    assert(corepdf_struct_build_objects(NULL, &objs, &n_objs) == COREPDF_ERR_INVALID);
    assert(corepdf_struct_build_objects(&mgr, NULL, &n_objs) == COREPDF_ERR_INVALID);
    assert(corepdf_struct_build_objects(&mgr, &objs, NULL) == COREPDF_ERR_INVALID);

    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_struct_catalog_extra(NULL, &mgr) == COREPDF_ERR_INVALID);
    assert(corepdf_struct_catalog_extra(&buf, NULL) == COREPDF_ERR_INVALID);
    corepdf_buf_free(&buf);

    assert(corepdf_struct_page_parents(NULL, 0) == -1);

    corepdf_struct_elem_free(NULL);
    corepdf_struct_manager_free(NULL);
    corepdf_struct_free_objects(NULL, 0);

    corepdf_struct_manager_free(&mgr);
    corepdf_doc_free(&doc);
}

static void test_add_free_loop(void) {
    for (size_t iter = 0; iter < 100; iter++) {
        corepdf_doc_t doc;
        corepdf_doc_init(&doc, (corepdf_mode_t)(COREPDF_MODE_PDF20 | COREPDF_MODE_PDFUA2));

        corepdf_struct_manager_t mgr;
        assert(corepdf_struct_manager_init(&mgr, true, &doc) == COREPDF_OK);

        corepdf_struct_elem_t elem;
        assert(corepdf_struct_new_elem(&elem, "Document", mgr.root_id) == COREPDF_OK);
        assert(corepdf_struct_add_element(&mgr, &doc, &elem) == COREPDF_OK);

        assert(corepdf_struct_new_elem(&elem, "P", mgr.doc_id) == COREPDF_OK);
        elem.page_id = UINT64_C(99);
        elem.page_index = 0;
        uint64_t mcid = 0;
        assert(corepdf_struct_alloc_mcid(&mgr, 0, &mcid) == COREPDF_OK && mcid == 0);
        set_mcids_one(&elem, mcid);
        assert(corepdf_struct_add_element(&mgr, &doc, &elem) == COREPDF_OK);

        corepdf_struct_elem_t scratch;
        assert(corepdf_struct_new_elem(&scratch, "TD", mgr.doc_id) == COREPDF_OK);
        scratch.alt = xstrdup("cell");
        scratch.title = xstrdup("t");
        set_mcids_one(&scratch, UINT64_C(7));
        set_objrs_one(&scratch, UINT64_C(3));
        corepdf_struct_elem_free(&scratch);

        corepdf_obj_t *objs = NULL;
        size_t n_objs = 0;
        assert(corepdf_struct_build_objects(&mgr, &objs, &n_objs) == COREPDF_OK);
        assert(n_objs == 5);
        corepdf_struct_free_objects(objs, n_objs);

        corepdf_struct_manager_free(&mgr);
        corepdf_doc_free(&doc);
    }
}

/* Bulk MCID growth: many sequential alloc_mcid calls (pow2-request
 * growth in push_u64) plus one far sparse MCID (single bulk grow in
 * ensure_mcid_slot) must keep indices/elem backfill exact. */
static void test_many_mcids(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, (corepdf_mode_t)(COREPDF_MODE_PDF20 | COREPDF_MODE_PDFUA2));

    corepdf_struct_manager_t mgr;
    assert(corepdf_struct_manager_init(&mgr, true, &doc) == COREPDF_OK);

    corepdf_struct_elem_t elem;
    assert(corepdf_struct_new_elem(&elem, "Document", mgr.root_id) == COREPDF_OK);
    assert(corepdf_struct_add_element(&mgr, &doc, &elem) == COREPDF_OK);
    uint64_t doc_id = last_elem_id(&mgr);

    for (uint64_t want = 0; want < 200; want++) {
        uint64_t mcid = 999;
        assert(corepdf_struct_alloc_mcid(&mgr, 0, &mcid) == COREPDF_OK);
        assert(mcid == want);
    }
    assert(mgr.page_mcids_len[0] == 200);
    for (size_t i = 0; i < 200; i++) {
        assert(mgr.page_mcids[0][i] == (uint64_t)i);
        assert(mgr.page_elems[0][i] == doc_id);
    }

    /* Sparse jump to MCID 500: slots 200..499 backfilled with doc_id. */
    assert(corepdf_struct_new_elem(&elem, "P", doc_id) == COREPDF_OK);
    elem.page_index = 0;
    set_mcids_one(&elem, UINT64_C(500));
    assert(corepdf_struct_add_element(&mgr, &doc, &elem) == COREPDF_OK);
    uint64_t p_id = last_elem_id(&mgr);
    assert(mgr.page_mcids_len[0] == 501);
    assert(mgr.page_elems_len[0] == 501);
    assert(mgr.page_mcids[0][500] == 500);
    assert(mgr.page_elems[0][250] == doc_id);
    assert(mgr.page_elems[0][500] == p_id);

    corepdf_obj_t *objs = NULL;
    size_t n_objs = 0;
    assert(corepdf_struct_build_objects(&mgr, &objs, &n_objs) == COREPDF_OK);
    assert(n_objs == 5);
    assert(strncmp(objs[2].dict, "/Nums [ 0 [ ", strlen("/Nums [ 0 [ ")) == 0);
    assert(strstr(objs[4].dict, "/K [ 500 ]") != NULL);
    corepdf_struct_free_objects(objs, n_objs);

    corepdf_struct_manager_free(&mgr);
    corepdf_doc_free(&doc);
}

int main(void) {
    test_disabled();
    test_mcid_independence();
    test_tree_and_build();
    test_gap();
    test_null_args();
    test_add_free_loop();
    test_many_mcids();
    return 0;
}
