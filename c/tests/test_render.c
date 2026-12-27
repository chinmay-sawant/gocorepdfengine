#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "font.h"
#include "layout.h"
#include "model.h"
#include "render.h"
#include "status.h"
#include "types.h"

static char *x_dup(const char *s) {
    size_t n = strlen(s) + 1;
    char *copy = (char *)malloc(n);
    assert(copy != NULL);
    memcpy(copy, s, n);
    return copy;
}

static bool rgb_is(corepdf_rgb_t c, unsigned int r, unsigned int g, unsigned int b) {
    return fabs(c.r - (double)r / 255.0) < 1e-9 &&
           fabs(c.g - (double)g / 255.0) < 1e-9 &&
           fabs(c.b - (double)b / 255.0) < 1e-9;
}

static bool text_is(const char *actual, const char *expect) {
    return actual != NULL && strcmp(actual, expect) == 0;
}

/* Hand-built retail note: zeroed struct + strdup'd fields + 2 trades. */
static void make_sample_note(corepdf_contract_note_t *note) {
    memset(note, 0, sizeof(*note));
    note->document_type = x_dup("contract_note_retail");
    note->metadata.title = x_dup("Contract Note - CN2024001");
    note->metadata.author = x_dup("Test Author");
    note->metadata.subject = x_dup("Equity Trade Confirmation");
    note->client.name = x_dup("Rahul Sharma");
    note->client.code = x_dup("RS9988");
    note->client.pan = x_dup("ABCDE1234F");
    note->footer.font = x_dup("Helvetica:8:000:center");
    note->footer.text = x_dup("Zerodha Broking Ltd. | Confidential");
    note->trades = (corepdf_trade_t *)calloc(2, sizeof(corepdf_trade_t));
    assert(note->trades != NULL);
    note->n_trades = 2;

    corepdf_trade_t *t0 = &note->trades[0];
    t0->id = 1;
    t0->time = x_dup("09:15:01");
    t0->symbol = x_dup("TATASTEEL");
    t0->isin = x_dup("INE081A01012");
    t0->action = x_dup("BUY");
    t0->qty = 10;
    t0->price = 145.5;
    t0->total = 1455.0;
    t0->currency = x_dup("INR");

    corepdf_trade_t *t1 = &note->trades[1];
    t1->id = 2;
    t1->time = x_dup("09:15:02");
    t1->symbol = x_dup("INFY");
    t1->isin = x_dup("INE009A01021");
    t1->action = x_dup("SELL");
    t1->qty = 5;
    t1->price = 1650.0;
    t1->total = 8250.0;
    t1->currency = x_dup("INR");

    note->financials.net_obligation = 6795.0;
    note->financials.stt_tax = 12.5;
}

