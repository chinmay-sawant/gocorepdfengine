#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "model.h"

static void assert_streq(const char *got, const char *expect) {
    assert(got != NULL);
    assert(strcmp(got, expect) == 0);
}

static void assert_buf_eq(const corepdf_buf_t *buf, const char *expect) {
    assert(buf->len == strlen(expect));
    assert(buf->len == 0 || memcmp(buf->data, expect, buf->len) == 0);
}

static void assert_money(double value, const char *expect) {
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_push_money(&buf, value) == COREPDF_OK);
    assert_buf_eq(&buf, expect);
    corepdf_buf_free(&buf);
}

static void assert_kind(const corepdf_contract_note_t *note, const char *expect) {
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_note_kind(&buf, note) == COREPDF_OK);
    assert_buf_eq(&buf, expect);
    corepdf_buf_free(&buf);
}

static void parse_ok(corepdf_contract_note_t *note, const char *json) {
    memset(note, 0, sizeof(*note));
    assert(corepdf_note_from_json(note, json, strlen(json)) == COREPDF_OK);
}

static void expect_error(const char *json) {
    corepdf_contract_note_t note;
    memset(&note, 0, sizeof(note));
    corepdf_status_t st = corepdf_note_from_json(&note, json, strlen(json));
    assert(st == COREPDF_ERR_PARSE || st == COREPDF_ERR_RANGE);
    /* Out-note is left untouched on error. */
    assert(note.document_type == NULL);
    assert(note.trades == NULL && note.n_trades == 0);
    assert(note.metadata.keywords == NULL && note.metadata.n_keywords == 0);
}

static char *slurp_file(const char *path, size_t *out_len) {
    FILE *fp = fopen(path, "rb");
    assert(fp != NULL);
    assert(fseek(fp, 0, SEEK_END) == 0);
    long size_long = ftell(fp);
    assert(size_long >= 0);
    size_t size = (size_t)size_long;
    assert(fseek(fp, 0, SEEK_SET) == 0);
    char *data = (char *)malloc(size + 1u);
    assert(data != NULL);
    assert(fread(data, 1, size, fp) == size);
    assert(fclose(fp) == 0);
    data[size] = '\0';
    *out_len = size;
    return data;
}

static void test_retail_file(void) {
    corepdf_contract_note_t note;
    memset(&note, 0, sizeof(note));
    assert(corepdf_load_note(&note, "sampledata/zerodha/retail_investor.json") == COREPDF_OK);
    assert_streq(note.document_type, "contract_note_retail");
    assert(note.n_trades == 2u);
    assert(note.n_trades > 0);
    assert_streq(note.client.name, "Rahul Sharma");
    assert_streq(note.client.code, "RS9988");
    assert_streq(note.client.pan, "ABCDE1234F");
    assert_streq(note.footer.font, "Helvetica:8:000:center");
    assert_streq(note.footer.text, "Zerodha Broking Ltd. | Contract Note - CN2024001 | Confidential");
    assert_streq(note.footer.link, "");
    assert_streq(note.metadata.title, "Contract Note - CN2024001");
    assert_streq(note.metadata.author, "GoPDFSUIT Engine");
    assert_streq(note.metadata.subject, "Equity Trade Confirmation");
    assert(note.metadata.n_keywords == 4u);
    assert_streq(note.metadata.keywords[0], "finance");
    assert_streq(note.metadata.keywords[3], "legal");
    assert_streq(note.compliance.pdf_standard, "PDF/A-4");
    assert_streq(note.compliance.accessibility, "PDF/UA-2");
    assert_streq(note.compliance.icc_profile, "sRGB_v4_ICC_preference.icc");
    assert(note.digital_signature.enable);
    assert_streq(note.digital_signature.reason, "I am the author of this document");
    assert_streq(note.digital_signature.contact_info, "compliance@brokerage.com");
    assert(note.trades[0].id == 0u);
    assert_streq(note.trades[0].time, "");
    assert_streq(note.trades[0].symbol, "TATASTEEL");
    assert_streq(note.trades[0].isin, "INE081A01012");
    assert_streq(note.trades[0].action, "BUY");
    assert(note.trades[0].qty == 10u);
    assert(note.trades[0].price == 145.5);
    assert(note.trades[0].total == 1455.0);
    assert_streq(note.trades[0].currency, "\xE2\x82\xB9");
    assert_streq(note.trades[1].symbol, "INFY");
    assert_streq(note.trades[1].action, "SELL");
    assert(note.trades[1].qty == 5u);
    assert(note.trades[1].price == 1650.0);
    assert(note.financials.net_obligation == 6795.0);
    assert(note.financials.stt_tax == 12.5);
    assert(!note.features.bookmarks);
    assert_streq(note.features.watermark, "");
    assert(note.summary.total_turnover == 0.0);
    assert_streq(note.compliance_audit.timestamp, "");
    assert(!note.compliance_audit.auditor_signature_placeholder);
    assert_kind(&note, "retail");
    corepdf_note_free(&note);
    assert(note.document_type == NULL && note.trades == NULL);
}

