#include "structure.h"
#include "doc.h"
#include "write.h"

#include <stdlib.h>
#include <string.h>

/*
 * PDF/UA-2 structure tree (Blood structure.blood).
 *
 * Ownership:
 * - corepdf_struct_new_elem deep-copies ty; alt/title start NULL (empty).
 * - corepdf_struct_add_element takes ownership of *elem on COREPDF_OK:
 *   the contents are moved into the manager and the caller's struct is
 *   zeroed. When the manager is disabled, COREPDF_OK also consumes (and
 *   frees) the element and stores nothing. On any error return the
 *   element is untouched and ownership stays with the caller, who must
 *   free it with corepdf_struct_elem_free.
 * - corepdf_struct_build_objects returns objects that own their dict
 *   copies; release them with corepdf_struct_free_objects.
 */

static char *dup_str(const char *s) {
    if (s == NULL) return NULL;
    size_t n = strlen(s) + 1;
    char *copy = (char *)malloc(n);
    if (copy == NULL) return NULL;
    memcpy(copy, s, n);
    return copy;
}

static bool elem_ids_contains(const corepdf_struct_manager_t *mgr, uint64_t id) {
    if (mgr->elem_ids == NULL) return false;
    for (size_t i = 0; i < mgr->n_elems; i++) {
        if (mgr->elem_ids[i] == id) return true;
    }
    return false;
}

static bool elem_is_valid(const corepdf_struct_elem_t *elem) {
    if (elem == NULL || elem->ty == NULL || elem->ty[0] == '\0') return false;
    if (elem->n_kid_refs != 0 && elem->kid_refs == NULL) return false;
    if (elem->n_mcids != 0 && elem->mcids == NULL) return false;
    if (elem->n_objrs != 0 && elem->objrs == NULL) return false;
    return true;
}

/* Grow the parallel per-page vectors so page `page` exists. On failure
 * the manager is left untouched. New slots are zeroed (NULL inners). */
static corepdf_status_t grow_page_vecs(corepdf_struct_manager_t *mgr, uint64_t page) {
    if (page >= (uint64_t)SIZE_MAX) return COREPDF_ERR_RANGE;
    size_t want = (size_t)page + 1;
    if (mgr->n_pages >= want) return COREPDF_OK;
    if (want > SIZE_MAX / sizeof(uint64_t *)) return COREPDF_ERR_RANGE;
    if (want > SIZE_MAX / sizeof(size_t)) return COREPDF_ERR_RANGE;

    uint64_t **new_mcids = (uint64_t **)calloc(want, sizeof(*new_mcids));
    uint64_t **new_elems = (uint64_t **)calloc(want, sizeof(*new_elems));
    size_t *new_mcids_len = (size_t *)calloc(want, sizeof(*new_mcids_len));
    size_t *new_elems_len = (size_t *)calloc(want, sizeof(*new_elems_len));
    if (new_mcids == NULL || new_elems == NULL || new_mcids_len == NULL || new_elems_len == NULL) {
        free(new_mcids);
        free(new_elems);
        free(new_mcids_len);
        free(new_elems_len);
        return COREPDF_ERR_NOMEM;
    }
    if (mgr->n_pages != 0) {
        memcpy(new_mcids, mgr->page_mcids, mgr->n_pages * sizeof(*new_mcids));
        memcpy(new_elems, mgr->page_elems, mgr->n_pages * sizeof(*new_elems));
        memcpy(new_mcids_len, mgr->page_mcids_len, mgr->n_pages * sizeof(*new_mcids_len));
        memcpy(new_elems_len, mgr->page_elems_len, mgr->n_pages * sizeof(*new_elems_len));
    }
    free(mgr->page_mcids);
    free(mgr->page_elems);
    free(mgr->page_mcids_len);
    free(mgr->page_elems_len);
    mgr->page_mcids = new_mcids;
    mgr->page_elems = new_elems;
    mgr->page_mcids_len = new_mcids_len;
    mgr->page_elems_len = new_elems_len;
    mgr->n_pages = want;
    return COREPDF_OK;
}

