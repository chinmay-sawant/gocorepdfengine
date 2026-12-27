#ifndef COREPDF_PAGE_H
#define COREPDF_PAGE_H

#include <stddef.h>
#include <stdint.h>
#include "buf.h"
#include "status.h"
#include "types.h"

/* Page/pages/catalog/info dict builders (Blood page.blood). Dict INNER
 * text only, appended to buf. */
corepdf_status_t corepdf_push_page_dict(corepdf_buf_t *buf, const corepdf_page_spec_t *spec,
                                        uint64_t pages_id, uint64_t content_id);
corepdf_status_t corepdf_push_pages_dict(corepdf_buf_t *buf, const uint64_t *kids, size_t n_kids);
corepdf_status_t corepdf_push_catalog_dict(corepdf_buf_t *buf, uint64_t pages_id, const char *extra);
corepdf_status_t corepdf_push_info_dict(corepdf_buf_t *buf, const char *title, const char *author);

#endif /* COREPDF_PAGE_H */