static void test_active_and_hft_files_expand(void) {
    corepdf_contract_note_t active;
    memset(&active, 0, sizeof(active));
    assert(corepdf_load_note(&active, "sampledata/zerodha/active_trader.json") == COREPDF_OK);
    assert_streq(active.document_type, "contract_note_active");
    assert_kind(&active, "active");
    assert(active.n_trades == 4u);
    assert_streq(active.features.watermark, "CONFIDENTIAL");
    assert(active.features.bookmarks);
    assert(active.features.internal_links);
    assert_streq(active.client.name, "Priya Venkatesh");
    assert_streq(active.footer.text, "Zerodha Broking Ltd. | Active Trader Note | Confidential");
    assert_streq(active.metadata.title, "");
    assert(active.summary.total_turnover == 4500200.0);
    assert(corepdf_expand_trades(&active, 40, 43) == COREPDF_OK);
    assert(active.n_trades == 40u);
    assert(active.trades[0].id == 1u);
    assert_streq(active.trades[0].time, "09:15:00");
    assert_streq(active.trades[1].time, "09:15:01");
    assert(active.trades[39].id == 40u);
    assert(active.trades[0].qty > 0u);
    assert(active.trades[0].price >= 100.0 && active.trades[0].price < 3500.0);
    double turnover = 0.0;
    for (size_t i = 0; i < active.n_trades; i++) turnover += active.trades[i].total;
    assert(active.summary.total_turnover == turnover);
    assert(active.summary.total_turnover > 0.0);
    assert(active.summary.brokerage == 20.0);
    assert(active.summary.regulatory_charges == 150.0);
    corepdf_note_free(&active);

    corepdf_contract_note_t hft;
    memset(&hft, 0, sizeof(hft));
    assert(corepdf_load_note(&hft, "sampledata/zerodha/hft_algo.json") == COREPDF_OK);
    assert_streq(hft.document_type, "contract_note_hft");
    assert_kind(&hft, "hft");
    assert(hft.n_trades == 3u);
    assert(hft.trades[0].id == 1u);
    assert_streq(hft.trades[0].time, "09:15:01");
    assert(hft.trades[2].id == 2000u);
    assert_streq(hft.compliance_audit.timestamp, "2024-02-12T17:00:00Z");
    assert(hft.compliance_audit.auditor_signature_placeholder);
    assert(hft.summary.total_turnover == 0.0);
    assert(corepdf_expand_trades(&hft, 2000, 44) == COREPDF_OK);
    assert(hft.n_trades == 2000u);
    assert(hft.trades[1999].id == 2000u);
    assert_streq(hft.trades[1999].time, "09:48:19");
    /* Blood: summary only rewritten for active notes or notes carrying
     * a non-zero summary; the hft sample has neither. */
    assert(hft.summary.total_turnover == 0.0);
    assert(hft.summary.brokerage == 0.0);
    corepdf_note_free(&hft);
}