/* Grow *arr so it can hold at least `need` elements, requesting a
 * power-of-two allocation size (min 8). The exact allocated size is
 * not tracked (structure.h has no per-page capacity fields, and that
 * header is out of scope here), so the request is derived from `need`
 * alone: a same-size realloc is a no-op for glibc malloc and a plain
 * copy elsewhere, hence never worse than the old exact-size realloc
 * per push, and amortised O(1) copies in practice. Contents are
 * preserved by realloc semantics regardless of the requested size. */
static corepdf_status_t grow_u64_to(uint64_t **arr, size_t need) {
    size_t cap = 8;
    while (cap < need) {
        if (cap > SIZE_MAX / 2) {
            cap = need;
            break;
        }
        cap *= 2;
    }
    if (cap > SIZE_MAX / sizeof(uint64_t)) return COREPDF_ERR_RANGE;
    uint64_t *next = (uint64_t *)realloc(*arr, cap * sizeof(*next));
    if (next == NULL) return COREPDF_ERR_NOMEM;
    *arr = next;
    return COREPDF_OK;
}

static corepdf_status_t push_u64(uint64_t **arr, size_t *len, uint64_t value) {
    if (*len >= SIZE_MAX) return COREPDF_ERR_RANGE;
    size_t old_len = *len;
    corepdf_status_t st = grow_u64_to(arr, old_len + 1);
    if (st != COREPDF_OK) return st;
    (*arr)[old_len] = value;
    *len = old_len + 1;
    return COREPDF_OK;
}

/* Blood ensure_mcid_slot: extend page mcids/elems up to and including
 * mcid, filling mcids with their index and elems with doc_id. One
 * bulk grow per array (was one realloc per pushed slot). */
static corepdf_status_t ensure_mcid_slot(corepdf_struct_manager_t *mgr, uint64_t page, uint64_t mcid) {
    corepdf_status_t st = grow_page_vecs(mgr, page);
    if (st != COREPDF_OK) return st;
    /* grow_page_vecs guarantees page < SIZE_MAX, hence it fits size_t. */
    size_t page_sz = (size_t)page;
    if (mcid >= (uint64_t)SIZE_MAX) return COREPDF_ERR_RANGE;
    size_t mcid_sz = (size_t)mcid;
    size_t need = mcid_sz + 1;
    size_t old_mcids = mgr->page_mcids_len[page_sz];
    if (old_mcids < need) {
        st = grow_u64_to(&mgr->page_mcids[page_sz], need);
        if (st != COREPDF_OK) return st;
        for (size_t i = old_mcids; i < need; i++) {
            mgr->page_mcids[page_sz][i] = (uint64_t)i;
        }
        mgr->page_mcids_len[page_sz] = need;
    }
    size_t old_elems = mgr->page_elems_len[page_sz];
    if (old_elems < need) {
        st = grow_u64_to(&mgr->page_elems[page_sz], need);
        if (st != COREPDF_OK) return st;
        for (size_t i = old_elems; i < need; i++) {
            mgr->page_elems[page_sz][i] = mgr->doc_id;
        }
        mgr->page_elems_len[page_sz] = need;
    }
    return COREPDF_OK;
}

static corepdf_status_t ensure_elem_capacity(corepdf_struct_manager_t *mgr) {
    if (mgr->n_elems < mgr->cap_elems) return COREPDF_OK;
    size_t new_cap = 8;
    if (mgr->cap_elems != 0) {
        if (mgr->cap_elems > SIZE_MAX / 2) return COREPDF_ERR_RANGE;
        new_cap = mgr->cap_elems * 2;
    }
    if (new_cap < mgr->n_elems + 1) new_cap = mgr->n_elems + 1;
    if (new_cap > SIZE_MAX / sizeof(corepdf_struct_elem_t)) return COREPDF_ERR_RANGE;
    if (new_cap > SIZE_MAX / sizeof(uint64_t)) return COREPDF_ERR_RANGE;

    corepdf_struct_elem_t *new_elems =
        (corepdf_struct_elem_t *)realloc(mgr->elems, new_cap * sizeof(*new_elems));
    if (new_elems == NULL) return COREPDF_ERR_NOMEM;
    mgr->elems = new_elems;
    uint64_t *new_ids = (uint64_t *)realloc(mgr->elem_ids, new_cap * sizeof(*new_ids));
    if (new_ids == NULL) return COREPDF_ERR_NOMEM;
    mgr->elem_ids = new_ids;
    mgr->cap_elems = new_cap;
    return COREPDF_OK;
}

