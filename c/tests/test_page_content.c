#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "content.h"
#include "page.h"
#include "types.h"

static char *dup_cstr(const char *s) {
    size_t n = strlen(s) + 1;
    char *copy = (char *)malloc(n);
    assert(copy != NULL);
    memcpy(copy, s, n);
    return copy;
}

static bool buf_contains(const corepdf_buf_t *buf, const char *needle) {
    size_t nlen = strlen(needle);
    if (buf->len < nlen) return false;
    for (size_t i = 0; i + nlen <= buf->len; i++) {
        if (memcmp(buf->data + i, needle, nlen) == 0) return true;
    }
    return false;
}

static bool buf_equals(const corepdf_buf_t *buf, const char *expect) {
    return buf->len == strlen(expect) &&
           (buf->len == 0 || memcmp(buf->data, expect, buf->len) == 0);
}

static bool content_equals(const corepdf_content_t *c, const char *expect) {
    size_t elen = strlen(expect);
    if (corepdf_content_len(c) != elen) return false;
    if (elen == 0) return true;
    return memcmp(corepdf_content_data(c), expect, elen) == 0;
}

static void set_colorspace_extra(corepdf_page_spec_t *spec, const char *text) {
    free(spec->colorspace_extra);
    spec->colorspace_extra = dup_cstr(text);
}

/* Blood page.blood "page_dict_full" / "page_dict_minimal". */
static void test_page_dict_full(void) {
    corepdf_page_spec_t spec;
    assert(corepdf_page_spec_init(&spec, 595.28, 841.89) == COREPDF_OK);
    spec.fonts = (corepdf_font_res_t *)calloc((size_t)2, sizeof(*spec.fonts));
    assert(spec.fonts != NULL);
    spec.fonts[0].name = dup_cstr("F1");
    spec.fonts[0].obj = 7;
    spec.fonts[1].name = dup_cstr("F2");
    spec.fonts[1].obj = 8;
    spec.n_fonts = (size_t)2;
    spec.images = (corepdf_image_res_t *)calloc((size_t)1, sizeof(*spec.images));
    assert(spec.images != NULL);
    spec.images[0].name = dup_cstr("Im1");
    spec.images[0].obj = 9;
    spec.n_images = (size_t)1;
    spec.annots = (uint64_t *)malloc(sizeof(*spec.annots));
    assert(spec.annots != NULL);
    spec.annots[0] = 11;
    spec.n_annots = (size_t)1;
    spec.struct_parents = 0;
    spec.tabs_s = true;
    set_colorspace_extra(&spec, "/ColorSpace << /DefaultRGB [/ICCBased 3 0 R] >>");

    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_push_page_dict(&buf, &spec, 2, 5) == COREPDF_OK);
    assert(buf_contains(&buf, "/Type /Page"));
    assert(buf_contains(&buf, "/Parent 2 0 R"));
    assert(buf_contains(&buf, "/MediaBox [0 0 595.28 841.89]"));
    assert(buf_contains(&buf, "/Contents 5 0 R"));
    assert(buf_contains(&buf, "/Resources <<"));
    assert(buf_contains(&buf, "/ColorSpace << /DefaultRGB [/ICCBased 3 0 R] >>"));
    assert(buf_contains(&buf, "/Font << /F1 7 0 R /F2 8 0 R >>"));
    assert(buf_contains(&buf, "/XObject << /Im1 9 0 R >>"));
    assert(buf_contains(&buf, "/StructParents 0"));
    assert(buf_contains(&buf, "/Tabs /S"));
    assert(buf_contains(&buf, "/Annots [ 11 0 R ]"));
    assert(buf_equals(&buf,
                      "/Type /Page /Parent 2 0 R /MediaBox [0 0 595.28 841.89] "
                      "/Contents 5 0 R /Resources << "
                      "/ColorSpace << /DefaultRGB [/ICCBased 3 0 R] >> "
                      "/Font << /F1 7 0 R /F2 8 0 R >> "
                      "/XObject << /Im1 9 0 R >> >> "
                      "/StructParents 0 /Tabs /S /Annots [ 11 0 R ]"));
    corepdf_buf_free(&buf);
    corepdf_page_spec_free(&spec);
}

