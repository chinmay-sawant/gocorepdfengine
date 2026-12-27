#ifndef COREPDF_DOC_H
#define COREPDF_DOC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "buf.h"
#include "status.h"
#include "types.h"

/* Document shell + assembler (Blood doc.blood). All functions copy the
 * caller's dict/stream bytes; the doc owns its copies. Objects are kept
 * sorted by id. */
void corepdf_doc_init(corepdf_doc_t *doc, corepdf_mode_t mode);
void corepdf_doc_free(corepdf_doc_t *doc);

corepdf_status_t corepdf_doc_alloc_id(corepdf_doc_t *doc, uint64_t *out_id);
corepdf_status_t corepdf_doc_add_obj(corepdf_doc_t *doc, const char *dict_inner, uint64_t *out_id);
corepdf_status_t corepdf_doc_add_obj_at(corepdf_doc_t *doc, uint64_t id, const char *dict_inner);
corepdf_status_t corepdf_doc_add_stream_obj(corepdf_doc_t *doc, const char *dict_inner,
                                            const unsigned char *stream, size_t stream_len,
                                            bool compress, uint64_t *out_id);
corepdf_status_t corepdf_doc_add_stream_obj_at(corepdf_doc_t *doc, uint64_t id,
                                               const char *dict_inner,
                                               const unsigned char *stream, size_t stream_len,
                                               bool compress);
bool corepdf_doc_has_mode(const corepdf_doc_t *doc, corepdf_mode_t mode);
/* Assembler: sorted objects, xref(10-digit offsets), trailer /Size /Root
 * /ID (fixed <c55c...e56> twice), startxref, %%EOF. zlib-deflates streams
 * with compress=true. */
corepdf_status_t corepdf_doc_build_pdf(const corepdf_doc_t *doc, corepdf_buf_t *out);

#endif /* COREPDF_DOC_H */