static void test_expand_semantics(void) {
    corepdf_contract_note_t retail;
    parse_ok(&retail,
        "{\"document_type\":\"contract_note_retail\","
        "\"metadata\":{\"title\":\"T\",\"author\":\"A\",\"subject\":\"S\",\"keywords\":[]},"
        "\"client\":{\"name\":\"Rahul\",\"code\":\"R1\",\"pan\":\"P1\"},"
        "\"footer\":{\"font\":\"F\",\"text\":\"foot\"},"
        "\"trades\":[{\"symbol\":\"TATASTEEL\",\"isin\":\"I1\",\"action\":\"BUY\",\"qty\":10,\"price\":145.5,\"total\":1455.0,\"currency\":\"INR\"},"
        "{\"symbol\":\"INFY\",\"isin\":\"I2\",\"action\":\"SELL\",\"qty\":5,\"price\":1650.0,\"total\":8250.0}]}");
    /* Retail guard: count <= existing trades keeps the JSON trades. */
    assert(corepdf_expand_trades(&retail, 2, 42) == COREPDF_OK);
    assert(retail.n_trades == 2u);
    assert_streq(retail.trades[0].symbol, "TATASTEEL");
    /* Zero count keeps trades for every kind. */
    assert(corepdf_expand_trades(&retail, 0, 42) == COREPDF_OK);
    assert(retail.n_trades == 2u);
    assert_streq(retail.trades[0].symbol, "TATASTEEL");
    /* Larger count replaces them. */
    assert(corepdf_expand_trades(&retail, 4, 42) == COREPDF_OK);
    assert(retail.n_trades == 4u);
    assert(retail.trades[0].id == 1u);
    assert_streq(retail.trades[0].time, "09:15:00");
    corepdf_note_free(&retail);

    /* Determinism for a fixed seed, via clones (Blood test shape). */
    corepdf_contract_note_t base;
    parse_ok(&base,
        "{\"document_type\":\"contract_note_active\","
        "\"client\":{\"name\":\"Priya\",\"code\":\"PV1\",\"pan\":\"P1\"},"
        "\"trades\":[{\"symbol\":\"HDFCBANK\",\"action\":\"BUY\",\"qty\":100,\"price\":1450.0,\"total\":145000.0}]}");
    corepdf_contract_note_t a;
    corepdf_contract_note_t b;
    memset(&a, 0, sizeof(a));
    memset(&b, 0, sizeof(b));
    assert(corepdf_clone_note(&a, &base) == COREPDF_OK);
    assert(corepdf_clone_note(&b, &base) == COREPDF_OK);
    assert(corepdf_expand_trades(&a, 5, 42) == COREPDF_OK);
    assert(corepdf_expand_trades(&b, 5, 42) == COREPDF_OK);
    assert(a.n_trades == 5u && b.n_trades == 5u);
    assert_streq(a.trades[0].symbol, b.trades[0].symbol);
    assert_streq(a.trades[0].action, b.trades[0].action);
    assert(a.trades[0].qty == b.trades[0].qty);
    assert(a.trades[0].price == b.trades[0].price);
    assert(a.trades[0].total == b.trades[0].total);
    assert_streq(a.trades[0].time, b.trades[0].time);
    assert_streq(a.trades[4].symbol, b.trades[4].symbol);
    assert(a.trades[4].price == b.trades[4].price);
    assert(base.n_trades == 1u);
    /* Active notes gain a summary even when the JSON had none. */
    assert(a.summary.total_turnover > 0.0);
    assert(a.summary.brokerage == 20.0);
    assert(a.summary.regulatory_charges == 150.0);
    assert(corepdf_expand_trades(&a, 5, 42) == COREPDF_OK);
    assert(a.n_trades == 5u);
    corepdf_note_free(&base);
    corepdf_note_free(&a);
    corepdf_note_free(&b);

    corepdf_contract_note_t note;
    parse_ok(&note, "{}");
    assert(corepdf_expand_trades(NULL, 5, 42) == COREPDF_ERR_INVALID);
    corepdf_note_free(&note);
}