static void test_page_dict_minimal(void) {
    corepdf_page_spec_t spec;
    assert(corepdf_page_spec_init(&spec, 100.0, 200.0) == COREPDF_OK);
    /* colorspace_extra may be NULL (types.h): treated as empty. */
    free(spec.colorspace_extra);
    spec.colorspace_extra = NULL;

    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_push_page_dict(&buf, &spec, 2, 5) == COREPDF_OK);
    assert(buf_equals(&buf,
                      "/Type /Page /Parent 2 0 R /MediaBox [0 0 100 200] "
                      "/Contents 5 0 R /Resources << >>"));
    assert(!buf_contains(&buf, "/Font"));
    assert(!buf_contains(&buf, "/StructParents"));
    assert(!buf_contains(&buf, "/Annots"));
    assert(!buf_contains(&buf, "/Tabs"));
    corepdf_buf_free(&buf);
    corepdf_page_spec_free(&spec);
}

static void test_pages_catalog_info(void) {
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);

    uint64_t kids[2] = {3, 4};
    assert(corepdf_push_pages_dict(&buf, kids, (size_t)2) == COREPDF_OK);
    assert(buf_equals(&buf, "/Type /Pages /Kids [ 3 0 R 4 0 R ] /Count 2"));
    corepdf_buf_reset(&buf);
    assert(corepdf_push_pages_dict(&buf, NULL, (size_t)0) == COREPDF_OK);
    assert(buf_equals(&buf, "/Type /Pages /Kids [ ] /Count 0"));
    corepdf_buf_reset(&buf);

    assert(corepdf_push_catalog_dict(&buf, 2, "") == COREPDF_OK);
    assert(buf_equals(&buf, "/Type /Catalog /Pages 2 0 R"));
    corepdf_buf_reset(&buf);
    assert(corepdf_push_catalog_dict(&buf, 2, "/Info 9 0 R ") == COREPDF_OK);
    assert(buf_equals(&buf, "/Type /Catalog /Pages 2 0 R /Info 9 0 R "));
    corepdf_buf_reset(&buf);

    assert(corepdf_push_info_dict(&buf, "", "") == COREPDF_OK);
    assert(buf_equals(&buf, "/Creator (gocorepdfengine) /Producer (gocorepdfengine)"));
    corepdf_buf_reset(&buf);
    assert(corepdf_push_info_dict(&buf, "My (Title)", "Ann") == COREPDF_OK);
    assert(buf_contains(&buf, "/Title (My \\(Title\\))"));
    assert(buf_contains(&buf, "/Author (Ann)"));
    assert(buf_equals(&buf,
                      "/Title (My \\(Title\\)) /Author (Ann) "
                      "/Creator (gocorepdfengine) /Producer (gocorepdfengine)"));
    corepdf_buf_reset(&buf);
    assert(corepdf_push_info_dict(&buf, "T", "") == COREPDF_OK);
    assert(buf_contains(&buf, "/Title (T)"));
    assert(!buf_contains(&buf, "/Author"));

    corepdf_buf_free(&buf);
}

