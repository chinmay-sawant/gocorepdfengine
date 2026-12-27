#ifndef COREPDF_PDFA_H
#define COREPDF_PDFA_H

#include <stdint.h>
#include "buf.h"
#include "status.h"
#include "types.h"

/* PDF/A-4 OutputIntent + colorspace helpers (Blood pdfa.blood). */
corepdf_status_t corepdf_add_output_intent_obj(corepdf_doc_t *doc, uint64_t icc_id, uint64_t *out_id);
corepdf_status_t corepdf_push_output_intents_entry(corepdf_buf_t *buf, uint64_t oi_id);
corepdf_status_t corepdf_push_page_colorspace_extra(corepdf_buf_t *buf, uint64_t srgb_id, uint64_t gray_id);

#endif /* COREPDF_PDFA_H */
