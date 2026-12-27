#ifndef COREPDF_RENDER_H
#define COREPDF_RENDER_H

#include <stdbool.h>
#include "buf.h"
#include "font.h"
#include "layout.h"
#include "model.h"
#include "status.h"

/* Contract-note rendering (Blood render.blood, phase 8). watermark borrowed. */
typedef struct corepdf_render_opts {
    bool compliant;
    const char *watermark;
} corepdf_render_opts_t;

corepdf_status_t corepdf_build_table(const corepdf_contract_note_t *note, corepdf_table_layout_t *out);
corepdf_status_t corepdf_render_note(const corepdf_contract_note_t *note, const corepdf_render_opts_t *opts,
                                     corepdf_buf_t *out);
corepdf_status_t corepdf_render_note_reg(const corepdf_contract_note_t *note, const corepdf_render_opts_t *opts,
                                         corepdf_font_registry_t *reg, corepdf_buf_t *out);
corepdf_status_t corepdf_render_note_simple(const corepdf_contract_note_t *note, corepdf_buf_t *out);

#endif /* COREPDF_RENDER_H */
