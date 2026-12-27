#include "render.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "color.h"
#include "doc.h"
#include "engine.h"
#include "meta.h"
#include "pdfa.h"
#include "structure.h"

/* Contract-note rendering (Blood render.blood). Palette mirrors the Go
 * engine/color theme via must_hex: section #21618C, header band #154360,
 * buy #27AE60, sell #E74C3C, alt row #F8F9F9. Colors are written as literal
 * byte/255.0 values (identical to must_hex results) so build_table does not
 * depend on the color module being ported yet. NULL note string fields are
 * treated as "" (hand-built notes may be zeroed). */

static const char *or_empty(const char *s) {
    return s != NULL ? s : "";
}

static char *dup_or_empty(const char *s) {
    const char *src = or_empty(s);
    size_t n = strlen(src) + 1;
    char *copy = (char *)malloc(n);
    if (copy == NULL) return NULL;
    memcpy(copy, src, n);
    return copy;
}

/* NUL-terminated copy of a (possibly unterminated) buffer, or NULL on OOM. */
static char *buf_to_cstr(const corepdf_buf_t *buf) {
    if (buf == NULL || (buf->len != 0 && buf->data == NULL)) return NULL;
    if (buf->len == SIZE_MAX) return NULL;
    char *copy = (char *)malloc(buf->len + 1);
    if (copy == NULL) return NULL;
    if (buf->len != 0) memcpy(copy, buf->data, buf->len);
    copy[buf->len] = '\0';
    return copy;
}

static corepdf_rgb_t rgb_bytes(unsigned int r, unsigned int g, unsigned int b) {
    corepdf_rgb_t c;
    c.r = (double)r / 255.0;
    c.g = (double)g / 255.0;
    c.b = (double)b / 255.0;
    return c;
}

static corepdf_rgb_t col_header_bg(void) { return rgb_bytes(0x15u, 0x43u, 0x60u); }
static corepdf_rgb_t col_header_fg(void) { return rgb_bytes(0xFFu, 0xFFu, 0xFFu); }
static corepdf_rgb_t col_header_sub(void) { return rgb_bytes(0xAEu, 0xD6u, 0xF1u); }
static corepdf_rgb_t col_section_bg(void) { return rgb_bytes(0x21u, 0x61u, 0x8Cu); }
static corepdf_rgb_t col_section_fg(void) { return rgb_bytes(0xFFu, 0xFFu, 0xFFu); }
static corepdf_rgb_t col_table_head(void) { return rgb_bytes(0xD4u, 0xE6u, 0xF1u); }
static corepdf_rgb_t col_info_row(void) { return rgb_bytes(0xEBu, 0xF5u, 0xFBu); }
static corepdf_rgb_t col_summary_bg(void) { return rgb_bytes(0xA9u, 0xCCu, 0xE3u); }
static corepdf_rgb_t col_alt_row(void) { return rgb_bytes(0xF8u, 0xF9u, 0xF9u); }
static corepdf_rgb_t col_buy(void) { return rgb_bytes(0x27u, 0xAEu, 0x60u); }
static corepdf_rgb_t col_sell(void) { return rgb_bytes(0xE7u, 0x4Cu, 0x3Cu); }
static corepdf_rgb_t col_black(void) { return rgb_bytes(0u, 0u, 0u); }

/* Blood header_date() keeps the Go builders' stamp deterministic. */
static const char kHeaderDate[] = "2024-02-12";

enum note_kind_id { KIND_RETAIL = 0, KIND_ACTIVE = 1, KIND_HFT = 2 };

static corepdf_status_t note_kind_of(const corepdf_contract_note_t *note, int *out_kind) {
    corepdf_buf_t buf;
    memset(&buf, 0, sizeof(buf));
    corepdf_status_t st = corepdf_note_kind(&buf, note);
    if (st == COREPDF_OK) {
        int kind = KIND_RETAIL;
        if (buf.len == 6 && buf.data != NULL && memcmp(buf.data, "active", 6) == 0) {
            kind = KIND_ACTIVE;
        } else if (buf.len == 3 && buf.data != NULL && memcmp(buf.data, "hft", 3) == 0) {
            kind = KIND_HFT;
        }
        corepdf_buf_free(&buf);
        *out_kind = kind;
        return COREPDF_OK;
    }
    corepdf_buf_free(&buf);
    if (st != COREPDF_ERR_NOT_IMPLEMENTED) return st;
    /* Model module not ported yet: Blood note_kind compares document_type. */
    if (note->document_type != NULL && strcmp(note->document_type, "contract_note_active") == 0) {
        *out_kind = KIND_ACTIVE;
    } else if (note->document_type != NULL && strcmp(note->document_type, "contract_note_hft") == 0) {
        *out_kind = KIND_HFT;
    } else {
        *out_kind = KIND_RETAIL;
    }
    return COREPDF_OK;
}

/* Money via the model module; falls back to Blood money() ("Rs.1.50") only
 * while push_money is still a NOT_IMPLEMENTED stub. */
static corepdf_status_t money_to_str(double value, char **out) {
    corepdf_buf_t buf;
    memset(&buf, 0, sizeof(buf));
    corepdf_status_t st = corepdf_push_money(&buf, value);
    if (st == COREPDF_OK) {
        *out = buf_to_cstr(&buf);
        corepdf_buf_free(&buf);
        return *out != NULL ? COREPDF_OK : COREPDF_ERR_NOMEM;
    }
    corepdf_buf_free(&buf);
    if (st != COREPDF_ERR_NOT_IMPLEMENTED) return st;
    double scaled = value * 100.0;
    if (!(scaled > -9.0e18 && scaled < 9.0e18)) return COREPDF_ERR_RANGE;
    int64_t cents = (int64_t)llround(scaled);
    bool neg = cents < 0 || (value < 0.0 && cents == 0);
    uint64_t a = cents < 0 ? (uint64_t)(-(cents + 1)) + 1u : (uint64_t)cents;
    uint64_t whole = a / 100u;
    uint64_t frac = a % 100u;
    corepdf_buf_t tmp;
    memset(&tmp, 0, sizeof(tmp));
    st = corepdf_buf_push_fmt(&tmp, "%s%llu.%02llu", neg ? "Rs.-" : "Rs.",
                              (unsigned long long)whole, (unsigned long long)frac);
    if (st != COREPDF_OK) {
        corepdf_buf_free(&tmp);
        return st;
    }
    *out = buf_to_cstr(&tmp);
    corepdf_buf_free(&tmp);
    return *out != NULL ? COREPDF_OK : COREPDF_ERR_NOMEM;
}

