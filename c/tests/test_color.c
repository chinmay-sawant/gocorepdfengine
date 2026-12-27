#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "buf.h"
#include "color.h"
#include "doc.h"
#include "pdfa.h"
#include "status.h"
#include "types.h"

static uint32_t be32_at(const unsigned char *data, size_t at) {
    return ((uint32_t)data[at] << 24) | ((uint32_t)data[at + 1] << 16) |
           ((uint32_t)data[at + 2] << 8) | (uint32_t)data[at + 3];
}

static bool buf_equals(const corepdf_buf_t *buf, const char *expect) {
    size_t n = strlen(expect);
    return buf->len == n && (n == 0 || memcmp(buf->data, expect, n) == 0);
}

static bool buf_contains(const corepdf_buf_t *buf, const char *needle) {
    size_t nlen = strlen(needle);
    if (buf->len < nlen) return false;
    for (size_t i = 0; i + nlen <= buf->len; i++) {
        if (memcmp(buf->data + i, needle, nlen) == 0) return true;
    }
    return false;
}

static void test_rgb_black_white(void) {
    corepdf_rgb_t black = corepdf_rgb_black();
    assert(black.r == 0.0 && black.g == 0.0 && black.b == 0.0);
    corepdf_rgb_t white = corepdf_rgb_white();
    assert(white.r == 1.0 && white.g == 1.0 && white.b == 1.0);
}

static void test_parse_hex_valid(void) {
    corepdf_rgb_t c;
    assert(corepdf_parse_hex(&c, "#21618C") == COREPDF_OK);
    assert(c.r == 33.0 / 255.0);
    assert(c.g == 97.0 / 255.0);
    assert(c.b == 140.0 / 255.0);

    /* Bare (no '#') six-digit form, as in Blood. */
    corepdf_rgb_t bare;
    assert(corepdf_parse_hex(&bare, "21618C") == COREPDF_OK);
    assert(bare.r == c.r && bare.g == c.g && bare.b == c.b);

    /* Three-digit form expands each nibble (Blood r*16+r). */
    corepdf_rgb_t short_form;
    assert(corepdf_parse_hex(&short_form, "#abc") == COREPDF_OK);
    assert(short_form.r == 170.0 / 255.0);
    assert(short_form.g == 187.0 / 255.0);
    assert(short_form.b == 204.0 / 255.0);

    corepdf_rgb_t bare_short;
    assert(corepdf_parse_hex(&bare_short, "AbC") == COREPDF_OK);
    assert(bare_short.r == short_form.r && bare_short.g == short_form.g &&
           bare_short.b == short_form.b);

    /* Surrounding whitespace is trimmed (Blood trim / Go TrimSpace). */
    corepdf_rgb_t padded;
    assert(corepdf_parse_hex(&padded, "  #21618C\n") == COREPDF_OK);
    assert(padded.r == c.r && padded.g == c.g && padded.b == c.b);

    /* Lowercase six-digit. */
    corepdf_rgb_t lower;
    assert(corepdf_parse_hex(&lower, "#ffffff") == COREPDF_OK);
    assert(lower.r == 1.0 && lower.g == 1.0 && lower.b == 1.0);
}

static void test_parse_hex_invalid(void) {
    const char *bad[] = {"", "#12", "#GGGGGG", "nope", "#12345", "#1234567", "#", "   ", "#12G456"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        corepdf_rgb_t c = {0.25, 0.5, 0.75};
        assert(corepdf_parse_hex(&c, bad[i]) == COREPDF_ERR_PARSE);
        /* Out-param untouched on error. */
        assert(c.r == 0.25 && c.g == 0.5 && c.b == 0.75);
    }
    corepdf_rgb_t c = {0.25, 0.5, 0.75};
    assert(corepdf_parse_hex(&c, NULL) == COREPDF_ERR_INVALID);
    assert(c.r == 0.25 && c.g == 0.5 && c.b == 0.75);
    assert(corepdf_parse_hex(NULL, "#21618C") == COREPDF_ERR_INVALID);
    assert(corepdf_parse_hex(NULL, NULL) == COREPDF_ERR_INVALID);
}

