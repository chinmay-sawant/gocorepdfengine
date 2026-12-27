#ifndef COREPDF_LAYOUT_H
#define COREPDF_LAYOUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "buf.h"
#include "font.h"
#include "status.h"
#include "types.h"

/* Layout primitives (Blood layout.blood, phase 2/8). Cell/row/table
 * strings are owned by the structs; free with the *_free helpers. */
typedef struct corepdf_border_style {
    double width;
    corepdf_rgb_t color;
    bool left, right, top, bottom;
} corepdf_border_style_t;

typedef struct corepdf_cell {
    char *text; /* owned */
    char *font; /* owned */
    double size;
    corepdf_rgb_t fg, bg;
    bool has_bg;
    double pad;
    corepdf_border_style_t border;
    double width, height;
} corepdf_cell_t;

typedef struct corepdf_row {
    corepdf_cell_t *cells; /* owned */
    size_t n_cells;
    double height;
} corepdf_row_t;

typedef struct corepdf_table_layout {
    corepdf_row_t *rows; /* owned */
    size_t n_rows;
} corepdf_table_layout_t;

typedef struct corepdf_cell_props {
    char *font; /* owned */
    double size;
    bool bold, italic;
    uint64_t align; /* COREPDF_ALIGN_* */
    bool bl, br, bt, bb;
} corepdf_cell_props_t;

typedef struct corepdf_flow_state {
    corepdf_buf_t *pages; /* owned array of per-page content buffers */
    size_t n_pages, cap_pages;
    double y, x, right, top, bottom, page_w, page_h;
} corepdf_flow_state_t;

void corepdf_default_border(corepdf_border_style_t *out);
corepdf_status_t corepdf_styled_cell(corepdf_cell_t *out, const char *text, const char *font, double size,
                                     corepdf_rgb_t fg, corepdf_rgb_t bg, bool has_bg, double w, double h);
void corepdf_cell_free(corepdf_cell_t *cell);
void corepdf_row_free(corepdf_row_t *row);
void corepdf_table_layout_free(corepdf_table_layout_t *tbl);
corepdf_status_t corepdf_parse_props(corepdf_cell_props_t *out, const char *props);
void corepdf_cell_props_free(corepdf_cell_props_t *props);
double corepdf_text_width(const char *text, double size);
corepdf_status_t corepdf_wrap_text(const char *text, double size, double max_width,
                                   char ***out_lines, size_t *out_n); /* caller frees lines */
void corepdf_free_lines(char **lines, size_t n);

corepdf_status_t corepdf_flow_init(corepdf_flow_state_t *fl, double page_w, double page_h,
                                   double x, double right, double top, double bottom);
void corepdf_flow_free(corepdf_flow_state_t *fl);
corepdf_status_t corepdf_flow_table(corepdf_flow_state_t *fl, corepdf_font_registry_t *reg,
                                    const corepdf_table_layout_t *tbl, bool embed);
corepdf_status_t corepdf_flow_text(corepdf_flow_state_t *fl, corepdf_font_registry_t *reg,
                                   const char *text, const char *font, double size, bool embed);
corepdf_status_t corepdf_flow_spacer(corepdf_flow_state_t *fl, double h);
corepdf_status_t corepdf_add_watermark(corepdf_buf_t *out, const char *content, const char *text,
                                       const char *font_name, double page_w, double page_h);
corepdf_status_t corepdf_add_watermark_embed(corepdf_buf_t *out, const char *content, const char *text,
                                             const char *font_name, double page_w, double page_h, bool embed);
corepdf_status_t corepdf_finish_flow_pages(corepdf_flow_state_t *fl, corepdf_font_registry_t *reg,
                                           const char *footer, bool embed,
                                           corepdf_buf_t **out_pages, size_t *out_n); /* caller frees */

#endif /* COREPDF_LAYOUT_H */