static void test_expand_interning(void) {
    /* Golden seed-42 expansion captured from the pre-interning impl:
     * interned strings must not change any expanded value. */
    corepdf_contract_note_t note;
    parse_ok(&note,
        "{\"document_type\":\"contract_note_active\","
        "\"client\":{\"name\":\"Priya\",\"code\":\"PV1\",\"pan\":\"P1\"}}");
    assert(corepdf_expand_trades(&note, 5, 42) == COREPDF_OK);
    assert(note.n_trades == 5u);
    assert_streq(note.trades[0].time, "09:15:00");
    assert_streq(note.trades[0].symbol, "BANKNIFTY24FEB46000PE");
    assert_streq(note.trades[0].action, "SELL");
    assert(note.trades[0].qty == 90u);
    assert(fabs(note.trades[0].price - 1270.24) < 1e-9);
    assert(fabs(note.trades[0].total - 114321.6) < 1e-6);
    assert_streq(note.trades[1].symbol, "NIFTY24FEB22000CE");
    assert_streq(note.trades[1].action, "BUY");
    assert(note.trades[1].qty == 260u);
    assert(fabs(note.trades[1].price - 2822.14) < 1e-9);
    assert_streq(note.trades[2].symbol, "ICICIBANK");
    assert(note.trades[2].qty == 80u);
    assert(fabs(note.trades[2].price - 1776.16) < 1e-9);
    assert_streq(note.trades[3].symbol, "ADANIENT");
    assert_streq(note.trades[3].action, "SELL");
    assert(note.trades[3].qty == 70u);
    assert(fabs(note.trades[3].price - 791.67) < 1e-9);
    assert_streq(note.trades[4].symbol, "LT");
    assert(note.trades[4].qty == 480u);
    assert(fabs(note.trades[4].price - 2442.41) < 1e-9);
    assert(fabs(note.summary.total_turnover - 2217944.5) < 1e-6);

    /* Repeated symbol/action/isin/currency values are shared within
     * one expansion; times stay unique. Re-expanding frees the old
     * shared array exactly once (ASan would flag a double free). */
    assert(corepdf_expand_trades(&note, 500, 42) == COREPDF_OK);
    assert(note.n_trades == 500u);
    assert_streq(note.trades[0].symbol, "BANKNIFTY24FEB46000PE");
    size_t repeat = 1;
    while (repeat < note.n_trades && strcmp(note.trades[repeat].symbol, note.trades[0].symbol) != 0) repeat++;
    assert(repeat < note.n_trades);
    assert(note.trades[repeat].symbol == note.trades[0].symbol);
    size_t repeat_sell = 1;
    while (repeat_sell < note.n_trades && strcmp(note.trades[repeat_sell].action, note.trades[0].action) != 0) repeat_sell++;
    assert(repeat_sell < note.n_trades);
    assert(note.trades[repeat_sell].action == note.trades[0].action);
    assert(note.trades[1].action != note.trades[0].action);
    for (size_t i = 0; i < note.n_trades; i++) {
        assert(note.trades[i].isin == note.trades[0].isin);
        assert(note.trades[i].currency == note.trades[0].currency);
    }
    assert(note.trades[0].time != note.trades[1].time);
    assert(strcmp(note.trades[0].time, note.trades[1].time) != 0);

    /* Cloning an expanded note deep-copies per field: the clone is
     * independent of the original and of itself, and stays valid
     * after the original is freed. */
    corepdf_contract_note_t clone;
    memset(&clone, 0, sizeof(clone));
    assert(corepdf_clone_note(&clone, &note) == COREPDF_OK);
    assert(clone.trades[0].symbol != note.trades[0].symbol);
    assert(clone.trades[repeat].symbol != clone.trades[0].symbol);
    assert_streq(clone.trades[repeat].symbol, "BANKNIFTY24FEB46000PE");
    char first_char = clone.trades[0].symbol[0];
    clone.trades[0].symbol[0] = 'Z';
    assert(clone.trades[repeat].symbol[0] == first_char);
    assert(note.trades[0].symbol[0] == first_char);
    corepdf_note_free(&note);
    assert_streq(clone.trades[repeat].symbol, "BANKNIFTY24FEB46000PE");
    assert_streq(clone.trades[0].time, "09:15:00");
    corepdf_note_free(&clone);
}