static void test_page_nulls(void) {
    corepdf_page_spec_t spec;
    assert(corepdf_page_spec_init(&spec, 595.28, 841.89) == COREPDF_OK);
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    uint64_t kids[1] = {3};

    assert(corepdf_push_page_dict(NULL, &spec, 2, 5) == COREPDF_ERR_INVALID);
    assert(corepdf_push_page_dict(&buf, NULL, 2, 5) == COREPDF_ERR_INVALID);
    assert(corepdf_push_pages_dict(NULL, kids, (size_t)1) == COREPDF_ERR_INVALID);
    assert(corepdf_push_pages_dict(&buf, NULL, (size_t)1) == COREPDF_ERR_INVALID);
    assert(corepdf_push_catalog_dict(NULL, 2, "") == COREPDF_ERR_INVALID);
    assert(corepdf_push_catalog_dict(&buf, 2, NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_push_info_dict(NULL, "t", "a") == COREPDF_ERR_INVALID);
    assert(corepdf_push_info_dict(&buf, NULL, "a") == COREPDF_ERR_INVALID);
    assert(corepdf_push_info_dict(&buf, "t", NULL) == COREPDF_ERR_INVALID);
    assert(buf.len == 0);
    corepdf_buf_free(&buf);
    corepdf_page_spec_free(&spec);

    /* NULL font name / NULL annots with a nonzero count: invalid, buf intact. */
    corepdf_page_spec_t bad;
    assert(corepdf_page_spec_init(&bad, 100.0, 200.0) == COREPDF_OK);
    bad.fonts = (corepdf_font_res_t *)calloc((size_t)1, sizeof(*bad.fonts));
    assert(bad.fonts != NULL);
    bad.fonts[0].name = NULL;
    bad.fonts[0].obj = 7;
    bad.n_fonts = (size_t)1;
    corepdf_buf_t b2;
    corepdf_buf_init(&b2);
    assert(corepdf_push_page_dict(&b2, &bad, 2, 5) == COREPDF_ERR_INVALID);
    assert(b2.len == 0);
    corepdf_buf_free(&b2);
    corepdf_page_spec_free(&bad);

    assert(corepdf_page_spec_init(&bad, 100.0, 200.0) == COREPDF_OK);
    bad.annots = NULL;
    bad.n_annots = (size_t)1;
    corepdf_buf_init(&b2);
    assert(corepdf_push_page_dict(&b2, &bad, 2, 5) == COREPDF_ERR_INVALID);
    assert(b2.len == 0);
    corepdf_buf_free(&b2);
    corepdf_page_spec_free(&bad);
}

/* Blood content.blood tests, byte for byte. */
static void test_content_text_ops(void) {
    corepdf_content_t c;
    assert(corepdf_content_init(&c) == COREPDF_OK);
    assert(corepdf_c_bt(&c) == COREPDF_OK);
    assert(corepdf_c_tf(&c, "F1", 12.0) == COREPDF_OK);
    assert(corepdf_c_td(&c, 72.0, 700.0) == COREPDF_OK);
    assert(corepdf_c_tj(&c, "Hi (x)") == COREPDF_OK);
    assert(corepdf_c_et(&c) == COREPDF_OK);
    assert(content_equals(&c, "BT\n/F1 12 Tf\n72 700 Td\n(Hi \\(x\\)) Tj\nET\n"));
    assert(corepdf_content_len(&c) == strlen("BT\n/F1 12 Tf\n72 700 Td\n(Hi \\(x\\)) Tj\nET\n"));
    assert(corepdf_content_data(&c) != NULL);
    corepdf_content_free(&c);

    /* Empty text is passed through, Blood-style. */
    assert(corepdf_content_init(&c) == COREPDF_OK);
    assert(corepdf_c_tj(&c, "") == COREPDF_OK);
    assert(corepdf_c_tj_cid(&c, "") == COREPDF_OK);
    assert(content_equals(&c, "() Tj\n<> Tj\n"));
    corepdf_content_free(&c);
}

static void test_content_tj_cid(void) {
    corepdf_content_t c;
    assert(corepdf_content_init(&c) == COREPDF_OK);
    assert(corepdf_c_bdc(&c, "P", 0) == COREPDF_OK);
    assert(corepdf_c_tj_cid(&c, "A") == COREPDF_OK);
    assert(corepdf_c_emc(&c) == COREPDF_OK);
    assert(content_equals(&c, "/P <</MCID 0>> BDC\n<0041> Tj\nEMC\n"));
    corepdf_content_free(&c);

    /* U+00E9 (e-acute) as UTF-8 0xC3 0xA9 -> 00E9. */
    assert(corepdf_content_init(&c) == COREPDF_OK);
    assert(corepdf_c_tj_cid(&c, "A\xC3\xA9") == COREPDF_OK);
    assert(content_equals(&c, "<004100E9> Tj\n"));
    corepdf_content_free(&c);

    /* 3-byte and 4-byte sequences, and boundary codepoints. */
    assert(corepdf_content_init(&c) == COREPDF_OK);
    assert(corepdf_c_tj_cid(&c, "\xE2\x82\xAC") == COREPDF_OK);       /* U+20AC */
    assert(corepdf_c_tj_cid(&c, "\xF0\x9F\x98\x80") == COREPDF_OK);   /* U+1F600 */
    assert(corepdf_c_tj_cid(&c, "\xEF\xBF\xBF") == COREPDF_OK);       /* U+FFFF */
    assert(corepdf_c_tj_cid(&c, "\xF4\x8F\xBF\xBF") == COREPDF_OK);   /* U+10FFFF */
    assert(content_equals(&c, "<20AC> Tj\n<1F600> Tj\n<FFFF> Tj\n<10FFFF> Tj\n"));
    corepdf_content_free(&c);
}

static void test_content_path_ops(void) {
    corepdf_content_t c;
    assert(corepdf_content_init(&c) == COREPDF_OK);
    assert(corepdf_c_q(&c) == COREPDF_OK);
    assert(corepdf_c_rg(&c, 1.0, 0.0, 0.5) == COREPDF_OK);
    assert(corepdf_c_RG(&c, 0.0, 0.0, 0.0) == COREPDF_OK);
    assert(corepdf_c_w(&c, 0.5) == COREPDF_OK);
    assert(corepdf_c_re(&c, 36.0, 700.0, 100.0, 20.0) == COREPDF_OK);
    assert(corepdf_c_f(&c) == COREPDF_OK);
    assert(corepdf_c_m(&c, 36.0, 700.0) == COREPDF_OK);
    assert(corepdf_c_l(&c, 136.0, 700.0) == COREPDF_OK);
    assert(corepdf_c_h(&c) == COREPDF_OK);
    assert(corepdf_c_s(&c) == COREPDF_OK);
    assert(corepdf_c_g(&c, 0.85) == COREPDF_OK);
    assert(corepdf_c_cm(&c, 1.0, 0.0, 0.0, 1.0, 10.0, 20.0) == COREPDF_OK);
    assert(corepdf_c_do(&c, "Im1") == COREPDF_OK);
    assert(corepdf_c_bmc(&c, "Artifact") == COREPDF_OK);
    assert(corepdf_c_Q(&c) == COREPDF_OK);
    assert(content_equals(&c,
                          "q\n1 0 0.5 rg\n0 0 0 RG\n0.5 w\n"
                          "36 700 100 20 re\nf\n36 700 m\n136 700 l\nh\ns\n"
                          "0.85 g\n1 0 0 1 10 20 cm\n/Im1 Do\n/Artifact BMC\nQ\n"));
    corepdf_content_free(&c);
}

static void test_content_tm_tl_artifact(void) {
    corepdf_content_t c;
    assert(corepdf_content_init(&c) == COREPDF_OK);
    assert(corepdf_c_tm(&c, 1.0, 0.0, 0.0, 1.0, 72.0, 691.89) == COREPDF_OK);
    assert(corepdf_c_tl(&c, 14.0) == COREPDF_OK);
    assert(corepdf_c_artifact_top(&c) == COREPDF_OK);
    assert(corepdf_c_S(&c) == COREPDF_OK);
    assert(content_equals(&c,
                          "1 0 0 1 72 691.89 Tm\n14 TL\n"
                          "/Artifact << /Attached [/Top] /Type /Pagination >> BDC\n"
                          "S\n"));
    corepdf_content_free(&c);
}

static void test_content_nulls(void) {
    assert(corepdf_content_init(NULL) == COREPDF_ERR_INVALID);
    corepdf_content_free(NULL);
    assert(corepdf_content_data(NULL) == NULL);
    assert(corepdf_content_len(NULL) == (size_t)0);

    assert(corepdf_c_bt(NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_c_et(NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_c_tf(NULL, "F1", 12.0) == COREPDF_ERR_INVALID);
    assert(corepdf_c_td(NULL, 1.0, 2.0) == COREPDF_ERR_INVALID);
    assert(corepdf_c_tj(NULL, "x") == COREPDF_ERR_INVALID);
    assert(corepdf_c_tj_cid(NULL, "x") == COREPDF_ERR_INVALID);
    assert(corepdf_c_tm(NULL, 1.0, 0.0, 0.0, 1.0, 0.0, 0.0) == COREPDF_ERR_INVALID);
    assert(corepdf_c_tl(NULL, 14.0) == COREPDF_ERR_INVALID);
    assert(corepdf_c_re(NULL, 0.0, 0.0, 1.0, 1.0) == COREPDF_ERR_INVALID);
    assert(corepdf_c_m(NULL, 0.0, 0.0) == COREPDF_ERR_INVALID);
    assert(corepdf_c_l(NULL, 0.0, 0.0) == COREPDF_ERR_INVALID);
    assert(corepdf_c_h(NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_c_s(NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_c_S(NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_c_f(NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_c_w(NULL, 1.0) == COREPDF_ERR_INVALID);
    assert(corepdf_c_rg(NULL, 0.0, 0.0, 0.0) == COREPDF_ERR_INVALID);
    assert(corepdf_c_RG(NULL, 0.0, 0.0, 0.0) == COREPDF_ERR_INVALID);
    assert(corepdf_c_g(NULL, 0.0) == COREPDF_ERR_INVALID);
    assert(corepdf_c_q(NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_c_Q(NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_c_cm(NULL, 1.0, 0.0, 0.0, 1.0, 0.0, 0.0) == COREPDF_ERR_INVALID);
    assert(corepdf_c_do(NULL, "Im1") == COREPDF_ERR_INVALID);
    assert(corepdf_c_bdc(NULL, "P", 0) == COREPDF_ERR_INVALID);
    assert(corepdf_c_bmc(NULL, "P") == COREPDF_ERR_INVALID);
    assert(corepdf_c_emc(NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_c_artifact_top(NULL) == COREPDF_ERR_INVALID);

    corepdf_content_t c;
    assert(corepdf_content_init(&c) == COREPDF_OK);
    assert(corepdf_c_tf(&c, NULL, 12.0) == COREPDF_ERR_INVALID);
    assert(corepdf_c_tj(&c, NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_c_tj_cid(&c, NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_c_do(&c, NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_c_bdc(&c, NULL, 0) == COREPDF_ERR_INVALID);
    assert(corepdf_c_bmc(&c, NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_content_len(&c) == (size_t)0);

    /* Non-finite numbers are rejected by fmt_num semantics, buffer intact. */
    assert(corepdf_c_tf(&c, "F1", NAN) == COREPDF_ERR_RANGE);
    assert(corepdf_c_td(&c, 0.0, INFINITY) == COREPDF_ERR_RANGE);
    assert(corepdf_c_tm(&c, 1.0, 0.0, 0.0, 1.0, NAN, 0.0) == COREPDF_ERR_RANGE);
    assert(corepdf_content_len(&c) == (size_t)0);
    corepdf_content_free(&c);
}

static void test_content_invalid_utf8(void) {
    static const char *const bad[] = {
        "\x80",              /* lone continuation */
        "\xBF",              /* lone continuation */
        "\xC3",              /* truncated 2-byte */
        "\xC2",              /* truncated 2-byte */
        "\xC0\x80",          /* overlong NUL */
        "\xC1\xBF",          /* overlong */
        "\xE2\x82",          /* truncated 3-byte */
        "\xE0\x80\x80",      /* overlong 3-byte */
        "\xED\xA0\x80",      /* surrogate U+D800 */
        "\xED\xBF\xBF",      /* surrogate U+DFFF */
        "\xF0\x80\x80\x80",  /* overlong 4-byte */
        "\xF4\x90\x80\x80",  /* U+110000, out of range */
        "\xF5\x80\x80\x80",  /* invalid lead byte */
        "\xFF",              /* invalid lead byte */
        "A\x80",             /* valid prefix, then bad byte */
        "A\xE2\x82",         /* valid prefix, then truncated */
    };
    size_t n_bad = sizeof(bad) / sizeof(bad[0]);
    for (size_t i = 0; i < n_bad; i++) {
        corepdf_content_t c;
        assert(corepdf_content_init(&c) == COREPDF_OK);
        assert(corepdf_c_bt(&c) == COREPDF_OK);
        size_t before = corepdf_content_len(&c);
        assert(corepdf_c_tj_cid(&c, bad[i]) == COREPDF_ERR_PARSE);
        assert(corepdf_content_len(&c) == before);
        assert(content_equals(&c, "BT\n"));
        corepdf_content_free(&c);
    }
}

/* Repeated init/free cycles; ASan leak detection at exit is the check. */
static void test_repeated_cycles(void) {
    for (int iter = 0; iter < 200; iter++) {
        corepdf_content_t c;
        assert(corepdf_content_init(&c) == COREPDF_OK);
        assert(corepdf_c_bt(&c) == COREPDF_OK);
        assert(corepdf_c_tf(&c, "F1", 12.0) == COREPDF_OK);
        assert(corepdf_c_td(&c, 72.0, 700.0) == COREPDF_OK);
        assert(corepdf_c_tj_cid(&c, "Hi") == COREPDF_OK);
        assert(corepdf_c_et(&c) == COREPDF_OK);
        assert(corepdf_content_len(&c) > (size_t)0);
        corepdf_content_free(&c);
    }
    for (int iter = 0; iter < 100; iter++) {
        corepdf_page_spec_t spec;
        assert(corepdf_page_spec_init(&spec, 595.28, 841.89) == COREPDF_OK);
        spec.struct_parents = (int64_t)(iter % 3) - (int64_t)1;
        spec.tabs_s = (iter % 2) == 0;
        set_colorspace_extra(&spec, "/ColorSpace << /DefaultRGB [/ICCBased 3 0 R] >>");
        corepdf_buf_t buf;
        corepdf_buf_init(&buf);
        assert(corepdf_push_page_dict(&buf, &spec, 2, 5) == COREPDF_OK);
        assert(buf_contains(&buf, "/MediaBox [0 0 595.28 841.89]"));
        assert(buf_contains(&buf, "/Contents 5 0 R"));
        assert(buf_contains(&buf, "/Resources << /ColorSpace"));
        corepdf_buf_free(&buf);
        corepdf_page_spec_free(&spec);
    }
}

int main(void) {
    test_page_dict_full();
    test_page_dict_minimal();
    test_pages_catalog_info();
    test_page_nulls();
    test_content_text_ops();
    test_content_tj_cid();
    test_content_path_ops();
    test_content_tm_tl_artifact();
    test_content_nulls();
    test_content_invalid_utf8();
    test_repeated_cycles();
    return 0;
}