static corepdf_status_t buf_to_string(const corepdf_buf_t *buf, char **out) {
    if (buf->len >= SIZE_MAX) return COREPDF_ERR_RANGE;
    char *copy = (char *)malloc(buf->len + 1);
    if (copy == NULL) return COREPDF_ERR_NOMEM;
    if (buf->len != 0) memcpy(copy, buf->data, buf->len);
    copy[buf->len] = '\0';
    *out = copy;
    return COREPDF_OK;
}

void corepdf_struct_elem_free(corepdf_struct_elem_t *elem) {
    if (elem == NULL) return;
    free(elem->ty);
    free(elem->kid_refs);
    free(elem->mcids);
    free(elem->objrs);
    free(elem->alt);
    free(elem->title);
    memset(elem, 0, sizeof(*elem));
    elem->page_index = -1;
}

void corepdf_struct_manager_free(corepdf_struct_manager_t *mgr) {
    if (mgr == NULL) return;
    if (mgr->elems != NULL) {
        for (size_t i = 0; i < mgr->n_elems; i++) corepdf_struct_elem_free(&mgr->elems[i]);
    }
    free(mgr->elems);
    free(mgr->elem_ids);
    if (mgr->page_mcids != NULL) {
        for (size_t i = 0; i < mgr->n_pages; i++) free(mgr->page_mcids[i]);
    }
    if (mgr->page_elems != NULL) {
        for (size_t i = 0; i < mgr->n_pages; i++) free(mgr->page_elems[i]);
    }
    free(mgr->page_mcids);
    free(mgr->page_mcids_len);
    free(mgr->page_elems);
    free(mgr->page_elems_len);
    memset(mgr, 0, sizeof(*mgr));
}

void corepdf_struct_free_objects(corepdf_obj_t *objs, size_t n) {
    if (objs == NULL) return;
    for (size_t i = 0; i < n; i++) {
        free(objs[i].dict);
        free(objs[i].stream);
    }
    free(objs);
}

int64_t corepdf_struct_page_parents(const corepdf_struct_manager_t *mgr, int64_t page_index) {
    if (mgr == NULL || !mgr->enabled || page_index < 0) return -1;
    return page_index;
}

corepdf_status_t corepdf_struct_manager_init(corepdf_struct_manager_t *mgr, bool enabled, corepdf_doc_t *doc) {
    if (mgr == NULL || doc == NULL) return COREPDF_ERR_INVALID;
    memset(mgr, 0, sizeof(*mgr));
    mgr->enabled = enabled;
    if (enabled) {
        uint64_t ns_id = 0, root_id = 0, pt_id = 0, doc_id = 0;
        corepdf_status_t st = corepdf_doc_alloc_id(doc, &ns_id);
        if (st == COREPDF_OK) st = corepdf_doc_alloc_id(doc, &root_id);
        if (st == COREPDF_OK) st = corepdf_doc_alloc_id(doc, &pt_id);
        if (st == COREPDF_OK) st = corepdf_doc_alloc_id(doc, &doc_id);
        if (st != COREPDF_OK) {
            memset(mgr, 0, sizeof(*mgr));
            return st;
        }
        mgr->ns_id = ns_id;
        mgr->root_id = root_id;
        mgr->pt_id = pt_id;
        mgr->doc_id = doc_id;
    }
    mgr->next_id = doc->next_id;
    return COREPDF_OK;
}