static void test_clone_independence(void) {
    corepdf_contract_note_t orig;
    parse_ok(&orig,
        "{\"document_type\":\"contract_note_retail\","
        "\"metadata\":{\"title\":\"T\",\"author\":\"A\",\"subject\":\"S\",\"keywords\":[\"finance\",\"contract\"]},"
        "\"client\":{\"name\":\"Rahul Sharma\",\"code\":\"RS\",\"pan\":\"P\"},"
        "\"footer\":{\"font\":\"F\",\"text\":\"foot text\"},"
        "\"trades\":[{\"symbol\":\"TATASTEEL\",\"isin\":\"I1\",\"action\":\"BUY\",\"qty\":10,\"price\":145.5,\"total\":1455.0,\"currency\":\"INR\"}]}");
    corepdf_contract_note_t clone;
    memset(&clone, 0, sizeof(clone));
    assert(corepdf_clone_note(NULL, &orig) == COREPDF_ERR_INVALID);
    assert(corepdf_clone_note(&clone, NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_clone_note(&clone, &orig) == COREPDF_OK);
    assert(clone.trades != orig.trades);
    assert(clone.metadata.keywords != orig.metadata.keywords);
    assert(clone.client.name != orig.client.name);
    /* Mutating the clone must not touch the original. */
    clone.client.name[0] = 'X';
    clone.footer.text[0] = 'F';
    clone.trades[0].symbol[0] = 'Z';
    clone.metadata.keywords[0][0] = 'Z';
    assert_streq(orig.client.name, "Rahul Sharma");
    assert_streq(orig.footer.text, "foot text");
    assert_streq(orig.trades[0].symbol, "TATASTEEL");
    assert_streq(orig.metadata.keywords[0], "finance");
    /* Freeing the original must not invalidate the clone. */
    corepdf_note_free(&orig);
    assert_streq(clone.document_type, "contract_note_retail");
    assert_streq(clone.client.name, "Xahul Sharma");
    assert_streq(clone.metadata.keywords[0], "Zinance");
    assert_streq(clone.metadata.keywords[1], "contract");
    assert(clone.metadata.n_keywords == 2u);
    assert(clone.n_trades == 1u);
    assert_streq(clone.trades[0].symbol, "ZATASTEEL");
    assert(clone.trades[0].qty == 10u);
    assert(clone.trades[0].price == 145.5);
    corepdf_note_free(&clone);

    /* Cloning a zeroed note yields owned empty strings. */
    corepdf_contract_note_t empty;
    corepdf_contract_note_t empty_clone;
    memset(&empty, 0, sizeof(empty));
    memset(&empty_clone, 0, sizeof(empty_clone));
    assert(corepdf_clone_note(&empty_clone, &empty) == COREPDF_OK);
    assert_streq(empty_clone.document_type, "");
    assert_streq(empty_clone.client.name, "");
    assert(empty_clone.n_trades == 0);
    corepdf_note_free(&empty);
    corepdf_note_free(&empty_clone);
}

static void test_push_money(void) {
    /* Blood money() cases. */
    assert_money(1455.0, "Rs.1455.00");
    assert_money(12.5, "Rs.12.50");
    assert_money(0.0, "Rs.0.00");
    assert_money(6795.0, "Rs.6795.00");
    assert_money(2400.05, "Rs.2400.05");
    assert_money(8250.0, "Rs.8250.00");
    assert_money(-3.5, "Rs.-3.50");
    /* Zero / negative edge semantics from Blood: */
    assert_money(-0.0, "Rs.0.00");
    assert_money(-0.004, "Rs.-0.00");
    assert_money(0.004, "Rs.0.00");
    assert_money(-12.5, "Rs.-12.50");
    assert_money(9.99, "Rs.9.99");
    /* No thousands separators in Blood money(). */
    assert_money(1234.5, "Rs.1234.50");
    assert_money(1000000.0, "Rs.1000000.00");
    /* Manual-format edges, byte-identical to the former push_fmt. */
    assert_money(0.005, "Rs.0.01");
    assert_money(-0.005, "Rs.-0.01");
    assert_money(9.999, "Rs.10.00");
    assert_money(123456789.12, "Rs.123456789.12");
    assert_money(9007199254740992.0, "Rs.9007199254740992.00");
    assert_money(2.675, "Rs.2.68");
    assert_money(1.005, "Rs.1.00");
    assert_money(999999999999999.0, "Rs.999999999999999.04");
    assert_money(-999999999999999.0, "Rs.-999999999999999.04");

    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_push_money(NULL, 1.0) == COREPDF_ERR_INVALID);
    assert(corepdf_push_money(&buf, INFINITY) == COREPDF_ERR_RANGE);
    assert(corepdf_push_money(&buf, NAN) == COREPDF_ERR_RANGE);
    assert(buf.len == 0);
    /* Appends rather than replacing. */
    assert(corepdf_buf_push_str(&buf, "amt=") == COREPDF_OK);
    assert(corepdf_push_money(&buf, 12.5) == COREPDF_OK);
    assert_buf_eq(&buf, "amt=Rs.12.50");
    corepdf_buf_free(&buf);
}

