#include "layout.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "content.h"

/* Layout primitives ported from blood/layout.blood (Go refs:
 * engine/layout/{layout,props,table}.go where Blood delegates).
 * Flow drawing goes through the content operators and font
 * track/resource calls; their statuses propagate (Blood's
 * track/resource are infallible no-op/"" on unknown fonts, so the
 * font module must keep those semantics for flow to fall back to
 * "F1"). On any error the flow state is left valid and leak-free:
 * the in-progress page is pushed back before returning. */

static bool mul_overflow(size_t a, size_t b) {
    return b != 0 && a > SIZE_MAX / b;
}

static char *dup_bytes(const char *s, size_t len) {
    if (len == SIZE_MAX) return NULL;
    char *copy = (char *)malloc(len + 1);
    if (copy == NULL) return NULL;
    if (len != 0) memcpy(copy, s, len);
    copy[len] = '\0';
    return copy;
}

static char *dup_str(const char *s) {
    return dup_bytes(s, strlen(s));
}

/* ---------- border / cell / row / table (owned strings/arrays) ---------- */

void corepdf_default_border(corepdf_border_style_t *out) {
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));
    out->width = 0.5; /* color stays 0,0,0 */
    out->left = out->right = out->top = out->bottom = true;
}

corepdf_status_t corepdf_styled_cell(corepdf_cell_t *out, const char *text, const char *font, double size,
                                     corepdf_rgb_t fg, corepdf_rgb_t bg, bool has_bg, double w, double h) {
    if (out == NULL || text == NULL || font == NULL) return COREPDF_ERR_INVALID;
    char *text_copy = dup_str(text);
    if (text_copy == NULL) return COREPDF_ERR_NOMEM;
    char *font_copy = dup_str(font);
    if (font_copy == NULL) {
        free(text_copy);
        return COREPDF_ERR_NOMEM;
    }
    memset(out, 0, sizeof(*out));
    out->text = text_copy;
    out->font = font_copy;
    out->size = size;
    out->fg = fg;
    out->bg = bg;
    out->has_bg = has_bg;
    out->pad = 4.0;
    corepdf_default_border(&out->border);
    out->width = w;
    out->height = h;
    return COREPDF_OK;
}

void corepdf_cell_free(corepdf_cell_t *cell) {
    if (cell == NULL) return;
    free(cell->text);
    free(cell->font);
    memset(cell, 0, sizeof(*cell));
}

void corepdf_row_free(corepdf_row_t *row) {
    if (row == NULL) return;
    if (row->cells != NULL) {
        for (size_t i = 0; i < row->n_cells; i++) corepdf_cell_free(&row->cells[i]);
    }
    free(row->cells);
    memset(row, 0, sizeof(*row));
}

void corepdf_table_layout_free(corepdf_table_layout_t *tbl) {
    if (tbl == NULL) return;
    if (tbl->rows != NULL) {
        for (size_t i = 0; i < tbl->n_rows; i++) corepdf_row_free(&tbl->rows[i]);
    }
    free(tbl->rows);
    memset(tbl, 0, sizeof(*tbl));
}

/* ---------- cell props parsing (Blood parse_props grammar) ---------- */

typedef struct slice_ref {
    const char *ptr;
    size_t len;
} slice_ref_t;

static bool slice_eq(slice_ref_t part, const char *lit) {
    size_t n = strlen(lit);
    return part.len == n && (n == 0 || memcmp(part.ptr, lit, n) == 0);
}

static bool slice_contains(slice_ref_t part, const char *needle) {
    size_t nlen = strlen(needle);
    if (nlen == 0) return true;
    if (part.len < nlen) return false;
    for (size_t i = 0; i + nlen <= part.len; i++) {
        if (memcmp(part.ptr + i, needle, nlen) == 0) return true;
    }
    return false;
}

static bool border_on(slice_ref_t part) {
    return slice_eq(part, "1") || slice_eq(part, "true");
}

/* Blood layout_default_props; font dup may fail with NOMEM. */
static corepdf_status_t props_set_default(corepdf_cell_props_t *out) {
    char *font = dup_str("Helvetica");
    if (font == NULL) return COREPDF_ERR_NOMEM;
    memset(out, 0, sizeof(*out));
    out->font = font;
    out->size = 10.0;
    out->bold = false;
    out->italic = false;
    out->align = (uint64_t)COREPDF_ALIGN_LEFT;
    out->bl = out->br = out->bt = out->bb = true;
    return COREPDF_OK;
}