static void test_must_hex(void) {
    corepdf_rgb_t c = corepdf_must_hex("#21618C");
    assert(c.r == 33.0 / 255.0 && c.g == 97.0 / 255.0 && c.b == 140.0 / 255.0);
    const char *bad[] = {"nope", "", "#12", "#GGGGGG"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        corepdf_rgb_t fallback = corepdf_must_hex(bad[i]);
        assert(fallback.r == 0.0 && fallback.g == 0.0 && fallback.b == 0.0);
    }
    corepdf_rgb_t fallback = corepdf_must_hex(NULL);
    assert(fallback.r == 0.0 && fallback.g == 0.0 && fallback.b == 0.0);
}

static void test_srgb_profile(void) {
    assert(corepdf_srgb_profile(NULL) == COREPDF_ERR_INVALID);
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_srgb_profile(&buf) == COREPDF_OK);
    assert(buf.len == (size_t)436);
    assert(be32_at(buf.data, 0) == 436u);
    assert(buf.data[4] == 'a');
    assert(memcmp(buf.data + 12, "mntr", 4) == 0);
    assert(memcmp(buf.data + 16, "RGB ", 4) == 0);
    assert(memcmp(buf.data + 20, "XYZ ", 4) == 0);
    assert(memcmp(buf.data + 36, "acsp", 4) == 0);
    assert(be32_at(buf.data, 128) == 9u);
    assert(memcmp(buf.data + 132, "desc", 4) == 0);
    assert(be32_at(buf.data, 136) == 240u);
    assert(be32_at(buf.data, 140) == 36u);
    assert(be32_at(buf.data, 148) == 276u);
    assert(be32_at(buf.data, 208) == 388u);
    assert(be32_at(buf.data, 212) == 14u);
    assert(be32_at(buf.data, 68) == 63189u);
    assert(be32_at(buf.data, 72) == 65536u);
    assert(be32_at(buf.data, 76) == 54060u);
    corepdf_buf_free(&buf);

    /* Appends to a non-empty buffer. */
    corepdf_buf_init(&buf);
    assert(corepdf_buf_push_str(&buf, "X") == COREPDF_OK);
    assert(corepdf_srgb_profile(&buf) == COREPDF_OK);
    assert(buf.len == (size_t)437);
    assert(buf.data[0] == 'X');
    assert(memcmp(buf.data + 1 + 36, "acsp", 4) == 0);
    corepdf_buf_free(&buf);
}

static void test_gray_profile(void) {
    assert(corepdf_gray_profile(NULL) == COREPDF_ERR_INVALID);
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_gray_profile(&buf) == COREPDF_OK);
    assert(buf.len == (size_t)284);
    assert(be32_at(buf.data, 0) == 284u);
    assert(buf.data[16] == 'G' && buf.data[17] == 'R');
    assert(memcmp(buf.data + 16, "GRAY", 4) == 0);
    assert(memcmp(buf.data + 36, "acsp", 4) == 0);
    assert(be32_at(buf.data, 128) == 4u);
    assert(be32_at(buf.data, 136) == 180u);
    assert(be32_at(buf.data, 140) == 35u);
    assert(buf.data[168] == 'k');
    assert(be32_at(buf.data, 172) == 268u);
    assert(be32_at(buf.data, 176) == 14u);
    corepdf_buf_free(&buf);
}

static void test_profile_cycles(void) {
    /* Repeated generation: fresh buffers and reset/reuse, leak-clean. */
    for (int iter = 0; iter < 100; iter++) {
        corepdf_buf_t srgb;
        corepdf_buf_init(&srgb);
        assert(corepdf_srgb_profile(&srgb) == COREPDF_OK);
        assert(srgb.len == (size_t)436);
        corepdf_buf_reset(&srgb);
        assert(corepdf_gray_profile(&srgb) == COREPDF_OK);
        assert(srgb.len == (size_t)284);
        corepdf_buf_free(&srgb);
    }
}