static void test_defaults_and_kinds(void) {
    corepdf_contract_note_t note;
    parse_ok(&note, "{}");
    assert_streq(note.document_type, "");
    assert_streq(note.compliance.pdf_standard, "");
    assert_streq(note.compliance.accessibility, "");
    assert_streq(note.compliance.icc_profile, "");
    assert_streq(note.metadata.title, "");
    assert_streq(note.metadata.author, "");
    assert_streq(note.metadata.subject, "");
    assert(note.metadata.keywords == NULL && note.metadata.n_keywords == 0);
    assert(!note.features.bookmarks && !note.features.internal_links);
    assert_streq(note.features.watermark, "");
    assert_streq(note.client.name, "");
    assert_streq(note.client.code, "");
    assert_streq(note.client.pan, "");
    assert_streq(note.footer.font, "");
    assert_streq(note.footer.text, "");
    assert_streq(note.footer.link, "");
    assert(!note.digital_signature.enable);
    assert_streq(note.digital_signature.reason, "");
    assert_streq(note.digital_signature.location, "");
    assert_streq(note.digital_signature.contact_info, "");
    assert(note.trades == NULL && note.n_trades == 0);
    assert(note.financials.net_obligation == 0.0 && note.financials.stt_tax == 0.0);
    assert(note.summary.total_turnover == 0.0);
    assert(note.summary.brokerage == 0.0);
    assert(note.summary.regulatory_charges == 0.0);
    assert_streq(note.compliance_audit.timestamp, "");
    assert(!note.compliance_audit.auditor_signature_placeholder);
    assert_kind(&note, "retail");
    corepdf_note_free(&note);

    parse_ok(&note, "{\"document_type\":\"something_else\",\"trades\":[]}");
    assert_kind(&note, "retail");
    corepdf_note_free(&note);

    parse_ok(&note, "{\"document_type\":\"contract_note_hft\"}");
    assert_kind(&note, "hft");
    corepdf_note_free(&note);

    parse_ok(&note, "{\"document_type\":\"contract_note_active\"}");
    assert_kind(&note, "active");
    corepdf_note_free(&note);

    assert(corepdf_note_kind(NULL, &note) == COREPDF_ERR_INVALID);
    {
        corepdf_buf_t buf;
        corepdf_buf_init(&buf);
        assert(corepdf_note_kind(&buf, NULL) == COREPDF_ERR_INVALID);
        corepdf_buf_free(&buf);
    }
}

static void test_string_escapes(void) {
    corepdf_contract_note_t note;
    parse_ok(&note,
        "{\"document_type\":\"A\\u20B9\\ud83d\\ude00\\nB\\\"\\\\\\/\\t\","
        "\"client\":{\"name\":\"X\"}}");
    assert_streq(note.document_type, "A\xE2\x82\xB9\xF0\x9F\x98\x80\nB\"\\/\t");
    assert_streq(note.client.name, "X");
    corepdf_note_free(&note);

    expect_error("{\"document_type\":\"bad\\x\"}");
    expect_error("{\"document_type\":\"\\ud83d\"}");
    expect_error("{\"document_type\":\"\\ude00\"}");
    expect_error("{\"document_type\":\"\\ud83d\\u0041\"}");
    expect_error("{\"document_type\":\"\\u00g0\"}");
    expect_error("{\"document_type\":\"a\x01" "b\"}");
}

