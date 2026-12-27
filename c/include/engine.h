#ifndef COREPDF_ENGINE_H
#define COREPDF_ENGINE_H

#include <stddef.h>
#include <stdint.h>
#include "buf.h"
#include "font.h"
#include "status.h"
#include "types.h"

/* Orchestrator-owned assembly (Blood engine.blood). finish_pdf allocates
 * catalog/pages ids first, emits content + page objects, then catalog,
 * pages, optional Info (omitted under MODE_PDFA4), structure objects, and
 * builds the final bytes. title/author/lang are borrowed. */
typedef struct corepdf_finish_opts {
    corepdf_mode_t mode;
    const char *title, *author, *lang;
} corepdf_finish_opts_t;

corepdf_status_t corepdf_finish_pdf(corepdf_doc_t *doc, const corepdf_finish_opts_t *opts,
                                    const corepdf_page_spec_t *pages, size_t n_pages,
                                    const char *catalog_extra, corepdf_buf_t *out);
corepdf_status_t corepdf_generate_minimal_pdf(corepdf_buf_t *out, const char *text, corepdf_mode_t mode,
                                              double font_size, corepdf_font_registry_t *reg);
const char *corepdf_usage_text(void);

#endif /* COREPDF_ENGINE_H */