corepdf_status_t corepdf_struct_new_elem(corepdf_struct_elem_t *out, const char *ty, uint64_t parent) {
    if (out == NULL || ty == NULL || ty[0] == '\0') return COREPDF_ERR_INVALID;
    char *copy = dup_str(ty);
    if (copy == NULL) return COREPDF_ERR_NOMEM;
    memset(out, 0, sizeof(*out));
    out->ty = copy;
    out->parent = parent;
    out->page_index = -1;
    return COREPDF_OK;
}

corepdf_status_t corepdf_struct_alloc_mcid(corepdf_struct_manager_t *mgr, uint64_t page_index, uint64_t *out_mcid) {
    if (mgr == NULL || out_mcid == NULL) return COREPDF_ERR_INVALID;
    if (!mgr->enabled) {
        *out_mcid = 0;
        return COREPDF_OK;
    }
    corepdf_status_t st = grow_page_vecs(mgr, page_index);
    if (st != COREPDF_OK) return st;
    size_t page_sz = (size_t)page_index;
    size_t cur_len = mgr->page_mcids_len[page_sz];
    if ((uint64_t)cur_len == UINT64_MAX) return COREPDF_ERR_RANGE;
    uint64_t mcid = (uint64_t)cur_len;
    st = push_u64(&mgr->page_mcids[page_sz], &mgr->page_mcids_len[page_sz], mcid);
    if (st != COREPDF_OK) return st;
    st = push_u64(&mgr->page_elems[page_sz], &mgr->page_elems_len[page_sz], mgr->doc_id);
    if (st != COREPDF_OK) return st;
    *out_mcid = mcid;
    return COREPDF_OK;
}

corepdf_status_t corepdf_struct_add_element(corepdf_struct_manager_t *mgr, corepdf_doc_t *doc,
                                            corepdf_struct_elem_t *elem) {
    if (mgr == NULL || doc == NULL || elem == NULL) return COREPDF_ERR_INVALID;
    if (!elem_is_valid(elem)) return COREPDF_ERR_INVALID;

    if (!mgr->enabled) {
        corepdf_struct_elem_free(elem);
        mgr->next_id = doc->next_id;
        return COREPDF_OK;
    }

    uint64_t id = 0;
    if (strcmp(elem->ty, "Document") == 0 && mgr->doc_id != 0 &&
        !elem_ids_contains(mgr, mgr->doc_id)) {
        id = mgr->doc_id;
    } else {
        corepdf_status_t st = corepdf_doc_alloc_id(doc, &id);
        if (st != COREPDF_OK) return st;
    }

    bool has_page = elem->page_index >= 0;
    uint64_t page = has_page ? (uint64_t)elem->page_index : 0;

    /* Reserve MCID slots before taking ownership, so a failure here
     * leaves the element with the caller. */
    if (has_page) {
        for (size_t i = 0; i < elem->n_mcids; i++) {
            corepdf_status_t st = ensure_mcid_slot(mgr, page, elem->mcids[i]);
            if (st != COREPDF_OK) {
                mgr->next_id = doc->next_id;
                return st;
            }
        }
    }

    corepdf_status_t st = ensure_elem_capacity(mgr);
    if (st != COREPDF_OK) {
        mgr->next_id = doc->next_id;
        return st;
    }

    mgr->elems[mgr->n_elems] = *elem;
    memset(elem, 0, sizeof(*elem));
    elem->page_index = -1;
    mgr->elem_ids[mgr->n_elems] = id;
    mgr->n_elems++;
    mgr->next_id = doc->next_id;

    if (has_page && page < (uint64_t)mgr->n_pages && mgr->page_elems != NULL) {
        size_t page_sz = (size_t)page;
        const corepdf_struct_elem_t *moved = &mgr->elems[mgr->n_elems - 1];
        if (mgr->page_elems[page_sz] != NULL && mgr->page_elems_len != NULL) {
            for (size_t i = 0; i < moved->n_mcids; i++) {
                uint64_t mcid = moved->mcids[i];
                if (mcid < (uint64_t)mgr->page_elems_len[page_sz]) {
                    mgr->page_elems[page_sz][(size_t)mcid] = id;
                }
            }
        }
    }
    return COREPDF_OK;
}

