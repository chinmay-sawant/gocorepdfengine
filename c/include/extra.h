#ifndef COREPDF_EXTRA_H
#define COREPDF_EXTRA_H

#include <stdint.h>
#include "buf.h"
#include "status.h"
#include "types.h"

/* Optional product features (Blood extra.blood, phase 7). */
typedef struct corepdf_bookmark {
    char *title; /* owned */
    uint64_t page_id;
    double y;
} corepdf_bookmark_t;

corepdf_status_t corepdf_add_outline(corepdf_doc_t *doc, const corepdf_bookmark_t *items,
                                     size_t n_items, uint64_t *out_root_id); /* 0 when no items */
corepdf_status_t corepdf_outline_catalog_extra(corepdf_buf_t *buf, uint64_t root_id);
corepdf_status_t corepdf_add_link_annot(corepdf_doc_t *doc, uint64_t page_id, corepdf_rect_t rect,
                                        const char *uri, uint64_t *out_id);

#endif /* COREPDF_EXTRA_H */
