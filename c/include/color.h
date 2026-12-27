#ifndef COREPDF_COLOR_H
#define COREPDF_COLOR_H

#include <stdint.h>
#include "buf.h"
#include "status.h"
#include "types.h"

/* Color + ICC profiles (Blood color.blood, phase 2/4). */
corepdf_rgb_t corepdf_rgb_black(void);
corepdf_rgb_t corepdf_rgb_white(void);
corepdf_status_t corepdf_parse_hex(corepdf_rgb_t *out, const char *text); /* "#RRGGBB" */
corepdf_rgb_t corepdf_must_hex(const char *text); /* black on malformed input */
corepdf_status_t corepdf_srgb_profile(corepdf_buf_t *out);
corepdf_status_t corepdf_gray_profile(corepdf_buf_t *out);
corepdf_status_t corepdf_add_srgb_obj(corepdf_doc_t *doc, uint64_t *out_id);
corepdf_status_t corepdf_add_gray_obj(corepdf_doc_t *doc, uint64_t *out_id);

#endif /* COREPDF_COLOR_H */
