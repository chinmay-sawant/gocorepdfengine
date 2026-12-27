#ifndef COREPDF_STRUCTURE_H
#define COREPDF_STRUCTURE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "buf.h"
#include "status.h"
#include "types.h"

/* PDF/UA-2 structure tree (Blood structure.blood, phase 5). Strings in
 * elems are owned; arrays owned. add_element takes ownership of elem. */
typedef struct corepdf_struct_elem {
    char *ty; /* owned, e.g. "Document" */
    uint64_t parent;
    uint64_t *kid_refs; size_t n_kid_refs;
    uint64_t *mcids;    size_t n_mcids;
    uint64_t *objrs;    size_t n_objrs;
    uint64_t page_id;
    int64_t page_index;
    char *alt;   /* owned, may be NULL */
    char *title; /* owned, may be NULL */
} corepdf_struct_elem_t;

typedef struct corepdf_struct_manager {
    bool enabled;
    uint64_t ns_id, root_id, pt_id, doc_id, next_id;
    corepdf_struct_elem_t *elems; /* owned */
    size_t n_elems, cap_elems;
    uint64_t *elem_ids;           /* owned, parallel to elems */
    uint64_t **page_mcids;        /* owned per-page arrays */
    size_t *page_mcids_len;
    uint64_t **page_elems;
    size_t *page_elems_len;
    size_t n_pages;
} corepdf_struct_manager_t;

corepdf_status_t corepdf_struct_manager_init(corepdf_struct_manager_t *mgr, bool enabled, corepdf_doc_t *doc);
void corepdf_struct_manager_free(corepdf_struct_manager_t *mgr);
corepdf_status_t corepdf_struct_new_elem(corepdf_struct_elem_t *out, const char *ty, uint64_t parent);
void corepdf_struct_elem_free(corepdf_struct_elem_t *elem);
corepdf_status_t corepdf_struct_alloc_mcid(corepdf_struct_manager_t *mgr, uint64_t page_index, uint64_t *out_mcid);
corepdf_status_t corepdf_struct_add_element(corepdf_struct_manager_t *mgr, corepdf_doc_t *doc,
                                            corepdf_struct_elem_t *elem); /* takes ownership */
corepdf_status_t corepdf_struct_build_objects(const corepdf_struct_manager_t *mgr,
                                              corepdf_obj_t **out, size_t *out_n); /* caller frees each obj */
void corepdf_struct_free_objects(corepdf_obj_t *objs, size_t n);
corepdf_status_t corepdf_struct_catalog_extra(corepdf_buf_t *buf, const corepdf_struct_manager_t *mgr);
int64_t corepdf_struct_page_parents(const corepdf_struct_manager_t *mgr, int64_t page_index);

#endif /* COREPDF_STRUCTURE_H */