static void test_profile_cache_determinism(void) {
    /* Cached profiles are copied out: scribbling the caller's buffer
     * must not affect the next call, and repeats are byte-identical. */
    unsigned char expect_srgb[436];
    unsigned char expect_gray[284];
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_srgb_profile(&buf) == COREPDF_OK);
    assert(buf.len == (size_t)436);
    memcpy(expect_srgb, buf.data, buf.len);
    memset(buf.data, 0xAA, buf.len);
    corepdf_buf_reset(&buf);
    assert(corepdf_srgb_profile(&buf) == COREPDF_OK);
    assert(buf.len == (size_t)436);
    assert(memcmp(buf.data, expect_srgb, buf.len) == 0);

    corepdf_buf_reset(&buf);
    assert(corepdf_gray_profile(&buf) == COREPDF_OK);
    assert(buf.len == (size_t)284);
    memcpy(expect_gray, buf.data, buf.len);
    memset(buf.data, 0x55, buf.len);
    corepdf_buf_reset(&buf);
    assert(corepdf_gray_profile(&buf) == COREPDF_OK);
    assert(buf.len == (size_t)284);
    assert(memcmp(buf.data, expect_gray, buf.len) == 0);
    corepdf_buf_free(&buf);
}

static void test_pdfa_strings(void) {
    assert(corepdf_push_output_intents_entry(NULL, 1) == COREPDF_ERR_INVALID);
    assert(corepdf_push_page_colorspace_extra(NULL, 3, 4) == COREPDF_ERR_INVALID);

    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_push_output_intents_entry(&buf, 1) == COREPDF_OK);
    assert(buf_equals(&buf, "/OutputIntents [1 0 R] "));
    corepdf_buf_reset(&buf);
    assert(corepdf_push_page_colorspace_extra(&buf, 3, 4) == COREPDF_OK);
    assert(buf_equals(&buf,
                      "/ColorSpace << /DefaultRGB [/ICCBased 3 0 R] "
                      "/DefaultGray [/ICCBased 4 0 R] >>"));
    corepdf_buf_free(&buf);
}