corepdf_status_t corepdf_parse_props(corepdf_cell_props_t *out, const char *props) {
    if (out == NULL || props == NULL) return COREPDF_ERR_INVALID;
    /* Build into a temp and assign only on success (out untouched on NOMEM). */
    corepdf_cell_props_t tmp;
    corepdf_status_t st = props_set_default(&tmp);
    if (st != COREPDF_OK) return st;
    if (props[0] == '\0') {
        *out = tmp;
        return COREPDF_OK;
    }
    /* Split on ':' keeping empty fields; Blood requires exactly 8 parts,
     * otherwise it returns the defaults (also for garbage input). */
    slice_ref_t parts[8];
    size_t n_parts = 0;
    size_t len = strlen(props);
    size_t start = 0;
    for (size_t i = 0; i <= len; i++) {
        if (i == len || props[i] == ':') {
            if (n_parts < 8) {
                parts[n_parts].ptr = props + start;
                parts[n_parts].len = i - start;
            }
            n_parts++;
            start = i + 1;
        }
    }
    if (n_parts != 8) {
        *out = tmp;
        return COREPDF_OK;
    }
    if (parts[0].len > 0) {
        char *font = dup_bytes(parts[0].ptr, parts[0].len);
        if (font == NULL) {
            free(tmp.font);
            return COREPDF_ERR_NOMEM;
        }
        free(tmp.font);
        tmp.font = font;
    }
    /* Size: strict strtod over a NUL-terminated copy; parse failure -> 10. */
    char *size_text = dup_bytes(parts[1].ptr, parts[1].len);
    if (size_text == NULL) {
        free(tmp.font);
        return COREPDF_ERR_NOMEM;
    }
    {
        char *end = NULL;
        double parsed = strtod(size_text, &end);
        if (end != size_text && end != NULL && *end == '\0') tmp.size = parsed;
    }
    free(size_text);
    /* Style: word forms or the 3-char digit form "110" (bold, italic, _). */
    {
        slice_ref_t style = parts[2];
        bool bold_word = slice_contains(style, "bold") || slice_contains(style, "Bold") ||
                         slice_contains(style, "BOLD");
        bool italic_word = slice_contains(style, "italic") || slice_contains(style, "Italic") ||
                           slice_contains(style, "ITALIC") || slice_contains(style, "oblique") ||
                           slice_contains(style, "Oblique") || slice_contains(style, "OBLIQUE");
        bool bold_digit = style.len == 3 && style.ptr[0] == '1';
        bool italic_digit = style.len == 3 && style.ptr[1] == '1';
        tmp.bold = bold_word || bold_digit;
        tmp.italic = italic_word || italic_digit;
    }
    if (slice_eq(parts[3], "center") || slice_eq(parts[3], "centre")) {
        tmp.align = (uint64_t)COREPDF_ALIGN_CENTER;
    } else if (slice_eq(parts[3], "right")) {
        tmp.align = (uint64_t)COREPDF_ALIGN_RIGHT;
    } else {
        tmp.align = (uint64_t)COREPDF_ALIGN_LEFT;
    }
    tmp.bl = border_on(parts[4]);
    tmp.br = border_on(parts[5]);
    tmp.bt = border_on(parts[6]);
    tmp.bb = border_on(parts[7]);
    *out = tmp;
    return COREPDF_OK;
}

void corepdf_cell_props_free(corepdf_cell_props_t *props) {
    if (props == NULL) return;
    free(props->font);
    memset(props, 0, sizeof(*props));
}

/* ---------- text metrics and wrapping (Blood algorithm) ---------- */

/* Blood counts runes (codepoints), not bytes: "héllo" == "hello".
 * Count UTF-8 leading bytes; continuation bytes are 10xxxxxx. */
static size_t count_runes(const char *text) {
    size_t count = 0;
    for (size_t i = 0; text[i] != '\0'; i++) {
        if (((unsigned char)text[i] & 0xC0u) != 0x80u) count++;
    }
    return count;
}

/* The one-line test wrap_text applies, evaluated from a precomputed
 * rune count (same arithmetic order as corepdf_text_width). */
static bool fits_one_line(size_t runes, double size, double max_width) {
    return max_width <= 0.0 || (double)runes * size * 0.52 <= max_width;
}

double corepdf_text_width(const char *text, double size) {
    if (text == NULL) return 0.0;
    return (double)count_runes(text) * size * 0.52;
}

typedef struct lines_vec {
    char **v;
    size_t n;
    size_t cap;
} lines_vec_t;

static corepdf_status_t lines_push(lines_vec_t *lv, char *owned) {
    if (lv == NULL) return COREPDF_ERR_INVALID;
    if (lv->n == SIZE_MAX) return COREPDF_ERR_RANGE;
    if (lv->n == lv->cap) {
        size_t need = lv->n + 1;
        size_t new_cap = lv->cap != 0 ? lv->cap : 4;
        while (new_cap < need) {
            if (new_cap > SIZE_MAX / 2) {
                new_cap = need;
                break;
            }
            new_cap *= 2;
        }
        if (mul_overflow(new_cap, sizeof(char *))) return COREPDF_ERR_RANGE;
        char **next = (char **)realloc(lv->v, new_cap * sizeof(char *));
        if (next == NULL) return COREPDF_ERR_NOMEM;
        lv->v = next;
        lv->cap = new_cap;
    }
    lv->v[lv->n++] = owned;
    return COREPDF_OK;
}