/* Decimal u64/ref appends without vsnprintf (corepdf_push_ref goes
 * through buf_push_fmt, which formats twice). Output bytes identical. */
static corepdf_status_t push_u64_dec(corepdf_buf_t *buf, uint64_t value) {
    char rev[20];
    char out[20];
    size_t n = 0;
    do {
        rev[n++] = (char)('0' + (value % 10u));
        value /= 10u;
    } while (value != 0);
    for (size_t i = 0; i < n; i++) out[i] = rev[n - 1 - i];
    return corepdf_buf_push_bytes(buf, out, n);
}

static corepdf_status_t push_ref_fast(corepdf_buf_t *buf, uint64_t id) {
    corepdf_status_t st = push_u64_dec(buf, id);
    if (st != COREPDF_OK) return st;
    return corepdf_buf_push_str(buf, " 0 R");
}

static corepdf_status_t build_elem_dict(const corepdf_struct_manager_t *mgr,
                                        const corepdf_struct_elem_t *e,
                                        corepdf_buf_t *buf) {
    corepdf_status_t st = corepdf_buf_push_str(buf, "/Type /StructElem");
    if (st != COREPDF_OK) return st;
    st = corepdf_buf_push_str(buf, " /S /");
    if (st != COREPDF_OK) return st;
    st = corepdf_buf_push_str(buf, e->ty);
    if (st != COREPDF_OK) return st;
    if (e->parent > 0) {
        st = corepdf_buf_push_str(buf, " /P ");
        if (st != COREPDF_OK) return st;
        st = push_ref_fast(buf, e->parent);
        if (st != COREPDF_OK) return st;
    }
    if (strcmp(e->ty, "Document") == 0 && mgr->ns_id > 0) {
        st = corepdf_buf_push_str(buf, " /NS ");
        if (st != COREPDF_OK) return st;
        st = push_ref_fast(buf, mgr->ns_id);
        if (st != COREPDF_OK) return st;
    }
    if (e->page_id > 0) {
        st = corepdf_buf_push_str(buf, " /Pg ");
        if (st != COREPDF_OK) return st;
        st = push_ref_fast(buf, e->page_id);
        if (st != COREPDF_OK) return st;
    }
    if (e->alt != NULL && e->alt[0] != '\0') {
        st = corepdf_buf_push_str(buf, " /Alt ");
        if (st != COREPDF_OK) return st;
        st = corepdf_push_pdf_string(buf, e->alt);
        if (st != COREPDF_OK) return st;
    }
    if (e->title != NULL && e->title[0] != '\0') {
        st = corepdf_buf_push_str(buf, " /T ");
        if (st != COREPDF_OK) return st;
        st = corepdf_push_pdf_string(buf, e->title);
        if (st != COREPDF_OK) return st;
    }
    if (e->n_mcids != 0 || e->n_kid_refs != 0 || e->n_objrs != 0) {
        st = corepdf_buf_push_str(buf, " /K [");
        if (st != COREPDF_OK) return st;
        for (size_t i = 0; i < e->n_mcids; i++) {
            st = corepdf_buf_push_str(buf, " ");
            if (st != COREPDF_OK) return st;
            st = push_u64_dec(buf, e->mcids[i]);
            if (st != COREPDF_OK) return st;
        }
        for (size_t i = 0; i < e->n_kid_refs; i++) {
            st = corepdf_buf_push_str(buf, " ");
            if (st != COREPDF_OK) return st;
            st = push_ref_fast(buf, e->kid_refs[i]);
            if (st != COREPDF_OK) return st;
        }
        for (size_t i = 0; i < e->n_objrs; i++) {
            st = corepdf_buf_push_str(buf, " << /Type /OBJR /Obj ");
            if (st != COREPDF_OK) return st;
            st = push_ref_fast(buf, e->objrs[i]);
            if (st != COREPDF_OK) return st;
            st = corepdf_buf_push_str(buf, " /Pg ");
            if (st != COREPDF_OK) return st;
            st = push_ref_fast(buf, e->page_id);
            if (st != COREPDF_OK) return st;
            st = corepdf_buf_push_str(buf, " >>");
            if (st != COREPDF_OK) return st;
        }
        st = corepdf_buf_push_str(buf, " ]");
        if (st != COREPDF_OK) return st;
    }
    return COREPDF_OK;
}