/* styled_cell with a manual-construction fallback (Blood styled_cell
 * semantics: pad 4, default border) while layout is still a stub. */
static corepdf_status_t cell_make(corepdf_cell_t *out, const char *text, const char *font,
                                  double size, corepdf_rgb_t fg, corepdf_rgb_t bg,
                                  bool has_bg, double w, double h) {
    memset(out, 0, sizeof(*out));
    corepdf_status_t st = corepdf_styled_cell(out, or_empty(text),
                                              font != NULL ? font : "Helvetica",
                                              size, fg, bg, has_bg, w, h);
    if (st == COREPDF_OK) return COREPDF_OK;
    if (st != COREPDF_ERR_NOT_IMPLEMENTED) {
        corepdf_cell_free(out);
        return st;
    }
    corepdf_cell_free(out);
    out->text = dup_or_empty(text);
    if (out->text == NULL) return COREPDF_ERR_NOMEM;
    out->font = dup_or_empty(font != NULL ? font : "Helvetica");
    if (out->font == NULL) {
        corepdf_cell_free(out);
        return COREPDF_ERR_NOMEM;
    }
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

static corepdf_status_t money_cell(corepdf_cell_t *out, double value, const char *font,
                                   double size, corepdf_rgb_t fg, corepdf_rgb_t bg,
                                   bool has_bg, double w, double h) {
    char *text = NULL;
    corepdf_status_t st = money_to_str(value, &text);
    if (st != COREPDF_OK) return st;
    st = cell_make(out, text, font, size, fg, bg, has_bg, w, h);
    free(text);
    return st;
}

static corepdf_status_t u64_cell(corepdf_cell_t *out, uint64_t value, const char *font,
                                 double size, corepdf_rgb_t fg, corepdf_rgb_t bg,
                                 bool has_bg, double w, double h) {
    char tmp[32];
    int n = snprintf(tmp, sizeof(tmp), "%llu", (unsigned long long)value);
    if (n < 0 || (size_t)n >= sizeof(tmp)) return COREPDF_ERR_RANGE;
    return cell_make(out, tmp, font, size, fg, bg, has_bg, w, h);
}

typedef struct table_builder {
    corepdf_table_layout_t tbl;
    size_t cap;
} table_builder_t;

static corepdf_status_t builder_init(table_builder_t *b, size_t reserve_rows) {
    memset(b, 0, sizeof(*b));
    if (reserve_rows == 0) return COREPDF_OK;
    if (reserve_rows > SIZE_MAX / sizeof(corepdf_row_t)) return COREPDF_ERR_RANGE;
    b->tbl.rows = (corepdf_row_t *)calloc(reserve_rows, sizeof(corepdf_row_t));
    if (b->tbl.rows == NULL) return COREPDF_ERR_NOMEM;
    b->cap = reserve_rows;
    return COREPDF_OK;
}

/* On failure the row stays owned by the caller. */
static corepdf_status_t builder_push(table_builder_t *b, corepdf_row_t *row) {
    if (b->tbl.n_rows == b->cap) {
        size_t cap = b->cap != 0 ? b->cap * 2 : 16;
        if (b->cap > SIZE_MAX / 2 || cap > SIZE_MAX / sizeof(corepdf_row_t)) {
            return COREPDF_ERR_RANGE;
        }
        corepdf_row_t *next = (corepdf_row_t *)realloc(b->tbl.rows, cap * sizeof(*next));
        if (next == NULL) return COREPDF_ERR_NOMEM;
        b->tbl.rows = next;
        b->cap = cap;
    }
    b->tbl.rows[b->tbl.n_rows] = *row;
    b->tbl.n_rows++;
    memset(row, 0, sizeof(*row));
    return COREPDF_OK;
}

static corepdf_status_t row_new(corepdf_row_t *row, size_t n_cells, double height) {
    memset(row, 0, sizeof(*row));
    row->height = height;
    if (n_cells == 0) return COREPDF_OK;
    if (n_cells > SIZE_MAX / sizeof(corepdf_cell_t)) return COREPDF_ERR_RANGE;
    row->cells = (corepdf_cell_t *)calloc(n_cells, sizeof(corepdf_cell_t));
    if (row->cells == NULL) return COREPDF_ERR_NOMEM;
    row->n_cells = n_cells;
    return COREPDF_OK;
}

/* Push row; on any failure the (possibly partial) row is freed. */
static corepdf_status_t push_row(table_builder_t *b, corepdf_row_t *row) {
    corepdf_status_t st = builder_push(b, row);
    if (st != COREPDF_OK) corepdf_row_free(row);
    return st;
}

/* Go spanProps / Blood span_row: title in first cell, empty band cells after. */
static corepdf_status_t push_span_row(table_builder_t *b, const char *title,
                                      const double *widths, size_t n_widths,
                                      corepdf_rgb_t bg, corepdf_rgb_t fg, double h) {
    corepdf_row_t row;
    corepdf_status_t st = row_new(&row, n_widths, h);
    if (st != COREPDF_OK) return st;
    for (size_t i = 0; i < n_widths && st == COREPDF_OK; i++) {
        st = cell_make(&row.cells[i], i == 0 ? title : "", "Helvetica", 10.0, fg, bg, true,
                       widths[i], h);
    }
    if (st != COREPDF_OK) {
        corepdf_row_free(&row);
        return st;
    }
    return push_row(b, &row);
}

static corepdf_rgb_t trade_bg(size_t index, bool *has_bg) {
    *has_bg = (index % 2u) == 1u;
    return *has_bg ? col_alt_row() : col_black();
}

static corepdf_rgb_t action_fg(const corepdf_trade_t *t) {
    if (t->action != NULL && strcmp(t->action, "SELL") == 0) return col_sell();
    return col_buy();
}

static corepdf_status_t build_retail(const corepdf_contract_note_t *note, table_builder_t *b) {
    const double factor = 523.28 / 8.5;
    const double w[6] = {2.0 * factor, 1.5 * factor, 1.0 * factor,
                         1.0 * factor, 1.5 * factor, 1.5 * factor};
    corepdf_rgb_t black = col_black();
    corepdf_status_t st = COREPDF_OK;
    corepdf_row_t row;

    st = row_new(&row, 6, 45.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[0], "CONTRACT NOTE", "Helvetica-Bold", 18.0, col_header_fg(), col_header_bg(), true, w[0], 45.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[1], "", "Helvetica", 10.0, col_header_sub(), col_header_bg(), true, w[1], 45.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[2], "", "Helvetica", 10.0, col_header_sub(), col_header_bg(), true, w[2], 45.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[3], "", "Helvetica", 10.0, col_header_sub(), col_header_bg(), true, w[3], 45.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[4], "", "Helvetica", 10.0, col_header_sub(), col_header_bg(), true, w[4], 45.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[5], "CN2024001 | 2024-02-12", "Helvetica", 11.0, col_header_sub(), col_header_bg(), true, w[5], 45.0);
    if (st == COREPDF_OK) { st = push_row(b, &row); } else { corepdf_row_free(&row); }
    if (st != COREPDF_OK) return st;

    st = push_span_row(b, "SECTION A: CLIENT INFORMATION", w, 6, col_section_bg(), col_section_fg(), 18.0);
    if (st != COREPDF_OK) return st;

    st = row_new(&row, 6, 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[0], "Client", "Helvetica", 9.0, black, col_info_row(), true, w[0], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[1], or_empty(note->client.name), "Helvetica", 9.0, black, col_info_row(), true, w[1], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[2], "Code", "Helvetica", 9.0, black, col_info_row(), true, w[2], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[3], or_empty(note->client.code), "Helvetica", 9.0, black, col_info_row(), true, w[3], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[4], "PAN", "Helvetica", 9.0, black, col_info_row(), true, w[4], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[5], or_empty(note->client.pan), "Helvetica", 9.0, black, col_info_row(), true, w[5], 16.0);
    if (st == COREPDF_OK) { st = push_row(b, &row); } else { corepdf_row_free(&row); }
    if (st != COREPDF_OK) return st;

    st = push_span_row(b, "SECTION B: TRADE DETAILS", w, 6, col_section_bg(), col_section_fg(), 18.0);
    if (st != COREPDF_OK) return st;

    st = row_new(&row, 6, 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[0], "Symbol", "Helvetica", 9.0, black, col_table_head(), true, w[0], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[1], "ISIN", "Helvetica", 9.0, black, col_table_head(), true, w[1], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[2], "Action", "Helvetica", 9.0, black, col_table_head(), true, w[2], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[3], "Qty", "Helvetica", 9.0, black, col_table_head(), true, w[3], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[4], "Price", "Helvetica", 9.0, black, col_table_head(), true, w[4], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[5], "Total", "Helvetica", 9.0, black, col_table_head(), true, w[5], 16.0);
    if (st == COREPDF_OK) { st = push_row(b, &row); } else { corepdf_row_free(&row); }
    if (st != COREPDF_OK) return st;

    for (size_t i = 0; i < note->n_trades && st == COREPDF_OK; i++) {
        const corepdf_trade_t *t = &note->trades[i];
        bool has_bg = false;
        corepdf_rgb_t bg = trade_bg(i, &has_bg);
        corepdf_rgb_t afg = action_fg(t);
        st = row_new(&row, 6, 14.0);
        if (st == COREPDF_OK) st = cell_make(&row.cells[0], or_empty(t->symbol), "Helvetica", 9.0, black, bg, has_bg, w[0], 14.0);
        if (st == COREPDF_OK) st = cell_make(&row.cells[1], or_empty(t->isin), "Helvetica", 8.0, black, bg, has_bg, w[1], 14.0);
        if (st == COREPDF_OK) st = cell_make(&row.cells[2], or_empty(t->action), "Helvetica", 9.0, afg, bg, has_bg, w[2], 14.0);
        if (st == COREPDF_OK) st = u64_cell(&row.cells[3], t->qty, "Helvetica", 9.0, black, bg, has_bg, w[3], 14.0);
        if (st == COREPDF_OK) st = money_cell(&row.cells[4], t->price, "Helvetica", 9.0, black, bg, has_bg, w[4], 14.0);
        if (st == COREPDF_OK) st = money_cell(&row.cells[5], t->total, "Helvetica", 9.0, black, bg, has_bg, w[5], 14.0);
        if (st == COREPDF_OK) { st = push_row(b, &row); } else { corepdf_row_free(&row); }
    }
    if (st != COREPDF_OK) return st;

    st = push_span_row(b, "SECTION C: FINANCIAL SUMMARY", w, 6, col_section_bg(), col_section_fg(), 18.0);
    if (st != COREPDF_OK) return st;

    double net = note->financials.net_obligation;
    double stt = note->financials.stt_tax;
    st = row_new(&row, 6, 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[0], "Net Obligation", "Helvetica", 9.0, black, black, false, w[0], 16.0);
    if (st == COREPDF_OK) st = money_cell(&row.cells[1], net, "Helvetica", 9.0, black, black, false, w[1], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[2], "STT", "Helvetica", 9.0, black, black, false, w[2], 16.0);
    if (st == COREPDF_OK) st = money_cell(&row.cells[3], stt, "Helvetica", 9.0, black, black, false, w[3], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[4], "Total Payable", "Helvetica", 9.0, black, col_summary_bg(), true, w[4], 16.0);
    if (st == COREPDF_OK) st = money_cell(&row.cells[5], net + stt, "Helvetica", 10.0, black, col_summary_bg(), true, w[5], 16.0);
    if (st == COREPDF_OK) { st = push_row(b, &row); } else { corepdf_row_free(&row); }
    return st;
}

static corepdf_status_t build_active(const corepdf_contract_note_t *note, table_builder_t *b) {
    const double factor = 523.28 / 8.5;
    const double w[5] = {3.5 * factor, 1.0 * factor, 1.0 * factor, 1.5 * factor, 1.5 * factor};
    corepdf_rgb_t black = col_black();
    corepdf_status_t st = COREPDF_OK;
    corepdf_row_t row;
    char head[64];
    char sec_b[64];
    int hn = snprintf(head, sizeof(head), "%llu Trades | %s",
                      (unsigned long long)note->n_trades, kHeaderDate);
    int sn = snprintf(sec_b, sizeof(sec_b), "SECTION B: TRADE DETAILS (%llu)",
                      (unsigned long long)note->n_trades);
    if (hn < 0 || (size_t)hn >= sizeof(head) || sn < 0 || (size_t)sn >= sizeof(sec_b)) {
        return COREPDF_ERR_RANGE;
    }

    st = row_new(&row, 5, 45.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[0], "ACTIVE TRADER CONTRACT NOTE", "Helvetica-Bold", 18.0, col_header_fg(), col_header_bg(), true, w[0], 45.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[1], "", "Helvetica", 10.0, col_header_sub(), col_header_bg(), true, w[1], 45.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[2], "", "Helvetica", 10.0, col_header_sub(), col_header_bg(), true, w[2], 45.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[3], "", "Helvetica", 10.0, col_header_sub(), col_header_bg(), true, w[3], 45.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[4], head, "Helvetica", 11.0, col_header_sub(), col_header_bg(), true, w[4], 45.0);
    if (st == COREPDF_OK) { st = push_row(b, &row); } else { corepdf_row_free(&row); }
    if (st != COREPDF_OK) return st;

    st = push_span_row(b, "SECTION A: CLIENT INFORMATION", w, 5, col_section_bg(), col_section_fg(), 18.0);
    if (st != COREPDF_OK) return st;

    st = row_new(&row, 5, 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[0], or_empty(note->client.name), "Helvetica", 9.0, black, col_info_row(), true, w[0], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[1], or_empty(note->client.code), "Helvetica", 9.0, black, col_info_row(), true, w[1], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[2], or_empty(note->client.pan), "Helvetica", 9.0, black, col_info_row(), true, w[2], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[3], kHeaderDate, "Helvetica", 9.0, black, col_info_row(), true, w[3], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[4], "", "Helvetica", 9.0, black, col_info_row(), true, w[4], 16.0);
    if (st == COREPDF_OK) { st = push_row(b, &row); } else { corepdf_row_free(&row); }
    if (st != COREPDF_OK) return st;

    st = push_span_row(b, sec_b, w, 5, col_section_bg(), col_section_fg(), 18.0);
    if (st != COREPDF_OK) return st;

    st = row_new(&row, 5, 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[0], "Symbol", "Helvetica", 8.0, black, col_table_head(), true, w[0], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[1], "Action", "Helvetica", 8.0, black, col_table_head(), true, w[1], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[2], "Qty", "Helvetica", 8.0, black, col_table_head(), true, w[2], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[3], "Price", "Helvetica", 8.0, black, col_table_head(), true, w[3], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[4], "Total", "Helvetica", 8.0, black, col_table_head(), true, w[4], 16.0);
    if (st == COREPDF_OK) { st = push_row(b, &row); } else { corepdf_row_free(&row); }
    if (st != COREPDF_OK) return st;

    for (size_t i = 0; i < note->n_trades && st == COREPDF_OK; i++) {
        const corepdf_trade_t *t = &note->trades[i];
        bool has_bg = false;
        corepdf_rgb_t bg = trade_bg(i, &has_bg);
        corepdf_rgb_t afg = action_fg(t);
        st = row_new(&row, 5, 12.0);
        if (st == COREPDF_OK) st = cell_make(&row.cells[0], or_empty(t->symbol), "Helvetica", 8.0, black, bg, has_bg, w[0], 12.0);
        if (st == COREPDF_OK) st = cell_make(&row.cells[1], or_empty(t->action), "Helvetica", 8.0, afg, bg, has_bg, w[1], 12.0);
        if (st == COREPDF_OK) st = u64_cell(&row.cells[2], t->qty, "Helvetica", 8.0, black, bg, has_bg, w[2], 12.0);
        if (st == COREPDF_OK) st = money_cell(&row.cells[3], t->price, "Helvetica", 8.0, black, bg, has_bg, w[3], 12.0);
        if (st == COREPDF_OK) st = money_cell(&row.cells[4], t->total, "Helvetica", 8.0, black, bg, has_bg, w[4], 12.0);
        if (st == COREPDF_OK) { st = push_row(b, &row); } else { corepdf_row_free(&row); }
    }
    if (st != COREPDF_OK) return st;

    st = push_span_row(b, "SECTION C: SUMMARY", w, 5, col_section_bg(), col_section_fg(), 18.0);
    if (st != COREPDF_OK) return st;

    double turnover = note->summary.total_turnover;
    double brok = note->summary.brokerage;
    double reg = note->summary.regulatory_charges;
    if (turnover == 0.0 && brok == 0.0 && reg == 0.0) {
        brok = 20.0;
        reg = 150.0;
    }
    st = row_new(&row, 5, 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[0], "Turnover", "Helvetica", 9.0, black, black, false, w[0], 16.0);
    if (st == COREPDF_OK) st = money_cell(&row.cells[1], turnover, "Helvetica", 9.0, black, black, false, w[1], 16.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[2], "Charges", "Helvetica", 9.0, black, black, false, w[2], 16.0);
    if (st == COREPDF_OK) st = money_cell(&row.cells[3], brok + reg, "Helvetica", 9.0, black, black, false, w[3], 16.0);
    if (st == COREPDF_OK) st = money_cell(&row.cells[4], turnover + brok + reg, "Helvetica", 9.0, black, col_summary_bg(), true, w[4], 16.0);
    if (st == COREPDF_OK) { st = push_row(b, &row); } else { corepdf_row_free(&row); }
    return st;
}

static corepdf_status_t build_hft(const corepdf_contract_note_t *note, table_builder_t *b) {
    const double factor = 523.28 / 9.4;
    const double w[7] = {2.0 * factor, 1.0 * factor, 2.0 * factor, 0.8 * factor,
                         0.6 * factor, 2.0 * factor, 1.0 * factor};
    corepdf_rgb_t black = col_black();
    corepdf_status_t st = COREPDF_OK;
    corepdf_row_t row;
    char head[64];
    char sec_b[64];
    int hn = snprintf(head, sizeof(head), "%llu Trades | %s",
                      (unsigned long long)note->n_trades, kHeaderDate);
    int sn = snprintf(sec_b, sizeof(sec_b), "SECTION B: TRADES (%llu)",
                      (unsigned long long)note->n_trades);
    if (hn < 0 || (size_t)hn >= sizeof(head) || sn < 0 || (size_t)sn >= sizeof(sec_b)) {
        return COREPDF_ERR_RANGE;
    }
    const char *ts = "2024-02-12T17:00:00Z";
    if (note->compliance_audit.timestamp != NULL && note->compliance_audit.timestamp[0] != '\0') {
        ts = note->compliance_audit.timestamp;
    }

    st = row_new(&row, 7, 45.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[0], "HFT CONTRACT NOTE", "Helvetica-Bold", 18.0, col_header_fg(), col_header_bg(), true, w[0], 45.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[1], "", "Helvetica", 10.0, col_header_sub(), col_header_bg(), true, w[1], 45.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[2], "", "Helvetica", 10.0, col_header_sub(), col_header_bg(), true, w[2], 45.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[3], "", "Helvetica", 10.0, col_header_sub(), col_header_bg(), true, w[3], 45.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[4], "", "Helvetica", 10.0, col_header_sub(), col_header_bg(), true, w[4], 45.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[5], or_empty(note->client.name), "Helvetica", 10.0, col_header_sub(), col_header_bg(), true, w[5], 45.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[6], head, "Helvetica", 11.0, col_header_sub(), col_header_bg(), true, w[6], 45.0);
    if (st == COREPDF_OK) { st = push_row(b, &row); } else { corepdf_row_free(&row); }
    if (st != COREPDF_OK) return st;

    st = push_span_row(b, "SECTION A: CLIENT INFORMATION", w, 7, col_section_bg(), col_section_fg(), 16.0);
    if (st != COREPDF_OK) return st;

    st = row_new(&row, 7, 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[0], "Client", "Helvetica", 8.0, black, col_info_row(), true, w[0], 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[1], or_empty(note->client.name), "Helvetica", 8.0, black, col_info_row(), true, w[1], 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[2], "Code", "Helvetica", 8.0, black, col_info_row(), true, w[2], 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[3], or_empty(note->client.code), "Helvetica", 8.0, black, col_info_row(), true, w[3], 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[4], "PAN", "Helvetica", 8.0, black, col_info_row(), true, w[4], 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[5], or_empty(note->client.pan), "Helvetica", 8.0, black, col_info_row(), true, w[5], 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[6], "BATCH", "Helvetica", 8.0, black, col_info_row(), true, w[6], 14.0);
    if (st == COREPDF_OK) { st = push_row(b, &row); } else { corepdf_row_free(&row); }
    if (st != COREPDF_OK) return st;

    st = push_span_row(b, sec_b, w, 7, col_section_bg(), col_section_fg(), 16.0);
    if (st != COREPDF_OK) return st;

    st = row_new(&row, 7, 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[0], "ID", "Helvetica", 7.0, black, col_table_head(), true, w[0], 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[1], "Time", "Helvetica", 7.0, black, col_table_head(), true, w[1], 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[2], "Symbol", "Helvetica", 7.0, black, col_table_head(), true, w[2], 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[3], "Action", "Helvetica", 7.0, black, col_table_head(), true, w[3], 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[4], "Qty", "Helvetica", 7.0, black, col_table_head(), true, w[4], 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[5], "Price", "Helvetica", 7.0, black, col_table_head(), true, w[5], 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[6], "Total", "Helvetica", 7.0, black, col_table_head(), true, w[6], 14.0);
    if (st == COREPDF_OK) { st = push_row(b, &row); } else { corepdf_row_free(&row); }
    if (st != COREPDF_OK) return st;

    for (size_t i = 0; i < note->n_trades && st == COREPDF_OK; i++) {
        const corepdf_trade_t *t = &note->trades[i];
        bool has_bg = false;
        corepdf_rgb_t bg = trade_bg(i, &has_bg);
        corepdf_rgb_t afg = action_fg(t);
        st = row_new(&row, 7, 10.0);
        if (st == COREPDF_OK) st = u64_cell(&row.cells[0], t->id, "Helvetica", 7.0, black, bg, has_bg, w[0], 10.0);
        if (st == COREPDF_OK) st = cell_make(&row.cells[1], or_empty(t->time), "Helvetica", 7.0, black, bg, has_bg, w[1], 10.0);
        if (st == COREPDF_OK) st = cell_make(&row.cells[2], or_empty(t->symbol), "Helvetica", 7.0, black, bg, has_bg, w[2], 10.0);
        if (st == COREPDF_OK) st = cell_make(&row.cells[3], or_empty(t->action), "Helvetica", 7.0, afg, bg, has_bg, w[3], 10.0);
        if (st == COREPDF_OK) st = u64_cell(&row.cells[4], t->qty, "Helvetica", 7.0, black, bg, has_bg, w[4], 10.0);
        if (st == COREPDF_OK) st = money_cell(&row.cells[5], t->price, "Helvetica", 7.0, black, bg, has_bg, w[5], 10.0);
        if (st == COREPDF_OK) st = money_cell(&row.cells[6], t->total, "Helvetica", 7.0, black, bg, has_bg, w[6], 10.0);
        if (st == COREPDF_OK) { st = push_row(b, &row); } else { corepdf_row_free(&row); }
    }
    if (st != COREPDF_OK) return st;

    st = push_span_row(b, "SECTION C: COMPLIANCE AUDIT", w, 7, col_section_bg(), col_section_fg(), 16.0);
    if (st != COREPDF_OK) return st;

    st = row_new(&row, 7, 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[0], "Audit", "Helvetica", 8.0, black, black, false, w[0], 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[1], ts, "Helvetica", 8.0, black, black, false, w[1], 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[2], "Signature", "Helvetica", 8.0, black, black, false, w[2], 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[3], "[Placeholder]", "Helvetica", 8.0, black, black, false, w[3], 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[4], "", "Helvetica", 8.0, black, black, false, w[4], 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[5], "", "Helvetica", 8.0, black, black, false, w[5], 14.0);
    if (st == COREPDF_OK) st = cell_make(&row.cells[6], "", "Helvetica", 8.0, black, black, false, w[6], 14.0);
    if (st == COREPDF_OK) { st = push_row(b, &row); } else { corepdf_row_free(&row); }
    return st;
}

corepdf_status_t corepdf_build_table(const corepdf_contract_note_t *note, corepdf_table_layout_t *out) {
    if (note == NULL || out == NULL) return COREPDF_ERR_INVALID;
    if (note->n_trades != 0 && note->trades == NULL) return COREPDF_ERR_INVALID;
    if (note->n_trades > SIZE_MAX - 7u) return COREPDF_ERR_RANGE;
    int kind = KIND_RETAIL;
    corepdf_status_t st = note_kind_of(note, &kind);
    if (st != COREPDF_OK) return st;
    table_builder_t b;
    st = builder_init(&b, 7u + note->n_trades);
    if (st != COREPDF_OK) return st;
    if (kind == KIND_ACTIVE) {
        st = build_active(note, &b);
    } else if (kind == KIND_HFT) {
        st = build_hft(note, &b);
    } else {
        st = build_retail(note, &b);
    }
    if (st != COREPDF_OK) {
        corepdf_table_layout_free(&b.tbl);
        return st;
    }
    *out = b.tbl;
    return COREPDF_OK;
}

/* Blood effective_title. */
static corepdf_status_t effective_title(const corepdf_contract_note_t *note, int kind, char **out) {
    const char *title = NULL;
    if (note->metadata.title != NULL && note->metadata.title[0] != '\0') {
        title = note->metadata.title;
    } else if (kind == KIND_ACTIVE) {
        title = "Active Trader Contract Note";
    } else if (kind == KIND_HFT) {
        title = "HFT Contract Note - Algo Capital LLP";
    } else if (note->document_type != NULL && strcmp(note->document_type, "contract_note_retail") == 0) {
        title = "Contract Note - CN2024001";
    } else {
        title = "Contract Note";
    }
    *out = dup_or_empty(title);
    return *out != NULL ? COREPDF_OK : COREPDF_ERR_NOMEM;
}

static corepdf_status_t join_keywords(const corepdf_contract_note_t *note, char **out) {
    if (note->metadata.n_keywords > 0 && note->metadata.keywords == NULL)
        return COREPDF_ERR_INVALID;
    corepdf_buf_t buf;
    memset(&buf, 0, sizeof(buf));
    corepdf_status_t st = COREPDF_OK;
    for (size_t i = 0; i < note->metadata.n_keywords && st == COREPDF_OK; i++) {
        if (i != 0) st = corepdf_buf_push_str(&buf, ", ");
        if (st == COREPDF_OK) st = corepdf_buf_push_str(&buf, or_empty(note->metadata.keywords[i]));
    }
    if (st == COREPDF_OK) {
        *out = buf_to_cstr(&buf);
        if (*out == NULL) st = COREPDF_ERR_NOMEM;
    }
    corepdf_buf_free(&buf);
    return st;
}

static void free_pages(corepdf_buf_t *pages, size_t n_pages) {
    if (pages == NULL) return;
    for (size_t i = 0; i < n_pages; i++) corepdf_buf_free(&pages[i]);
    free(pages);
}

static void free_specs(corepdf_page_spec_t *specs, size_t n_specs) {
    if (specs == NULL) return;
    for (size_t i = 0; i < n_specs; i++) corepdf_page_spec_free(&specs[i]);
    free(specs);
}

corepdf_status_t corepdf_render_note_reg(const corepdf_contract_note_t *note, const corepdf_render_opts_t *opts,
                                         corepdf_font_registry_t *reg, corepdf_buf_t *out) {
    if (note == NULL || opts == NULL || reg == NULL || out == NULL) return COREPDF_ERR_INVALID;

    const double page_w = 595.28;
    const double page_h = 841.89;
    corepdf_mode_t mode = COREPDF_MODE_PDF20;
    if (opts->compliant) {
        mode |= COREPDF_MODE_PDFA4 | COREPDF_MODE_PDFUA2 | COREPDF_MODE_EMBED_FONTS;
    }
    bool embed = (mode & COREPDF_MODE_EMBED_FONTS) != 0;

    corepdf_status_t st = COREPDF_OK;
    corepdf_doc_t doc;
    memset(&doc, 0, sizeof(doc));
    corepdf_doc_init(&doc, mode);
    corepdf_flow_state_t fl;
    memset(&fl, 0, sizeof(fl));
    corepdf_table_layout_t tbl;
    memset(&tbl, 0, sizeof(tbl));
    corepdf_buf_t *pages = NULL;
    size_t n_pages = 0;
    corepdf_font_res_t *fonts = NULL;
    size_t n_fonts = 0;
    corepdf_struct_manager_t mgr;
    memset(&mgr, 0, sizeof(mgr));
    bool mgr_started = false;
    uint64_t *p_ids = NULL;
    corepdf_obj_t *sobjs = NULL;
    size_t n_sobjs = 0;
    char *title_str = NULL;
    char *keywords_str = NULL;
    char *date_str = NULL;
    char *doc_id_str = NULL;
    char *inst_id_str = NULL;
    corepdf_buf_t catalog_extra;
    memset(&catalog_extra, 0, sizeof(catalog_extra));
    char *catalog_str = NULL;
    corepdf_page_spec_t *specs = NULL;
    corepdf_buf_t temp_out;
    memset(&temp_out, 0, sizeof(temp_out));
    char *wm_font_str = NULL;

    int kind = KIND_RETAIL;
    st = note_kind_of(note, &kind);
    if (st == COREPDF_OK) st = effective_title(note, kind, &title_str);
    if (st == COREPDF_OK) st = corepdf_flow_init(&fl, page_w, page_h, 36.0, 559.28, 805.89, 36.0);
    if (st == COREPDF_OK) st = corepdf_build_table(note, &tbl);
    if (st == COREPDF_OK) st = corepdf_flow_table(&fl, reg, &tbl, embed);
    corepdf_table_layout_free(&tbl);
    if (st == COREPDF_OK) {
        st = corepdf_finish_flow_pages(&fl, reg, or_empty(note->footer.text), embed, &pages, &n_pages);
    }
    corepdf_flow_free(&fl);
    if (st == COREPDF_OK && (pages == NULL || n_pages == 0)) st = COREPDF_ERR_INVALID;

    /* Watermark: opts wins, then the note feature (Blood render_note_reg). */
    const char *wm_text = NULL;
    if (opts->watermark != NULL && opts->watermark[0] != '\0') {
        wm_text = opts->watermark;
    } else if (note->features.watermark != NULL && note->features.watermark[0] != '\0') {
        wm_text = note->features.watermark;
    }
    if (st == COREPDF_OK && wm_text != NULL) {
        corepdf_buf_t res_buf;
        memset(&res_buf, 0, sizeof(res_buf));
        const char *font_name = "F1";
        if (corepdf_font_resource_name(&res_buf, reg, "Helvetica") == COREPDF_OK && res_buf.len != 0) {
            wm_font_str = buf_to_cstr(&res_buf);
            if (wm_font_str != NULL) font_name = wm_font_str;
        }
        corepdf_buf_free(&res_buf);
        for (size_t i = 0; i < n_pages && st == COREPDF_OK; i++) {
            char *content = buf_to_cstr(&pages[i]);
            if (content == NULL) {
                st = COREPDF_ERR_NOMEM;
                break;
            }
            corepdf_buf_t wm_out;
            memset(&wm_out, 0, sizeof(wm_out));
            st = corepdf_add_watermark_embed(&wm_out, content, wm_text, font_name, page_w, page_h, embed);
            free(content);
            if (st == COREPDF_OK) {
                corepdf_buf_free(&pages[i]);
                pages[i] = wm_out;
            } else {
                corepdf_buf_free(&wm_out);
            }
        }
    }

    if (st == COREPDF_OK && embed) {
        /* Blood discards ensure_ascii results; keep that best-effort. */
        (void)corepdf_font_ensure_ascii(reg, "Helvetica");
        (void)corepdf_font_ensure_ascii(reg, "Helvetica-Bold");
    }

    if (st == COREPDF_OK) st = corepdf_emit_fonts(&doc, reg, mode, &fonts, &n_fonts);

    uint64_t meta_id = 0;
    uint64_t srgb_id = 0;
    uint64_t gray_id = 0;
    uint64_t oi_id = 0;
    if (st == COREPDF_OK && opts->compliant) {
        st = corepdf_struct_manager_init(&mgr, true, &doc);
        mgr_started = (st == COREPDF_OK);
    }
    if (st == COREPDF_OK && opts->compliant) {
        if (n_pages > SIZE_MAX / sizeof(uint64_t)) {
            st = COREPDF_ERR_RANGE;
        } else if (n_pages != 0) {
            p_ids = (uint64_t *)malloc(n_pages * sizeof(uint64_t));
            if (p_ids == NULL) st = COREPDF_ERR_NOMEM;
        }
    }
    for (size_t i = 0; st == COREPDF_OK && opts->compliant && i < n_pages; i++) {
        corepdf_struct_elem_t elem;
        memset(&elem, 0, sizeof(elem));
        st = corepdf_struct_new_elem(&elem, "P", mgr.doc_id);
        if (st == COREPDF_OK) {
            elem.mcids = (uint64_t *)malloc(sizeof(uint64_t));
            if (elem.mcids == NULL) {
                corepdf_struct_elem_free(&elem);
                st = COREPDF_ERR_NOMEM;
            } else {
                elem.mcids[0] = 0;
                elem.n_mcids = 1;
                elem.page_index = (int64_t)i;
            }
        }
        if (st == COREPDF_OK) {
            /* add_element takes ownership only on success (structure.c). */
            st = corepdf_struct_add_element(&mgr, &doc, &elem);
            if (st != COREPDF_OK) corepdf_struct_elem_free(&elem);
        }
        if (st == COREPDF_OK) {
            if (mgr.n_elems == 0 || mgr.elem_ids == NULL) {
                st = COREPDF_ERR_INVALID;
            } else {
                p_ids[i] = mgr.elem_ids[mgr.n_elems - 1];
            }
        }
    }
    if (st == COREPDF_OK && opts->compliant) {
        corepdf_struct_elem_t elem;
        memset(&elem, 0, sizeof(elem));
        st = corepdf_struct_new_elem(&elem, "Document", mgr.root_id);
        if (st == COREPDF_OK) {
            elem.kid_refs = p_ids;
            elem.n_kid_refs = n_pages;
            p_ids = NULL; /* ownership moved into elem, then into mgr on success */
            st = corepdf_struct_add_element(&mgr, &doc, &elem);
            if (st != COREPDF_OK) corepdf_struct_elem_free(&elem);
        }
    }

    if (st == COREPDF_OK && opts->compliant) {
        corepdf_buf_t date_buf;
        corepdf_buf_t doc_buf;
        corepdf_buf_t inst_buf;
        memset(&date_buf, 0, sizeof(date_buf));
        memset(&doc_buf, 0, sizeof(doc_buf));
        memset(&inst_buf, 0, sizeof(inst_buf));
        st = join_keywords(note, &keywords_str);
        if (st == COREPDF_OK) st = corepdf_now_iso8601(&date_buf);
        if (st == COREPDF_OK) st = corepdf_uuid_from(&doc_buf, 1);
        if (st == COREPDF_OK) st = corepdf_uuid_from(&inst_buf, 2);
        if (st == COREPDF_OK) {
            date_str = buf_to_cstr(&date_buf);
            doc_id_str = buf_to_cstr(&doc_buf);
            inst_id_str = buf_to_cstr(&inst_buf);
            if (date_str == NULL || doc_id_str == NULL || inst_id_str == NULL) st = COREPDF_ERR_NOMEM;
        }
        corepdf_buf_free(&date_buf);
        corepdf_buf_free(&doc_buf);
        corepdf_buf_free(&inst_buf);
    }
    if (st == COREPDF_OK && opts->compliant) {
        corepdf_xmp_cfg_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.title = title_str;
        cfg.author = or_empty(note->metadata.author);
        cfg.subject = or_empty(note->metadata.subject);
        cfg.keywords = keywords_str;
        cfg.creator = "gocorepdfengine (blood)";
        cfg.producer = "gocorepdfengine (blood)";
        cfg.pdfa = true;
        cfg.pdfua = true;
        cfg.date = date_str;
        cfg.document_id = doc_id_str;
        cfg.instance_id = inst_id_str;
        st = corepdf_add_xmp_obj(&doc, &cfg, &meta_id);
        if (st == COREPDF_OK) st = corepdf_add_srgb_obj(&doc, &srgb_id);
        if (st == COREPDF_OK) st = corepdf_add_gray_obj(&doc, &gray_id);
        if (st == COREPDF_OK) st = corepdf_add_output_intent_obj(&doc, srgb_id, &oi_id);
    }

    if (st == COREPDF_OK && opts->compliant) {
        st = corepdf_struct_build_objects(&mgr, &sobjs, &n_sobjs);
        for (size_t i = 0; st == COREPDF_OK && i < n_sobjs; i++) {
            if (sobjs[i].is_stream) {
                st = corepdf_doc_add_stream_obj_at(&doc, sobjs[i].id, sobjs[i].dict,
                                                   sobjs[i].stream, sobjs[i].stream_len,
                                                   sobjs[i].compress);
            } else {
                st = corepdf_doc_add_obj_at(&doc, sobjs[i].id, sobjs[i].dict);
            }
        }
    }

    /* catalog_extra assembly per Blood: OutputIntents, UA extra, Metadata. */
    if (st == COREPDF_OK && opts->compliant) st = corepdf_push_output_intents_entry(&catalog_extra, oi_id);
    if (st == COREPDF_OK && opts->compliant) st = corepdf_struct_catalog_extra(&catalog_extra, &mgr);
    if (st == COREPDF_OK && opts->compliant) {
        st = corepdf_buf_push_fmt(&catalog_extra, "/Metadata %llu 0 R ",
                                  (unsigned long long)meta_id);
    }
    if (st == COREPDF_OK) {
        catalog_str = buf_to_cstr(&catalog_extra);
        if (catalog_str == NULL) st = COREPDF_ERR_NOMEM;
    }

    if (st == COREPDF_OK) {
        if (n_pages > SIZE_MAX / sizeof(corepdf_page_spec_t)) {
            st = COREPDF_ERR_RANGE;
        } else {
            specs = (corepdf_page_spec_t *)calloc(n_pages, sizeof(corepdf_page_spec_t));
            if (specs == NULL) st = COREPDF_ERR_NOMEM;
        }
    }
    for (size_t i = 0; st == COREPDF_OK && i < n_pages; i++) {
        st = corepdf_page_spec_init(&specs[i], page_w, page_h);
        if (st == COREPDF_OK && opts->compliant) st = corepdf_buf_push_str(&specs[i].content, "/P << /MCID 0 >> BDC\n");
        if (st == COREPDF_OK) st = corepdf_buf_push_bytes(&specs[i].content, pages[i].data, pages[i].len);
        if (st == COREPDF_OK && opts->compliant) st = corepdf_buf_push_str(&specs[i].content, "EMC\n");
        if (st == COREPDF_OK) {
            st = corepdf_font_res_clone_vec(fonts, n_fonts, &specs[i].fonts);
            if (st == COREPDF_OK) specs[i].n_fonts = n_fonts;
        }
        specs[i].tabs_s = opts->compliant;
        if (st == COREPDF_OK && opts->compliant) {
            corepdf_buf_t cs_buf;
            memset(&cs_buf, 0, sizeof(cs_buf));
            st = corepdf_push_page_colorspace_extra(&cs_buf, srgb_id, gray_id);
            if (st == COREPDF_OK) {
                char *cs_str = buf_to_cstr(&cs_buf);
                if (cs_str == NULL) {
                    st = COREPDF_ERR_NOMEM;
                } else {
                    free(specs[i].colorspace_extra);
                    specs[i].colorspace_extra = cs_str;
                }
            }
            corepdf_buf_free(&cs_buf);
        }
        if (st == COREPDF_OK && opts->compliant) {
            int64_t parents = corepdf_struct_page_parents(&mgr, (int64_t)i);
            specs[i].struct_parents = parents >= 0 ? parents : (int64_t)i;
        }
    }

    if (st == COREPDF_OK) {
        corepdf_finish_opts_t fopts;
        memset(&fopts, 0, sizeof(fopts));
        fopts.mode = mode;
        fopts.title = title_str;
        fopts.author = or_empty(note->metadata.author);
        fopts.lang = "en-US";
        /* finish_pdf does not take ownership of specs/catalog_str. */
        st = corepdf_finish_pdf(&doc, &fopts, specs, n_pages, catalog_str, &temp_out);
    }
    if (st == COREPDF_OK) {
        corepdf_buf_reset(out);
        st = corepdf_buf_push_bytes(out, temp_out.data, temp_out.len);
    }

    corepdf_buf_free(&temp_out);
    free_specs(specs, n_pages);
    free(catalog_str);
    corepdf_buf_free(&catalog_extra);
    free(inst_id_str);
    free(doc_id_str);
    free(date_str);
    free(keywords_str);
    free(title_str);
    corepdf_struct_free_objects(sobjs, n_sobjs);
    free(p_ids);
    if (mgr_started) corepdf_struct_manager_free(&mgr);
    corepdf_font_res_free_vec(fonts, n_fonts);
    free(wm_font_str);
    free_pages(pages, n_pages);
    corepdf_table_layout_free(&tbl);
    corepdf_flow_free(&fl);
    corepdf_doc_free(&doc);
    return st;
}

corepdf_status_t corepdf_render_note(const corepdf_contract_note_t *note, const corepdf_render_opts_t *opts,
                                     corepdf_buf_t *out) {
    if (note == NULL || opts == NULL || out == NULL) return COREPDF_ERR_INVALID;
    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    /* Best-effort, as in Blood render_note / the bench path. */
    uint64_t idx = 0;
    (void)corepdf_font_register_standard(&reg, "Helvetica", &idx);
    (void)idx;
    idx = 0;
    (void)corepdf_font_register_standard(&reg, "Helvetica-Bold", &idx);
    (void)idx;
    corepdf_status_t st = corepdf_render_note_reg(note, opts, &reg, out);
    corepdf_font_registry_free(&reg);
    return st;
}

corepdf_status_t corepdf_render_note_simple(const corepdf_contract_note_t *note, corepdf_buf_t *out) {
    if (note == NULL || out == NULL) return COREPDF_ERR_INVALID;
    corepdf_render_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.compliant = false;
    opts.watermark = "";
    return corepdf_render_note(note, &opts, out);
}