/* Copy text[from..to) as a new owned line; frees the copy on push error. */
static corepdf_status_t lines_push_slice(lines_vec_t *lv, const char *text, size_t from,
                                         size_t to) {
    char *line = dup_bytes(text + from, to - from);
    if (line == NULL) return COREPDF_ERR_NOMEM;
    corepdf_status_t st = lines_push(lv, line);
    if (st != COREPDF_OK) free(line);
    return st;
}

corepdf_status_t corepdf_wrap_text(const char *text, double size, double max_width,
                                   char ***out_lines, size_t *out_n) {
    if (text == NULL || out_lines == NULL || out_n == NULL) return COREPDF_ERR_INVALID;
    const double factor = 0.52;
    /* One pass for byte length and rune count (the old code scanned for
     * text_width, rescanned for the rune total, then built a heap
     * offsets table). */
    size_t len = 0;
    size_t total = 0;
    for (size_t i = 0; text[i] != '\0'; i++) {
        len++;
        if (((unsigned char)text[i] & 0xC0u) != 0x80u) total++;
    }
    if (max_width <= 0.0 || (double)total * size * factor <= max_width) {
        char **lines = (char **)malloc(sizeof(char *));
        if (lines == NULL) return COREPDF_ERR_NOMEM;
        lines[0] = dup_bytes(text, len);
        if (lines[0] == NULL) {
            free(lines);
            return COREPDF_ERR_NOMEM;
        }
        *out_lines = lines;
        *out_n = 1;
        return COREPDF_OK;
    }
    /* Byte-domain form of the Blood rune algorithm: a space byte (0x20)
     * can only be a rune start, so no offsets table is needed. Each
     * line scan walks runes from the line start until the first rune
     * that exceeds max_width (the old `end`), remembering the last
     * space rune with index in (start, end-1]. Slices begin/end at
     * rune starts (or len), so they never split a rune. */
    lines_vec_t lv;
    lv.v = NULL;
    lv.n = 0;
    lv.cap = 0;
    corepdf_status_t st = COREPDF_OK;
    size_t start_byte = 0;
    size_t start_rune = 0;
    while (start_rune < total) {
        if (total - start_rune == 1) {
            st = lines_push_slice(&lv, text, start_byte, len);
            break;
        }
        const size_t line_start = start_byte;
        size_t p = start_byte;
        size_t idx = start_rune;
        bool found_space = false;
        size_t space_byte = 0;
        size_t space_rune = 0;
        bool exceeded = false;
        size_t exceed_byte = 0;
        size_t exceed_rune = 0;
        while (p < len) {
            unsigned char b = (unsigned char)text[p];
            if ((b & 0xC0u) != 0x80u) {
                if (b == (unsigned char)' ' && idx > start_rune) {
                    found_space = true;
                    space_byte = p;
                    space_rune = idx;
                }
                if ((double)(idx - start_rune + 1) * size * factor > max_width) {
                    exceeded = true;
                    exceed_byte = p;
                    exceed_rune = idx;
                    break;
                }
                idx++;
            }
            p++;
        }
        if (!exceeded) {
            st = lines_push_slice(&lv, text, line_start, len);
            break;
        }
        size_t emit_end;
        size_t next_byte;
        size_t next_rune;
        if (found_space) {
            emit_end = space_byte;
            next_byte = space_byte;
            next_rune = space_rune;
        } else if (exceed_rune > start_rune) {
            /* No space: hard break at the fit limit (old break_at=end-1):
             * emit every fitting rune, resume at the exceeding rune. */
            emit_end = exceed_byte;
            next_byte = exceed_byte;
            next_rune = exceed_rune;
        } else {
            /* The first rune alone exceeds: emit just it (old code bumps
             * break_at from start to start+1 in this case). */
            emit_end = line_start + 1;
            while (emit_end < len && (((unsigned char)text[emit_end] & 0xC0u) == 0x80u)) {
                emit_end++;
            }
            next_byte = emit_end;
            next_rune = start_rune + 1;
        }
        st = lines_push_slice(&lv, text, line_start, emit_end);
        if (st != COREPDF_OK) break;
        start_byte = next_byte;
        start_rune = next_rune;
        while (start_rune < total && text[start_byte] == ' ') {
            start_rune++;
            start_byte++;
        }
    }
    if (st != COREPDF_OK) {
        corepdf_free_lines(lv.v, lv.n);
        return st;
    }
    *out_lines = lv.v;
    *out_n = lv.n;
    return COREPDF_OK;
}

void corepdf_free_lines(char **lines, size_t n) {
    if (lines == NULL) return;
    for (size_t i = 0; i < n; i++) free(lines[i]);
    free(lines);
}

/* ---------- multi-page flow state ---------- */