static corepdf_status_t build_parent_tree_dict(const corepdf_struct_manager_t *mgr, corepdf_buf_t *buf) {
    corepdf_status_t st = corepdf_buf_push_str(buf, "/Nums [");
    if (st != COREPDF_OK) return st;
    for (size_t p = 0; p < mgr->n_pages; p++) {
        size_t len = 0;
        if (mgr->page_mcids_len != NULL) len = mgr->page_mcids_len[p];
        if (len == 0) continue;
        st = corepdf_buf_push_str(buf, " ");
        if (st != COREPDF_OK) return st;
        st = push_u64_dec(buf, (uint64_t)p);
        if (st != COREPDF_OK) return st;
        st = corepdf_buf_push_str(buf, " [");
        if (st != COREPDF_OK) return st;
        for (size_t j = 0; j < len; j++) {
            uint64_t eid = mgr->doc_id;
            if (mgr->page_elems != NULL && mgr->page_elems[p] != NULL &&
                mgr->page_elems_len != NULL && j < mgr->page_elems_len[p] &&
                mgr->page_elems[p][j] != 0) {
                eid = mgr->page_elems[p][j];
            }
            st = corepdf_buf_push_str(buf, " ");
            if (st != COREPDF_OK) return st;
            st = push_ref_fast(buf, eid);
            if (st != COREPDF_OK) return st;
        }
        st = corepdf_buf_push_str(buf, " ]");
        if (st != COREPDF_OK) return st;
    }
    return corepdf_buf_push_str(buf, " ]");
}