static void test_build_table_retail(void) {
    corepdf_contract_note_t note;
    make_sample_note(&note);

    corepdf_table_layout_t tbl;
    memset(&tbl, 0, sizeof(tbl));
    assert(corepdf_build_table(&note, &tbl) == COREPDF_OK);
    assert(tbl.n_rows == 9);
    assert(tbl.rows[0].n_cells == 6);
    assert(text_is(tbl.rows[0].cells[0].text, "CONTRACT NOTE"));
    /* Header band #154360, white fg. */
    assert(rgb_is(tbl.rows[0].cells[0].bg, 0x15u, 0x43u, 0x60u));
    assert(rgb_is(tbl.rows[0].cells[0].fg, 0xFFu, 0xFFu, 0xFFu));
    assert(tbl.rows[0].cells[0].has_bg);
    /* Section band #21618C. */
    assert(text_is(tbl.rows[1].cells[0].text, "SECTION A: CLIENT INFORMATION"));
    assert(rgb_is(tbl.rows[1].cells[0].bg, 0x21u, 0x61u, 0x8Cu));
    assert(rgb_is(tbl.rows[1].cells[0].fg, 0xFFu, 0xFFu, 0xFFu));
    /* Trade header row, table-head bg #D4E6F1. */
    assert(text_is(tbl.rows[4].cells[0].text, "Symbol"));
    assert(rgb_is(tbl.rows[4].cells[0].bg, 0xD4u, 0xE6u, 0xF1u));
    /* First trade: no alt bg, BUY green #27AE60. */
    assert(text_is(tbl.rows[5].cells[0].text, "TATASTEEL"));
    assert(!tbl.rows[5].cells[0].has_bg);
    assert(text_is(tbl.rows[5].cells[2].text, "BUY"));
    assert(rgb_is(tbl.rows[5].cells[2].fg, 0x27u, 0xAEu, 0x60u));
    /* Second trade: alt bg #F8F9F9, SELL red #E74C3C. */
    assert(text_is(tbl.rows[6].cells[0].text, "INFY"));
    assert(text_is(tbl.rows[6].cells[2].text, "SELL"));
    assert(tbl.rows[6].cells[0].has_bg);
    assert(rgb_is(tbl.rows[6].cells[0].bg, 0xF8u, 0xF9u, 0xF9u));
    assert(rgb_is(tbl.rows[6].cells[2].fg, 0xE7u, 0x4Cu, 0x3Cu));
    /* Summary row + summary bg #A9CCE3 on the total-payable cell. */
    assert(text_is(tbl.rows[8].cells[0].text, "Net Obligation"));
    assert(text_is(tbl.rows[8].cells[4].text, "Total Payable"));
    assert(rgb_is(tbl.rows[8].cells[5].bg, 0xA9u, 0xCCu, 0xE3u));

    corepdf_table_layout_free(&tbl);
    corepdf_note_free(&note);
}

static void test_build_table_empty_trades(void) {
    corepdf_contract_note_t note;
    memset(&note, 0, sizeof(note));
    note.document_type = x_dup("contract_note_retail");
    note.client.name = x_dup("No Trades");

    corepdf_table_layout_t tbl;
    memset(&tbl, 0, sizeof(tbl));
    assert(corepdf_build_table(&note, &tbl) == COREPDF_OK);
    assert(tbl.n_rows == 7);
    assert(text_is(tbl.rows[6].cells[0].text, "Net Obligation"));

    corepdf_table_layout_free(&tbl);
    corepdf_note_free(&note);
}