static corepdf_status_t flow_ensure_capacity(corepdf_flow_state_t *fl, size_t need) {
    if (need <= fl->cap_pages) return COREPDF_OK;
    size_t new_cap = fl->cap_pages != 0 ? fl->cap_pages : 4;
    while (new_cap < need) {
        if (new_cap > SIZE_MAX / 2) {
            new_cap = need;
            break;
        }
        new_cap *= 2;
    }
    if (mul_overflow(new_cap, sizeof(corepdf_buf_t))) return COREPDF_ERR_RANGE;
    corepdf_buf_t *next = (corepdf_buf_t *)realloc(fl->pages, new_cap * sizeof(corepdf_buf_t));
    if (next == NULL) return COREPDF_ERR_NOMEM;
    memset(next + fl->cap_pages, 0, (new_cap - fl->cap_pages) * sizeof(corepdf_buf_t));
    fl->pages = next;
    fl->cap_pages = new_cap;
    return COREPDF_OK;
}

/* Moves *buf into the next page slot; on failure *buf is untouched. */
static corepdf_status_t flow_push_buf(corepdf_flow_state_t *fl, corepdf_buf_t *buf) {
    if (fl->n_pages == SIZE_MAX) return COREPDF_ERR_RANGE;
    corepdf_status_t st = flow_ensure_capacity(fl, fl->n_pages + 1);
    if (st != COREPDF_OK) return st;
    fl->pages[fl->n_pages++] = *buf;
    corepdf_buf_init(buf);
    return COREPDF_OK;
}

static corepdf_status_t flow_push_empty(corepdf_flow_state_t *fl) {
    corepdf_buf_t empty;
    corepdf_buf_init(&empty);
    return flow_push_buf(fl, &empty);
}

/* Moves the last page (or an empty buffer) into *out. */
static void flow_pop_buf(corepdf_flow_state_t *fl, corepdf_buf_t *out) {
    corepdf_buf_init(out);
    if (fl->n_pages > 0) {
        fl->n_pages--;
        *out = fl->pages[fl->n_pages];
        corepdf_buf_init(&fl->pages[fl->n_pages]);
    }
}

/* Blood new_flow invariant: at least one (empty) current page. After this,
 * popping the current page frees a slot, so pushing it back never needs
 * to grow the array. */
static corepdf_status_t flow_ensure_current(corepdf_flow_state_t *fl) {
    if (fl->n_pages > 0) return COREPDF_OK;
    return flow_push_empty(fl);
}

static void flow_load_at(corepdf_flow_state_t *fl, size_t idx, corepdf_content_t *cb) {
    cb->buf = fl->pages[idx];
    corepdf_buf_init(&fl->pages[idx]);
}

static void flow_store_at(corepdf_flow_state_t *fl, size_t idx, corepdf_content_t *cb) {
    fl->pages[idx] = cb->buf;
    corepdf_buf_init(&cb->buf);
}

/* Restores the in-progress page while returning an error. Push-back only
 * fails if a page-break growth already failed; then free to stay leak-free. */
static void flow_restore_current(corepdf_flow_state_t *fl, corepdf_content_t *cb) {
    if (flow_push_buf(fl, &cb->buf) != COREPDF_OK) corepdf_buf_free(&cb->buf);
}

corepdf_status_t corepdf_flow_init(corepdf_flow_state_t *fl, double page_w, double page_h,
                                   double x, double right, double top, double bottom) {
    if (fl == NULL) return COREPDF_ERR_INVALID;
    memset(fl, 0, sizeof(*fl));
    /* Blood new_flow: pages = [""], y = top. */
    corepdf_buf_t *pages = (corepdf_buf_t *)calloc(1, sizeof(corepdf_buf_t));
    if (pages == NULL) return COREPDF_ERR_NOMEM;
    corepdf_buf_init(&pages[0]);
    fl->pages = pages;
    fl->n_pages = 1;
    fl->cap_pages = 1;
    fl->page_w = page_w;
    fl->page_h = page_h;
    fl->x = x;
    fl->right = right;
    fl->top = top;
    fl->bottom = bottom;
    fl->y = top;
    return COREPDF_OK;
}

void corepdf_flow_free(corepdf_flow_state_t *fl) {
    if (fl == NULL) return;
    for (size_t i = 0; i < fl->n_pages; i++) corepdf_buf_free(&fl->pages[i]);
    free(fl->pages);
    memset(fl, 0, sizeof(*fl));
}

/* ---------- drawing helpers (Blood layout_draw_text_line / border_line) ---------- */

/* Resource name for a font, falling back to "F1" when the registry has no
 * name for it (Blood: resource_name_for may return ""). Returned string is
 * malloc'd; caller frees. Registry errors propagate. */
static corepdf_status_t resolve_font_res(const corepdf_font_registry_t *reg, const char *font_name,
                                         char **out_res) {
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    corepdf_status_t st = corepdf_font_resource_name(&buf, reg, font_name);
    if (st != COREPDF_OK) {
        corepdf_buf_free(&buf);
        return st;
    }
    if (buf.len == 0) {
        *out_res = dup_str("F1");
    } else {
        *out_res = dup_bytes((const char *)buf.data, buf.len);
    }
    corepdf_buf_free(&buf);
    return *out_res != NULL ? COREPDF_OK : COREPDF_ERR_NOMEM;
}