corepdf_status_t corepdf_struct_build_objects(const corepdf_struct_manager_t *mgr,
                                              corepdf_obj_t **out, size_t *out_n) {
    if (mgr == NULL || out == NULL || out_n == NULL) return COREPDF_ERR_INVALID;
    if (!mgr->enabled) {
        *out = NULL;
        *out_n = 0;
        return COREPDF_OK;
    }
    if (mgr->n_elems != 0 && (mgr->elems == NULL || mgr->elem_ids == NULL)) {
        return COREPDF_ERR_INVALID;
    }
    if (mgr->n_elems > SIZE_MAX - 3) return COREPDF_ERR_RANGE;
    size_t total = mgr->n_elems + 3;
    if (total > SIZE_MAX / sizeof(corepdf_obj_t)) return COREPDF_ERR_RANGE;

    corepdf_obj_t *objs = (corepdf_obj_t *)calloc(total, sizeof(*objs));
    if (objs == NULL) return COREPDF_ERR_NOMEM;

    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    size_t count = 0;
    corepdf_status_t st = COREPDF_OK;

    /* One upfront reserve for the reused scratch buf (it keeps its
     * capacity across objects via buf_reset; without this the first
     * objects drive several doubling reallocs). Saturating estimate:
     * ~24 bytes per ref/mcid entry plus per-elem string slack. Capped
     * so a bogus length field cannot force an absurd allocation. */
    {
        size_t est = 256;
        const size_t cap_est = (size_t)1 << 20;
        for (size_t p = 0; p < mgr->n_pages; p++) {
            size_t len = mgr->page_mcids_len != NULL ? mgr->page_mcids_len[p] : 0;
            size_t add = len > SIZE_MAX / 24 ? SIZE_MAX : len * 24 + 32;
            est = est > SIZE_MAX - add ? SIZE_MAX : est + add;
            if (est >= cap_est) break;
        }
        for (size_t i = 0; est < cap_est && i < mgr->n_elems; i++) {
            const corepdf_struct_elem_t *e = &mgr->elems[i];
            size_t n_refs = e->n_mcids + e->n_kid_refs + e->n_objrs;
            size_t add = 128 + (e->ty != NULL ? strlen(e->ty) : 0) +
                         (e->alt != NULL ? strlen(e->alt) : 0) +
                         (e->title != NULL ? strlen(e->title) : 0);
            size_t refs = n_refs > SIZE_MAX / 24 ? SIZE_MAX : n_refs * 24;
            add = add > SIZE_MAX - refs ? SIZE_MAX : add + refs;
            est = est > SIZE_MAX - add ? SIZE_MAX : est + add;
        }
        if (est > cap_est) est = cap_est;
        st = corepdf_buf_reserve(&buf, est);
        if (st != COREPDF_OK) goto fail;
        corepdf_buf_reset(&buf);
    }

    /* Namespace. */
    st = corepdf_buf_push_str(&buf, "/Type /Namespace /NS ");
    if (st == COREPDF_OK) st = corepdf_push_pdf_string(&buf, "http://iso.org/pdf2/ssn");
    if (st == COREPDF_OK) st = buf_to_string(&buf, &objs[count].dict);
    if (st != COREPDF_OK) goto fail;
    objs[count].id = mgr->ns_id;
    count++;
    corepdf_buf_reset(&buf);

    /* StructTreeRoot. */
    st = corepdf_buf_push_str(&buf, "/Type /StructTreeRoot /K ");
    if (st == COREPDF_OK) st = push_ref_fast(&buf, mgr->doc_id);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&buf, " /ParentTree ");
    if (st == COREPDF_OK) st = push_ref_fast(&buf, mgr->pt_id);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&buf, " /Namespaces [");
    if (st == COREPDF_OK) st = push_ref_fast(&buf, mgr->ns_id);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&buf, "]");
    if (st == COREPDF_OK) st = buf_to_string(&buf, &objs[count].dict);
    if (st != COREPDF_OK) goto fail;
    objs[count].id = mgr->root_id;
    count++;
    corepdf_buf_reset(&buf);

    /* ParentTree. */
    st = build_parent_tree_dict(mgr, &buf);
    if (st == COREPDF_OK) st = buf_to_string(&buf, &objs[count].dict);
    if (st != COREPDF_OK) goto fail;
    objs[count].id = mgr->pt_id;
    count++;
    corepdf_buf_reset(&buf);

    /* StructElems, in insertion order. */
    for (size_t i = 0; i < mgr->n_elems; i++) {
        if (!elem_is_valid(&mgr->elems[i])) {
            st = COREPDF_ERR_INVALID;
            goto fail;
        }
        st = build_elem_dict(mgr, &mgr->elems[i], &buf);
        if (st == COREPDF_OK) st = buf_to_string(&buf, &objs[count].dict);
        if (st != COREPDF_OK) goto fail;
        objs[count].id = mgr->elem_ids[i];
        count++;
        corepdf_buf_reset(&buf);
    }

    corepdf_buf_free(&buf);
    *out = objs;
    *out_n = count;
    return COREPDF_OK;

fail:
    corepdf_buf_free(&buf);
    for (size_t i = 0; i < count; i++) {
        free(objs[i].dict);
        free(objs[i].stream);
    }
    free(objs);
    return st;
}

corepdf_status_t corepdf_struct_catalog_extra(corepdf_buf_t *buf, const corepdf_struct_manager_t *mgr) {
    if (buf == NULL || mgr == NULL) return COREPDF_ERR_INVALID;
    if (!mgr->enabled) return COREPDF_OK;
    corepdf_status_t st = corepdf_buf_push_str(
        buf, "/MarkInfo << /Marked true >> /Lang (en-US) /ViewerPreferences << /DisplayDocTitle true >> /StructTreeRoot ");
    if (st != COREPDF_OK) return st;
    st = corepdf_push_ref(buf, mgr->root_id);
    if (st != COREPDF_OK) return st;
    return corepdf_buf_push_str(buf, " ");
}