static void test_null_inputs(void) {
    corepdf_contract_note_t note;
    make_sample_note(&note);
    corepdf_table_layout_t tbl;
    memset(&tbl, 0, sizeof(tbl));
    corepdf_render_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.compliant = false;
    opts.watermark = "";
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_buf_push_str(&buf, "keep") == COREPDF_OK);
    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);

    assert(corepdf_build_table(NULL, &tbl) == COREPDF_ERR_INVALID);
    assert(corepdf_build_table(&note, NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_render_note(NULL, &opts, &buf) == COREPDF_ERR_INVALID);
    assert(corepdf_render_note(&note, NULL, &buf) == COREPDF_ERR_INVALID);
    assert(corepdf_render_note(&note, &opts, NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_render_note_reg(NULL, &opts, &reg, &buf) == COREPDF_ERR_INVALID);
    assert(corepdf_render_note_reg(&note, NULL, &reg, &buf) == COREPDF_ERR_INVALID);
    assert(corepdf_render_note_reg(&note, &opts, NULL, &buf) == COREPDF_ERR_INVALID);
    assert(corepdf_render_note_reg(&note, &opts, &reg, NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_render_note_simple(NULL, &buf) == COREPDF_ERR_INVALID);
    assert(corepdf_render_note_simple(&note, NULL) == COREPDF_ERR_INVALID);

    /* Failed calls leave the output buffer untouched. */
    assert(buf.len == 4);
    assert(memcmp(buf.data, "keep", 4) == 0);

    corepdf_buf_free(&buf);
    corepdf_font_registry_free(&reg);
    corepdf_note_free(&note);
}

static void test_build_free_loop(void) {
    corepdf_contract_note_t note;
    make_sample_note(&note);
    for (int i = 0; i < 50; i++) {
        corepdf_table_layout_t tbl;
        memset(&tbl, 0, sizeof(tbl));
        assert(corepdf_build_table(&note, &tbl) == COREPDF_OK);
        assert(tbl.n_rows == 9);
        corepdf_table_layout_free(&tbl);
    }
    corepdf_note_free(&note);
}

static void test_render_paths_status(void) {
    corepdf_contract_note_t note;
    make_sample_note(&note);
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);

    /* Layout/font/engine may still be stubs: OK or NOT_IMPLEMENTED, but
     * the error paths must be ASan/LSan-clean (checked at process exit). */
    for (int i = 0; i < 5; i++) {
        corepdf_buf_reset(&buf);
        corepdf_status_t st = corepdf_render_note_simple(&note, &buf);
        assert(st == COREPDF_OK || st == COREPDF_ERR_NOT_IMPLEMENTED);
        if (st == COREPDF_OK) {
            assert(buf.len >= 8 && memcmp(buf.data, "%PDF-2.0", 8) == 0);
        }
    }

    corepdf_render_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.compliant = true;
    opts.watermark = "CONFIDENTIAL";
    corepdf_buf_reset(&buf);
    corepdf_status_t st = corepdf_render_note(&note, &opts, &buf);
    assert(st == COREPDF_OK || st == COREPDF_ERR_NOT_IMPLEMENTED);
    if (st == COREPDF_OK) {
        assert(buf.len >= 8 && memcmp(buf.data, "%PDF-2.0", 8) == 0);
    }

    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    opts.compliant = false;
    opts.watermark = "";
    corepdf_buf_reset(&buf);
    st = corepdf_render_note_reg(&note, &opts, &reg, &buf);
    assert(st == COREPDF_OK || st == COREPDF_ERR_NOT_IMPLEMENTED);
    corepdf_font_registry_free(&reg);

    corepdf_buf_free(&buf);
    corepdf_note_free(&note);
}

/* Audit regression: a note claiming keywords without an array must fail
 * cleanly in the compliant path instead of dereferencing NULL. */
static void test_keywords_null_array(void) {
    corepdf_contract_note_t note;
    memset(&note, 0, sizeof(note));
    note.metadata.n_keywords = 2;
    note.metadata.keywords = NULL;
    corepdf_render_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.compliant = true;
    opts.watermark = "";
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_render_note(&note, &opts, &buf) == COREPDF_ERR_INVALID);
    corepdf_buf_free(&buf);
    corepdf_note_free(&note);
}

static bool bytes_contain(const unsigned char *data, size_t len, const char *needle) {
    size_t nlen = strlen(needle);
    if (len < nlen) return false;
    for (size_t i = 0; i + nlen <= len; i++) {
        if (memcmp(data + i, needle, nlen) == 0) return true;
    }
    return false;
}

/* Repeated compliant render_note calls: each call builds a fresh
 * registry/doc and must succeed with identical struct output, clean
 * under ASan+LSan at exit (make test). One P StructElem per page
 * (Blood granularity, MCID 0) is visible in the plain struct dicts. */
static void test_render_note_repeated(void) {
    corepdf_contract_note_t note;
    make_sample_note(&note);
    corepdf_render_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.compliant = true;
    opts.watermark = "";
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    for (int i = 0; i < 3; i++) {
        corepdf_buf_reset(&buf);
        assert(corepdf_render_note(&note, &opts, &buf) == COREPDF_OK);
        assert(buf.len >= 8 && memcmp(buf.data, "%PDF-2.0", 8) == 0);
        assert(bytes_contain(buf.data, buf.len,
                             "/Type /StructElem /S /P /P "));
        assert(bytes_contain(buf.data, buf.len, "/K [ 0 ]"));
    }
    corepdf_buf_free(&buf);
    corepdf_note_free(&note);
}

int main(void) {
    test_build_table_retail();
    test_build_table_empty_trades();
    test_null_inputs();
    test_build_free_loop();
    test_render_paths_status();
    test_keywords_null_array();
    test_render_note_repeated();
    return 0;
}