static corepdf_status_t draw_text_line(corepdf_content_t *cb, const char *res, const char *txt,
                                       double size, corepdf_rgb_t color, double x, double y, bool embed) {
    corepdf_status_t st = corepdf_c_rg(cb, color.r, color.g, color.b);
    if (st == COREPDF_OK) st = corepdf_c_bt(cb);
    if (st == COREPDF_OK) st = corepdf_c_tf(cb, res, size);
    if (st == COREPDF_OK) st = corepdf_c_td(cb, x, y);
    if (st == COREPDF_OK) st = embed ? corepdf_c_tj_cid(cb, txt) : corepdf_c_tj(cb, txt);
    if (st == COREPDF_OK) st = corepdf_c_et(cb);
    return st;
}

static corepdf_status_t draw_border_line(corepdf_content_t *cb, corepdf_rgb_t color, double width,
                                         double x1, double y1, double x2, double y2) {
    corepdf_status_t st = corepdf_c_RG(cb, color.r, color.g, color.b);
    if (st == COREPDF_OK) st = corepdf_c_w(cb, width);
    if (st == COREPDF_OK) st = corepdf_c_m(cb, x1, y1);
    if (st == COREPDF_OK) st = corepdf_c_l(cb, x2, y2);
    if (st == COREPDF_OK) st = corepdf_c_S(cb);
    return st;
}

/* ---------- flow_table / flow_text / flow_spacer ---------- */

