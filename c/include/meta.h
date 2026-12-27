#ifndef COREPDF_META_H
#define COREPDF_META_H

#include <stdbool.h>
#include <stdint.h>
#include "buf.h"
#include "status.h"
#include "types.h"

/* XMP metadata (Blood meta.blood, phase 4/5). All cfg strings borrowed. */
typedef struct corepdf_xmp_cfg {
    const char *title, *author, *subject, *keywords, *creator, *producer;
    bool pdfa, pdfua;
    const char *date, *document_id, *instance_id;
} corepdf_xmp_cfg_t;

corepdf_status_t corepdf_xmp_bytes(corepdf_buf_t *out, const corepdf_xmp_cfg_t *cfg);
corepdf_status_t corepdf_add_xmp_obj(corepdf_doc_t *doc, const corepdf_xmp_cfg_t *cfg, uint64_t *out_id);
corepdf_status_t corepdf_now_iso8601(corepdf_buf_t *out); /* UTC, "YYYY-MM-DDTHH:MM:SSZ" */
corepdf_status_t corepdf_uuid_from(corepdf_buf_t *out, uint64_t seed);

#endif /* COREPDF_META_H */