static void test_wrong_types_and_numbers(void) {
    corepdf_contract_note_t note;
    memset(&note, 0, sizeof(note));
    assert(corepdf_note_from_json(&note, "", 0) == COREPDF_ERR_PARSE);
    assert(corepdf_note_from_json(NULL, "{}", 2) == COREPDF_ERR_INVALID);
    assert(corepdf_note_from_json(&note, NULL, 2) == COREPDF_ERR_INVALID);

    expect_error("   \n\t ");
    expect_error("[]");
    expect_error("123");
    expect_error("\"x\"");
    expect_error("null");
    expect_error("{}x");
    expect_error("{} {}");
    expect_error("{");
    expect_error("{\"document_type\":123}");
    expect_error("{\"document_type\":null}");
    expect_error("{\"trades\":{}}");
    expect_error("{\"trades\":[1]}");
    expect_error("{\"metadata\":{\"keywords\":[\"a\",1]}}");
    expect_error("{\"metadata\":{\"keywords\":\"finance\"}}");
    expect_error("{\"client\":{\"name\":true}}");
    expect_error("{\"client\":[]}");
    expect_error("{\"features\":{\"bookmarks\":\"yes\"}}");
    expect_error("{\"financials\":{\"net_obligation\":\"x\"}}");
    expect_error("{\"trades\":[{\"qty\":99999999999999999999999}]}");
    expect_error("{\"trades\":[{\"qty\":-5}]}");
    expect_error("{\"trades\":[{\"qty\":1.5}]}");
    expect_error("{\"trades\":[{\"qty\":01}]}");
    expect_error("{\"trades\":[{\"price\":\"12\"}]}");
    expect_error("{\"financials\":{\"net_obligation\":1e999}}");
    expect_error("{\"trades\":[{\"qty\":1,}]}");
    expect_error("{\"trades\":[{\"qty\":1}]}x");

    /* Exact u64 resolutions a double cannot hold. */
    parse_ok(&note, "{\"trades\":[{\"qty\":18446744073709551615,\"price\":1}]}");
    assert(note.n_trades == 1u);
    assert(note.trades[0].qty == UINT64_MAX);
    assert(note.trades[0].price == 1.0);
    corepdf_note_free(&note);

    parse_ok(&note, "{\"trades\":[{\"qty\":1e3,\"price\":2.5e1}]}");
    assert(note.trades[0].qty == 1000u);
    assert(note.trades[0].price == 25.0);
    corepdf_note_free(&note);

    /* Depth cap: 100 nested arrays must be rejected, not crash. */
    char deep[256];
    size_t deep_len = 0;
    for (size_t i = 0; i < 100u; i++) deep[deep_len++] = '[';
    for (size_t i = 0; i < 100u; i++) deep[deep_len++] = ']';
    memset(&note, 0, sizeof(note));
    assert(corepdf_note_from_json(&note, deep, deep_len) == COREPDF_ERR_PARSE);
}

static void test_load_missing(void) {
    corepdf_contract_note_t note;
    memset(&note, 0, sizeof(note));
    assert(corepdf_load_note(&note, "sampledata/zerodha/does_not_exist_12345.json") == COREPDF_ERR_IO);
    assert(note.document_type == NULL && note.trades == NULL);
    assert(corepdf_load_note(NULL, "sampledata/zerodha/retail_investor.json") == COREPDF_ERR_INVALID);
    assert(corepdf_load_note(&note, NULL) == COREPDF_ERR_INVALID);
}

static void test_mutation_loop(void) {
    size_t len = 0;
    char *text = slurp_file("sampledata/zerodha/retail_investor.json", &len);
    assert(len > 100u);

    /* Truncated copies at ~30 lengths: clean PARSE (or OK), never crash. */
    for (size_t k = 0; k < 30u; k++) {
        size_t cut = (len * k) / 30u;
        corepdf_contract_note_t note;
        memset(&note, 0, sizeof(note));
        corepdf_status_t st = corepdf_note_from_json(&note, text, cut);
        assert(st == COREPDF_OK || st == COREPDF_ERR_PARSE ||
               st == COREPDF_ERR_RANGE || st == COREPDF_ERR_NOMEM);
        if (st == COREPDF_OK) {
            corepdf_note_free(&note);
        } else {
            assert(note.document_type == NULL && note.trades == NULL);
        }
    }

    /* Single-byte flips across strings, numbers and structure. */
    static const unsigned char repl[] = {'"', '\\', '}', '9', 'x', 0x01u, 0xFFu, '{', ':', ',', 'e', '-'};
    char *copy = (char *)malloc(len + 1u);
    assert(copy != NULL);
    for (size_t iter = 0; iter < 180u; iter++) {
        memcpy(copy, text, len + 1u);
        size_t pos = (iter * 131u + 17u) % len;
        copy[pos] = (char)repl[iter % (sizeof(repl) / sizeof(repl[0]))];
        corepdf_contract_note_t note;
        memset(&note, 0, sizeof(note));
        corepdf_status_t st = corepdf_note_from_json(&note, copy, len);
        assert(st == COREPDF_OK || st == COREPDF_ERR_PARSE || st == COREPDF_ERR_RANGE);
        if (st == COREPDF_OK) {
            corepdf_note_free(&note);
        } else {
            assert(note.document_type == NULL && note.trades == NULL);
        }
    }
    free(copy);
    free(text);
}

int main(void) {
    test_retail_file();
    test_active_and_hft_files_expand();
    test_expand_semantics();
    test_expand_interning();
    test_clone_independence();
    test_push_money();
    test_defaults_and_kinds();
    test_string_escapes();
    test_wrong_types_and_numbers();
    test_load_missing();
    test_mutation_loop();
    return 0;
}