corepdf_status_t corepdf_flow_table(corepdf_flow_state_t *fl, corepdf_font_registry_t *reg,
                                    const corepdf_table_layout_t *tbl, bool embed) {
    if (fl == NULL || reg == NULL || tbl == NULL) return COREPDF_ERR_INVALID;
    if (tbl->n_rows > 0 && tbl->rows == NULL) return COREPDF_ERR_INVALID;
    for (size_t r = 0; r < tbl->n_rows; r++) {
        const corepdf_row_t *row = &tbl->rows[r];
        if (row->n_cells > 0 && row->cells == NULL) return COREPDF_ERR_INVALID;
        for (size_t c = 0; c < row->n_cells; c++) {
            if (row->cells[c].text == NULL || row->cells[c].font == NULL) return COREPDF_ERR_INVALID;
        }
    }
    corepdf_status_t st = flow_ensure_current(fl);
    if (st != COREPDF_OK) return st;
    corepdf_buf_t cur;
    flow_pop_buf(fl, &cur);
    corepdf_content_t cb;
    cb.buf = cur;
    bool cb_owns = true;
    const double lead_f = 1.3;
    const double two_f = 2.0;
    const double content_w = fl->right - fl->x;
    /* Resource-name cache: consecutive cells usually share one font, so
     * resolve_font_res (buffer + dup) runs once per font run, not per
     * cell. Owned here; freed after the row loop. */
    char *cached_font = NULL;
    char *cached_res = NULL;
    for (size_t ri = 0; ri < tbl->n_rows; ri++) {
        const corepdf_row_t *row = &tbl->rows[ri];
        const size_t n_cells = row->n_cells;
        /* Typical rows are narrow: keep the per-row arrays on the stack
         * (the old code malloc'd three arrays per row). Heap only above
         * the stack capacity. `single[ci]` marks cells drawn straight
         * from cell->text with no wrap allocation at all. */
        double widths_stack[16];
        char **cell_lines_stack[16];
        size_t cell_nlines_stack[16];
        bool single_stack[16];
        double *widths = NULL;
        char ***cell_lines = NULL;
        size_t *cell_nlines = NULL;
        bool *single = NULL;
        bool heap_arrays = false;
        st = COREPDF_OK;
        if (n_cells > 0) {
            if (n_cells <= 16) {
                widths = widths_stack;
                cell_lines = cell_lines_stack;
                cell_nlines = cell_nlines_stack;
                single = single_stack;
                for (size_t ci = 0; ci < n_cells; ci++) {
                    cell_lines[ci] = NULL;
                    cell_nlines[ci] = 0;
                    single[ci] = false;
                }
            } else if (mul_overflow(n_cells, sizeof(double)) ||
                       mul_overflow(n_cells, sizeof(char **)) ||
                       mul_overflow(n_cells, sizeof(size_t)) || mul_overflow(n_cells, sizeof(bool))) {
                st = COREPDF_ERR_RANGE;
            } else {
                heap_arrays = true;
                widths = (double *)malloc(n_cells * sizeof(double));
                cell_lines = (char ***)calloc(n_cells, sizeof(char **));
                cell_nlines = (size_t *)calloc(n_cells, sizeof(size_t));
                single = (bool *)calloc(n_cells, sizeof(bool));
                if (widths == NULL || cell_lines == NULL || cell_nlines == NULL || single == NULL) {
                    st = COREPDF_ERR_NOMEM;
                }
            }
        }
        double row_h = 0.0;
        /* Allocation above sets NOMEM when any array fails; keep the
         * NULL check explicit at the use site as well. */
        if (st == COREPDF_OK && n_cells > 0 && widths == NULL) st = COREPDF_ERR_NOMEM;
        if (st == COREPDF_OK) {
            double explicit_sum = 0.0;
            size_t explicit_count = 0;
            for (size_t ci = 0; ci < n_cells; ci++) {
                if (row->cells[ci].width > 0.0) {
                    explicit_sum += row->cells[ci].width;
                    explicit_count++;
                }
            }
            if (n_cells > 0) {
                if (explicit_count == n_cells && explicit_sum > 0.0) {
                    double scale = content_w / explicit_sum;
                    for (size_t ci = 0; ci < n_cells; ci++) widths[ci] = row->cells[ci].width * scale;
                } else if (explicit_count > 0) {
                    double remaining = content_w - explicit_sum;
                    size_t implicit_count = n_cells - explicit_count;
                    double share = (implicit_count > 0 && remaining > 0.0)
                                       ? remaining / (double)implicit_count
                                       : 0.0;
                    for (size_t ci = 0; ci < n_cells; ci++) {
                        widths[ci] = row->cells[ci].width > 0.0 ? row->cells[ci].width : share;
                    }
                } else {
                    double share = content_w / (double)n_cells;
                    for (size_t ci = 0; ci < n_cells; ci++) widths[ci] = share;
                }
            }
            double max_cell_h = 0.0;
            for (size_t ci = 0; ci < n_cells && st == COREPDF_OK; ci++) {
                const corepdf_cell_t *cell = &row->cells[ci];
                double avail = widths[ci] - cell->pad * two_f;
                /* Single-line fast path: most cells fit one line. Draw
                 * cell->text directly (borrowed) instead of wrap_text's
                 * lines array + strdup. Same fit test wrap_text uses;
                 * the height formula below then sees one line. */
                if (fits_one_line(count_runes(cell->text), cell->size, avail)) {
                    single[ci] = true;
                    cell_lines[ci] = NULL;
                    cell_nlines[ci] = 1;
                } else {
                    st = corepdf_wrap_text(cell->text, cell->size, avail, &cell_lines[ci],
                                           &cell_nlines[ci]);
                }
                if (st == COREPDF_OK) {
                    double ch = cell->height > 0.0
                                    ? cell->height
                                    : (double)cell_nlines[ci] * cell->size * lead_f + cell->pad * two_f;
                    if (ch > max_cell_h) max_cell_h = ch;
                }
            }
            row_h = row->height > 0.0 ? row->height : max_cell_h;
        }
        if (st == COREPDF_OK && fl->y - row_h < fl->bottom && cb.buf.len > 0) {
            st = flow_push_buf(fl, &cb.buf);
            if (st == COREPDF_OK) fl->y = fl->top;
        }
        if (st == COREPDF_OK) {
            const double cell_top = fl->y;
            const double row_bottom = cell_top - row_h;
            double cell_x = fl->x;
            for (size_t ci = 0; ci < n_cells && st == COREPDF_OK; ci++) {
                const corepdf_cell_t *cell = &row->cells[ci];
                const double cw = widths[ci];
                st = corepdf_font_track_text(reg, cell->font, cell->text);
                char *res = NULL;
                bool res_owned = true;
                if (st == COREPDF_OK && cached_res != NULL && cached_font != NULL &&
                    strcmp(cached_font, cell->font) == 0) {
                    res = cached_res;
                    res_owned = false;
                } else if (st == COREPDF_OK) {
                    st = resolve_font_res(reg, cell->font, &res);
                    if (st == COREPDF_OK) {
                        char *font_copy = dup_str(cell->font);
                        if (font_copy != NULL) {
                            free(cached_font);
                            free(cached_res);
                            cached_font = font_copy;
                            cached_res = res;
                            res_owned = false;
                        }
                    }
                }
                if (st == COREPDF_OK) {
                    corepdf_status_t fst = COREPDF_OK;
                    if (cell->has_bg) {
                        fst = corepdf_c_rg(&cb, cell->bg.r, cell->bg.g, cell->bg.b);
                        if (fst == COREPDF_OK) fst = corepdf_c_re(&cb, cell_x, row_bottom, cw, row_h);
                        if (fst == COREPDF_OK) fst = corepdf_c_f(&cb);
                    }
                    for (size_t li = 0; li < cell_nlines[ci] && fst == COREPDF_OK; li++) {
                        const char *line = single[ci] ? cell->text : cell_lines[ci][li];
                        if (line[0] != '\0') {
                            double baseline = cell_top - cell->pad - cell->size -
                                              (double)li * cell->size * lead_f;
                            fst = draw_text_line(&cb, res, line, cell->size, cell->fg,
                                                 cell_x + cell->pad, baseline, embed);
                        }
                    }
                    if (fst == COREPDF_OK && cell->border.left) {
                        fst = draw_border_line(&cb, cell->border.color, cell->border.width,
                                               cell_x, row_bottom, cell_x, cell_top);
                    }
                    if (fst == COREPDF_OK && cell->border.right) {
                        fst = draw_border_line(&cb, cell->border.color, cell->border.width,
                                               cell_x + cw, row_bottom, cell_x + cw, cell_top);
                    }
                    if (fst == COREPDF_OK && cell->border.top) {
                        fst = draw_border_line(&cb, cell->border.color, cell->border.width,
                                               cell_x, cell_top, cell_x + cw, cell_top);
                    }
                    if (fst == COREPDF_OK && cell->border.bottom) {
                        fst = draw_border_line(&cb, cell->border.color, cell->border.width,
                                               cell_x, row_bottom, cell_x + cw, row_bottom);
                    }
                    st = fst;
                }
                if (res_owned) free(res);
                cell_x += cw;
            }
            if (st == COREPDF_OK) fl->y = fl->y - row_h;
        }
        for (size_t ci = 0; ci < n_cells; ci++) {
            if (single == NULL || !single[ci]) {
                corepdf_free_lines(cell_lines != NULL ? cell_lines[ci] : NULL,
                                   cell_nlines != NULL ? cell_nlines[ci] : 0);
            }
        }
        if (heap_arrays) {
            free(cell_lines);
            free(cell_nlines);
            free(single);
            free(widths);
        }
        if (st != COREPDF_OK) break;
    }
    free(cached_font);
    free(cached_res);
    if (st == COREPDF_OK) {
        st = flow_push_buf(fl, &cb.buf);
        if (st == COREPDF_OK) cb_owns = false;
    }
    if (cb_owns) flow_restore_current(fl, &cb);
    corepdf_content_free(&cb);
    return st;
}