static void test_add_objs_in_doc(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDFA4);
    uint64_t catalog = 0, pages = 0;
    assert(corepdf_doc_alloc_id(&doc, &catalog) == COREPDF_OK);
    assert(corepdf_doc_alloc_id(&doc, &pages) == COREPDF_OK);
    doc.catalog_id = catalog;
    doc.pages_id = pages;

    uint64_t srgb_id = 0, gray_id = 0, oi_id = 0;
    assert(corepdf_add_srgb_obj(NULL, &srgb_id) == COREPDF_ERR_INVALID);
    assert(corepdf_add_srgb_obj(&doc, NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_add_gray_obj(NULL, &gray_id) == COREPDF_ERR_INVALID);
    assert(corepdf_add_gray_obj(&doc, NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_add_output_intent_obj(NULL, 3, &oi_id) == COREPDF_ERR_INVALID);
    assert(corepdf_add_output_intent_obj(&doc, 3, NULL) == COREPDF_ERR_INVALID);
    assert(doc.n_objects == 0);

    assert(corepdf_add_srgb_obj(&doc, &srgb_id) == COREPDF_OK);
    assert(srgb_id == 3);
    assert(corepdf_add_gray_obj(&doc, &gray_id) == COREPDF_OK);
    assert(gray_id == 4);
    assert(corepdf_add_output_intent_obj(&doc, srgb_id, &oi_id) == COREPDF_OK);
    assert(oi_id == 5);
    assert(doc.n_objects == 3);

    /* Objects are kept sorted by id: srgb, gray, output intent. */
    const corepdf_obj_t *srgb = &doc.objects[0];
    assert(srgb->id == srgb_id && srgb->is_stream && srgb->compress);
    assert(srgb->stream_len == (size_t)436);
    assert(strstr(srgb->dict, "/N 3") != NULL);
    assert(strstr(srgb->dict, "/Alternate /DeviceRGB") != NULL);
    assert(memcmp(srgb->stream + 36, "acsp", 4) == 0);
    assert(be32_at(srgb->stream, 0) == 436u);

    const corepdf_obj_t *gray = &doc.objects[1];
    assert(gray->id == gray_id && gray->is_stream && gray->compress);
    assert(gray->stream_len == (size_t)284);
    assert(strstr(gray->dict, "/N 1") != NULL);
    assert(strstr(gray->dict, "/Alternate /DeviceGray") != NULL);
    assert(memcmp(gray->stream + 36, "acsp", 4) == 0);
    assert(be32_at(gray->stream, 0) == 284u);

    const corepdf_obj_t *intent = &doc.objects[2];
    assert(intent->id == oi_id && !intent->is_stream);
    assert(strstr(intent->dict, "/Type /OutputIntent") != NULL);
    assert(strstr(intent->dict, "/S /GTS_PDFA1") != NULL);
    assert(strstr(intent->dict, "/OutputConditionIdentifier (sRGB IEC61966-2.1)") != NULL);
    assert(strstr(intent->dict, "/RegistryName (http://www.color.org)") != NULL);
    assert(strstr(intent->dict, "/Info (sRGB IEC61966-2.1)") != NULL);
    assert(strstr(intent->dict, "/DestOutputProfile 3 0 R") != NULL);

    /* Assembled PDF carries the dicts (streams are FlateDecode-compressed). */
    assert(corepdf_doc_add_obj_at(&doc, catalog, "/Type /Catalog /Pages 2 0 R /OutputIntents [5 0 R]") == COREPDF_OK);
    assert(corepdf_doc_add_obj_at(&doc, pages, "/Type /Pages /Kids [] /Count 0") == COREPDF_OK);
    corepdf_buf_t pdf;
    corepdf_buf_init(&pdf);
    assert(corepdf_doc_build_pdf(&doc, &pdf) == COREPDF_OK);
    assert(buf_contains(&pdf, "%PDF-2.0\n"));
    assert(buf_contains(&pdf, "/OutputIntents [5 0 R]"));
    assert(buf_contains(&pdf, "/DestOutputProfile 3 0 R"));
    assert(buf_contains(&pdf, "/N 3 /Alternate /DeviceRGB"));
    assert(buf_contains(&pdf, "/N 1 /Alternate /DeviceGray"));
    assert(buf_contains(&pdf, "/Filter /FlateDecode"));
    corepdf_buf_free(&pdf);
    corepdf_doc_free(&doc);
}

static void test_blood_style_ids(void) {
    /* Blood tests: fresh doc ids start at 1. */
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    uint64_t sid = 0, gid = 0, oi = 0;
    assert(corepdf_add_srgb_obj(&doc, &sid) == COREPDF_OK && sid == 1);
    assert(corepdf_add_gray_obj(&doc, &gid) == COREPDF_OK && gid == 2);
    assert(corepdf_add_output_intent_obj(&doc, 9, &oi) == COREPDF_OK && oi == 3);
    assert(strstr(doc.objects[2].dict, "/DestOutputProfile 9 0 R") != NULL);
    corepdf_doc_free(&doc);
}

static void test_doc_alloc_free_cycles(void) {
    for (int iter = 0; iter < 20; iter++) {
        test_blood_style_ids();
    }
}

int main(void) {
    test_rgb_black_white();
    test_parse_hex_valid();
    test_parse_hex_invalid();
    test_must_hex();
    test_srgb_profile();
    test_gray_profile();
    test_profile_cycles();
    test_profile_cache_determinism();
    test_pdfa_strings();
    test_add_objs_in_doc();
    test_doc_alloc_free_cycles();
    return 0;
}
