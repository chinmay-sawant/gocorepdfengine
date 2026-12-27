#include "extra.h"

#include <stdint.h>
#include <stdlib.h>

#include "doc.h"
#include "write.h"

/* NUL-terminate buf so it can be handed to the doc as a C string
 * (corepdf_doc_add_obj_at copies it via strlen). */
static corepdf_status_t buf_finish(corepdf_buf_t *buf) {
    return corepdf_buf_push_byte(buf, (unsigned char)'\0');
}

corepdf_status_t corepdf_add_outline(corepdf_doc_t *doc, const corepdf_bookmark_t *items,
                                     size_t n_items, uint64_t *out_root_id) {
    if (doc == NULL || out_root_id == NULL) return COREPDF_ERR_INVALID;
    if (n_items == 0) {
        *out_root_id = 0;
        return COREPDF_OK;
    }
    if (items == NULL) return COREPDF_ERR_INVALID;
    /* Validate everything up front so a bad item fails before any
     * object is added. items is borrowed: never freed here. */
    for (size_t i = 0; i < n_items; i++) {
        if (items[i].title == NULL) return COREPDF_ERR_INVALID;
        double scaled = items[i].y * 100.0;
        if (!(scaled > -9.0e18 && scaled < 9.0e18)) return COREPDF_ERR_RANGE;
    }
    if (n_items > SIZE_MAX / sizeof(uint64_t)) return COREPDF_ERR_RANGE;
    uint64_t *ids = (uint64_t *)malloc(n_items * sizeof(*ids));
    if (ids == NULL) return COREPDF_ERR_NOMEM;

    /* Alloc root + all item ids first so Prev/Next can reference
     * siblings that are not added yet (Blood extra.blood). */
    uint64_t root_id = 0;
    corepdf_status_t st = corepdf_doc_alloc_id(doc, &root_id);
    for (size_t i = 0; st == COREPDF_OK && i < n_items; i++) {
        st = corepdf_doc_alloc_id(doc, &ids[i]);
    }

    corepdf_buf_t dict;
    corepdf_buf_init(&dict);
    if (st == COREPDF_OK) {
        st = corepdf_buf_push_fmt(&dict, "/Type /Outlines /Count %zu /First %llu 0 R /Last %llu 0 R",
                                  n_items, (unsigned long long)ids[0],
                                  (unsigned long long)ids[n_items - 1]);
    }
    if (st == COREPDF_OK) {
        st = buf_finish(&dict);
        if (st == COREPDF_OK) st = corepdf_doc_add_obj_at(doc, root_id, (char *)dict.data);
    }
    for (size_t i = 0; st == COREPDF_OK && i < n_items; i++) {
        corepdf_buf_reset(&dict);
        st = corepdf_buf_push_str(&dict, "/Title ");
        if (st == COREPDF_OK) st = corepdf_push_pdf_string(&dict, items[i].title);
        if (st == COREPDF_OK) {
            st = corepdf_buf_push_fmt(&dict, " /Parent %llu 0 R", (unsigned long long)root_id);
        }
        if (st == COREPDF_OK && i > 0) {
            st = corepdf_buf_push_fmt(&dict, " /Prev %llu 0 R", (unsigned long long)ids[i - 1]);
        }
        if (st == COREPDF_OK && i + 1 < n_items) {
            st = corepdf_buf_push_fmt(&dict, " /Next %llu 0 R", (unsigned long long)ids[i + 1]);
        }
        if (st == COREPDF_OK) {
            st = corepdf_buf_push_fmt(&dict, " /Dest [%llu 0 R /XYZ 0 ",
                                      (unsigned long long)items[i].page_id);
        }
        if (st == COREPDF_OK) st = corepdf_push_fmt_num(&dict, items[i].y);
        if (st == COREPDF_OK) st = corepdf_buf_push_str(&dict, " null]");
        if (st == COREPDF_OK) st = buf_finish(&dict);
        if (st == COREPDF_OK) st = corepdf_doc_add_obj_at(doc, ids[i], (char *)dict.data);
    }
    corepdf_buf_free(&dict);
    free(ids);
    if (st == COREPDF_OK) *out_root_id = root_id;
    return st;
}

corepdf_status_t corepdf_outline_catalog_extra(corepdf_buf_t *buf, uint64_t root_id) {
    if (buf == NULL) return COREPDF_ERR_INVALID;
    if (root_id == 0) return COREPDF_OK;
    return corepdf_buf_push_fmt(buf, " /Outlines %llu 0 R", (unsigned long long)root_id);
}

corepdf_status_t corepdf_add_link_annot(corepdf_doc_t *doc, uint64_t page_id, corepdf_rect_t rect,
                                        const char *uri, uint64_t *out_id) {
    if (doc == NULL || uri == NULL || out_id == NULL) return COREPDF_ERR_INVALID;
    if (page_id == 0) return COREPDF_ERR_INVALID;
    uint64_t id = 0;
    corepdf_status_t st = corepdf_doc_alloc_id(doc, &id);
    if (st != COREPDF_OK) return st;

    corepdf_buf_t dict;
    corepdf_buf_init(&dict);
    st = corepdf_buf_push_str(&dict, "/Type /Annot /Subtype /Link /Rect [");
    if (st == COREPDF_OK) st = corepdf_push_fmt_num(&dict, rect.x);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&dict, " ");
    if (st == COREPDF_OK) st = corepdf_push_fmt_num(&dict, rect.y);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&dict, " ");
    if (st == COREPDF_OK) st = corepdf_push_fmt_num(&dict, rect.x + rect.w);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&dict, " ");
    if (st == COREPDF_OK) st = corepdf_push_fmt_num(&dict, rect.y + rect.h);
    if (st == COREPDF_OK) {
        st = corepdf_buf_push_fmt(&dict, "] /Border [0 0 0] /P %llu 0 R /A << /S /URI /URI ",
                                  (unsigned long long)page_id);
    }
    if (st == COREPDF_OK) st = corepdf_push_pdf_string(&dict, uri);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&dict, " >>");
    if (st == COREPDF_OK) st = buf_finish(&dict);
    if (st == COREPDF_OK) st = corepdf_doc_add_obj_at(doc, id, (char *)dict.data);
    corepdf_buf_free(&dict);
    if (st == COREPDF_OK) *out_id = id;
    return st;
}