corepdf_status_t corepdf_flow_text(corepdf_flow_state_t *fl, corepdf_font_registry_t *reg,
                                   const char *text, const char *font, double size, bool embed) {
    if (fl == NULL || reg == NULL || text == NULL || font == NULL) return COREPDF_ERR_INVALID;
    corepdf_status_t st = flow_ensure_current(fl);
    if (st != COREPDF_OK) return st;
    corepdf_buf_t cur;
    flow_pop_buf(fl, &cur);
    corepdf_content_t cb;
    cb.buf = cur;
    bool cb_owns = true;
    char *res = NULL;
    char **lines = NULL;
    size_t n_lines = 0;
    st = corepdf_font_track_text(reg, font, text);
    if (st == COREPDF_OK) st = resolve_font_res(reg, font, &res);
    /* Single-line fast path: draw text borrowed, skip wrap_text's
     * lines array + strdup (same fit test wrap_text applies; the loop
     * below still does its page-break check and y step once). */
    bool one_line = false;
    if (st == COREPDF_OK) {
        one_line = fits_one_line(count_runes(text), size, fl->right - fl->x);
        if (!one_line) {
            st = corepdf_wrap_text(text, size, fl->right - fl->x, &lines, &n_lines);
        }
    }
    const double step_v = size * 1.3;
    const corepdf_rgb_t black = {0.0, 0.0, 0.0};
    const size_t draw_n = one_line ? (size_t)1 : n_lines;
    for (size_t li = 0; li < draw_n && st == COREPDF_OK; li++) {
        if (fl->y - step_v < fl->bottom && cb.buf.len > 0) {
            st = flow_push_buf(fl, &cb.buf);
            if (st != COREPDF_OK) break;
            fl->y = fl->top;
        }
        const char *line = one_line ? text : lines[li];
        if (line[0] != '\0') {
            st = draw_text_line(&cb, res, line, size, black, fl->x, fl->y - size, embed);
            if (st != COREPDF_OK) break;
        }
        fl->y = fl->y - step_v;
    }
    if (st == COREPDF_OK) {
        st = flow_push_buf(fl, &cb.buf);
        if (st == COREPDF_OK) cb_owns = false;
    }
    if (cb_owns) flow_restore_current(fl, &cb);
    corepdf_free_lines(lines, n_lines);
    free(res);
    corepdf_content_free(&cb);
    return st;
}

corepdf_status_t corepdf_flow_spacer(corepdf_flow_state_t *fl, double h) {
    if (fl == NULL) return COREPDF_ERR_INVALID;
    fl->y = fl->y - h;
    if (fl->y < fl->bottom) {
        corepdf_status_t st = flow_push_empty(fl);
        if (st != COREPDF_OK) return st;
        fl->y = fl->top;
    }
    return COREPDF_OK;
}

/* ---------- watermark (Blood watermark_with) ---------- */

static corepdf_status_t watermark_with(corepdf_buf_t *out, const char *content, const char *text,
                                       const char *font_name, double page_w, double page_h, bool embed) {
    if (out == NULL || content == NULL || text == NULL || font_name == NULL) return COREPDF_ERR_INVALID;
    const char *fname = font_name[0] != '\0' ? font_name : "F1";
    corepdf_content_t cb;
    corepdf_status_t st = corepdf_content_init(&cb);
    if (st != COREPDF_OK) return st;
    const double gray_v = 0.85;
    st = corepdf_c_artifact_top(&cb);
    if (st == COREPDF_OK) st = corepdf_c_q(&cb);
    if (st == COREPDF_OK) st = corepdf_c_rg(&cb, gray_v, gray_v, gray_v);
    if (st == COREPDF_OK) st = corepdf_c_RG(&cb, gray_v, gray_v, gray_v);
    if (st == COREPDF_OK) st = corepdf_c_bt(&cb);
    if (st == COREPDF_OK) st = corepdf_c_tf(&cb, fname, 74.0);
    if (st == COREPDF_OK) {
        st = corepdf_c_tm(&cb, 0.71, 0.71, -0.71, 0.71, page_w * 0.2, page_h * 0.3);
    }
    if (st == COREPDF_OK) st = embed ? corepdf_c_tj_cid(&cb, text) : corepdf_c_tj(&cb, text);
    if (st == COREPDF_OK) st = corepdf_c_et(&cb);
    if (st == COREPDF_OK) st = corepdf_c_Q(&cb);
    if (st == COREPDF_OK) st = corepdf_c_emc(&cb);
    if (st == COREPDF_OK) {
        /* Watermark ops first, then the original content (Blood order).
         * *out is a caller-initialized buffer; reset before filling. */
        corepdf_buf_reset(out);
        st = corepdf_buf_push_bytes(out, cb.buf.data, cb.buf.len);
        if (st == COREPDF_OK) st = corepdf_buf_push_str(out, content);
    }
    corepdf_content_free(&cb);
    return st;
}

corepdf_status_t corepdf_add_watermark(corepdf_buf_t *out, const char *content, const char *text,
                                       const char *font_name, double page_w, double page_h) {
    return watermark_with(out, content, text, font_name, page_w, page_h, false);
}

corepdf_status_t corepdf_add_watermark_embed(corepdf_buf_t *out, const char *content, const char *text,
                                             const char *font_name, double page_w, double page_h, bool embed) {
    return watermark_with(out, content, text, font_name, page_w, page_h, embed);
}

/* ---------- finish pages: footer + page numbers (Blood) ---------- */

corepdf_status_t corepdf_finish_flow_pages(corepdf_flow_state_t *fl, corepdf_font_registry_t *reg,
                                           const char *footer, bool embed,
                                           corepdf_buf_t **out_pages, size_t *out_n) {
    if (fl == NULL || reg == NULL || footer == NULL || out_pages == NULL || out_n == NULL) {
        return COREPDF_ERR_INVALID;
    }
    corepdf_status_t st = flow_ensure_current(fl);
    if (st != COREPDF_OK) return st;
    char *res = NULL;
    st = resolve_font_res(reg, "Helvetica", &res);
    if (st != COREPDF_OK) return st;
    /* Blood: drop a trailing empty page when there is more than one. */
    if (fl->n_pages > 1 && fl->pages[fl->n_pages - 1].len == 0) {
        corepdf_buf_t dropped;
        flow_pop_buf(fl, &dropped);
        corepdf_buf_free(&dropped);
    }
    const size_t total = fl->n_pages;
    const double eight_f = 8.0;
    const double two_f = 2.0;
    const double footer_y = 24.0;
    const corepdf_rgb_t gray_rgb = {0.5, 0.5, 0.5};
    for (size_t i = 0; i < total; i++) {
        corepdf_content_t cb;
        flow_load_at(fl, i, &cb);
        st = COREPDF_OK;
        if (footer[0] != '\0') {
            st = corepdf_font_track_text(reg, "Helvetica", footer);
            if (st == COREPDF_OK) {
                double fw = corepdf_text_width(footer, eight_f);
                double center_x = (fl->x + fl->right) / two_f;
                st = draw_text_line(&cb, res, footer, eight_f, gray_rgb,
                                    center_x - fw / two_f, footer_y, embed);
            }
        }
        char page_str[64];
        if (st == COREPDF_OK) {
            int written = snprintf(page_str, sizeof(page_str), "Page %llu of %llu",
                                   (unsigned long long)(i + 1), (unsigned long long)total);
            if (written < 0 || (size_t)written >= sizeof(page_str)) {
                st = COREPDF_ERR_RANGE;
            } else {
                st = corepdf_font_track_text(reg, "Helvetica", page_str);
                if (st == COREPDF_OK) {
                    double pw = corepdf_text_width(page_str, eight_f);
                    st = draw_text_line(&cb, res, page_str, eight_f, gray_rgb,
                                        fl->right - pw, footer_y, embed);
                }
            }
        }
        flow_store_at(fl, i, &cb);
        corepdf_content_free(&cb);
        if (st != COREPDF_OK) {
            free(res);
            return st;
        }
    }
    free(res);
    /* Transfer page ownership to the caller (header: caller frees the
     * array and each buffer); fl is left as a valid empty state. */
    *out_pages = fl->pages;
    *out_n = fl->n_pages;
    fl->pages = NULL;
    fl->n_pages = 0;
    fl->cap_pages = 0;
    return COREPDF_OK;
}
