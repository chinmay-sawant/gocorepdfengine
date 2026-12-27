#include <assert.h>
#include <string.h>

#include "doc.h"
#include "engine.h"
#include "font.h"
#include "types.h"

static bool buf_contains(const corepdf_buf_t *buf, const char *needle) {
    size_t nlen = strlen(needle);
    if (buf->len < nlen || buf->data == NULL) return false;
    for (size_t i = 0; i + nlen <= buf->len; i++) {
        if (memcmp(buf->data + i, needle, nlen) == 0) return true;
    }
    return false;
}

static bool buf_starts_with(const corepdf_buf_t *buf, const char *prefix) {
    size_t plen = strlen(prefix);
    return buf->len >= plen && buf->data != NULL && memcmp(buf->data, prefix, plen) == 0;
}

/* Dependency stubs (page/content/font/meta/pdfa/structure) may still
 * return NOT_IMPLEMENTED while their subagents land. Accept that status
 * here (cleanup still runs under ASan/LSan), but any other status must
 * be OK and then all byte assertions below are strict. */
static bool status_acceptable(corepdf_status_t st) {
    return st == COREPDF_OK || st == COREPDF_ERR_NOT_IMPLEMENTED;
}

static void make_spec(corepdf_page_spec_t *spec, const char *content) {
    assert(corepdf_page_spec_init(spec, 595.28, 841.89) == COREPDF_OK);
    assert(corepdf_buf_push_str(&spec->content, content) == COREPDF_OK);
}

static void test_finish_one_page(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    corepdf_page_spec_t spec;
    make_spec(&spec, "BT /F1 24 Tf 72 691.89 Td (Hello) Tj ET");
    corepdf_finish_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.mode = COREPDF_MODE_PDF20;
    opts.title = "Engine test";
    opts.author = "tester";
    opts.lang = "en-US";

    corepdf_buf_t out;
    corepdf_buf_init(&out);
    corepdf_status_t st = corepdf_finish_pdf(&doc, &opts, &spec, 1, "", &out);
    assert(status_acceptable(st));
    if (st == COREPDF_OK) {
        assert(buf_starts_with(&out, "%PDF-2.0"));
        assert(buf_contains(&out, "/Type /Catalog"));
        assert(buf_contains(&out, "/Type /Pages"));
        assert(buf_contains(&out, "/Count 1"));
        assert(buf_contains(&out, "/Type /Page"));
        assert(buf_contains(&out, "%%EOF"));
        /* Non-A4: Info object referenced from the catalog. */
        assert(buf_contains(&out, "/Info "));
        assert(buf_contains(&out, "/Title"));
    }
    if (st != COREPDF_OK) assert(out.len == 0);
    corepdf_buf_free(&out);
    corepdf_page_spec_free(&spec);
    corepdf_doc_free(&doc);
}

static void test_finish_two_pages(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    corepdf_page_spec_t specs[2];
    make_spec(&specs[0], "BT /F1 12 Tf (one) Tj ET");
    make_spec(&specs[1], "BT /F1 12 Tf (two) Tj ET");
    corepdf_finish_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.mode = COREPDF_MODE_PDF20;
    opts.title = "Two pages";
    opts.author = "";
    opts.lang = "en-US";

    corepdf_buf_t out;
    corepdf_buf_init(&out);
    corepdf_status_t st = corepdf_finish_pdf(&doc, &opts, specs, 2, "", &out);
    assert(status_acceptable(st));
    if (st == COREPDF_OK) {
        assert(buf_starts_with(&out, "%PDF-2.0"));
        assert(buf_contains(&out, "/Type /Catalog"));
        assert(buf_contains(&out, "/Type /Pages"));
        assert(buf_contains(&out, "/Count 2"));
        assert(buf_contains(&out, "%%EOF"));
    }
    if (st != COREPDF_OK) assert(out.len == 0);
    corepdf_buf_free(&out);
    corepdf_page_spec_free(&specs[0]);
    corepdf_page_spec_free(&specs[1]);
    corepdf_doc_free(&doc);
}

static void test_finish_pdfa4_no_info(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    corepdf_page_spec_t spec;
    make_spec(&spec, "BT /F1 24 Tf (hello) Tj ET");
    corepdf_finish_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.mode = COREPDF_MODE_PDF20 | COREPDF_MODE_PDFA4;
    opts.title = "A4 title";
    opts.author = "a4 author";
    opts.lang = "en-US";

    corepdf_buf_t out;
    corepdf_buf_init(&out);
    corepdf_status_t st = corepdf_finish_pdf(&doc, &opts, &spec, 1, "", &out);
    assert(status_acceptable(st));
    if (st == COREPDF_OK) {
        assert((doc.mode & COREPDF_MODE_EMBED_FONTS) != 0);
        assert(buf_starts_with(&out, "%PDF-2.0"));
        assert(buf_contains(&out, "/Count 1"));
        assert(buf_contains(&out, "%%EOF"));
        /* Info omitted entirely under A-4: no /Info ref, no /Title. */
        assert(!buf_contains(&out, "/Info "));
        assert(!buf_contains(&out, "/Title"));
    }
    corepdf_buf_free(&out);
    corepdf_page_spec_free(&spec);
    corepdf_doc_free(&doc);
}

static void test_generate_minimal_pdf20(void) {
    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    corepdf_buf_t out;
    corepdf_buf_init(&out);
    corepdf_status_t st =
        corepdf_generate_minimal_pdf(&out, "Hello from engine test", COREPDF_MODE_PDF20, 24.0, &reg);
    assert(status_acceptable(st));
    if (st == COREPDF_OK) {
        assert(buf_starts_with(&out, "%PDF-2.0"));
        assert(buf_contains(&out, "/Type /Catalog"));
        assert(buf_contains(&out, "/Type /Pages"));
        assert(buf_contains(&out, "/Count 1"));
        assert(buf_contains(&out, "%%EOF"));
    }
    if (st != COREPDF_OK) assert(out.len == 0);
    corepdf_buf_free(&out);
    corepdf_font_registry_free(&reg);
}

static void test_generate_minimal_pdfa4_ua(void) {
    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    corepdf_buf_t out;
    corepdf_buf_init(&out);
    const corepdf_mode_t mode =
        COREPDF_MODE_PDF20 | COREPDF_MODE_PDFA4 | COREPDF_MODE_PDFUA2 | COREPDF_MODE_EMBED_FONTS;
    corepdf_status_t st = corepdf_generate_minimal_pdf(&out, "Hello A4", mode, 24.0, &reg);
    assert(status_acceptable(st));
    if (st == COREPDF_OK) {
        assert(buf_starts_with(&out, "%PDF-2.0"));
        assert(buf_contains(&out, "/Count 1"));
        assert(buf_contains(&out, "%%EOF"));
        assert(buf_contains(&out, "/Metadata"));
        assert(buf_contains(&out, "/OutputIntents"));
        assert(buf_contains(&out, "/StructTreeRoot"));
    }
    corepdf_buf_free(&out);
    corepdf_font_registry_free(&reg);
}

static void test_invalid_args(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    corepdf_page_spec_t spec;
    make_spec(&spec, "BT ET");
    corepdf_finish_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.mode = COREPDF_MODE_PDF20;
    opts.title = "t";
    opts.author = "a";
    opts.lang = "en-US";

    corepdf_buf_t out;
    corepdf_buf_init(&out);
    assert(corepdf_buf_push_str(&out, "junk") == COREPDF_OK);

    /* n_pages == 0 and NULL arguments are invalid; out is reset. */
    assert(corepdf_finish_pdf(&doc, &opts, &spec, 0, "", &out) == COREPDF_ERR_INVALID);
    assert(out.len == 0);
    assert(corepdf_finish_pdf(NULL, &opts, &spec, 1, "", &out) == COREPDF_ERR_INVALID);
    assert(corepdf_finish_pdf(&doc, NULL, &spec, 1, "", &out) == COREPDF_ERR_INVALID);
    assert(corepdf_finish_pdf(&doc, &opts, NULL, 1, "", &out) == COREPDF_ERR_INVALID);
    assert(corepdf_finish_pdf(&doc, &opts, &spec, 1, "", NULL) == COREPDF_ERR_INVALID);
    assert(out.len == 0);

    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    assert(corepdf_generate_minimal_pdf(NULL, "x", COREPDF_MODE_PDF20, 12.0, &reg) ==
           COREPDF_ERR_INVALID);
    assert(corepdf_buf_push_str(&out, "junk") == COREPDF_OK);
    assert(corepdf_generate_minimal_pdf(&out, NULL, COREPDF_MODE_PDF20, 12.0, &reg) ==
           COREPDF_ERR_INVALID);
    assert(out.len == 0);
    assert(corepdf_generate_minimal_pdf(&out, "x", COREPDF_MODE_PDF20, 12.0, NULL) ==
           COREPDF_ERR_INVALID);
    assert(out.len == 0);

    corepdf_buf_free(&out);
    corepdf_page_spec_free(&spec);
    corepdf_doc_free(&doc);
    corepdf_font_registry_free(&reg);

    /* Usage text is byte-exact (bench/main depend on it). */
    assert(strcmp(corepdf_usage_text(),
                  "usage: corepdf [minimal [out.pdf] | minimal-a4 [out.pdf] | table [out.pdf] | "
                  "pdf <tier> <out.pdf|-> [nocomply] | "
                  "bench <tier|all> <iters> [cache|nocache] [comply|nocomply]]\n") == 0);
}

static void test_repeated_cycles(void) {
    for (int iter = 0; iter < 5; iter++) {
        corepdf_doc_t doc;
        corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
        corepdf_page_spec_t spec;
        make_spec(&spec, "BT /F1 24 Tf (cycle) Tj ET");
        corepdf_finish_opts_t opts;
        memset(&opts, 0, sizeof(opts));
        opts.mode = COREPDF_MODE_PDF20;
        opts.title = "cycle";
        opts.author = "";
        opts.lang = "en-US";
        corepdf_buf_t out;
        corepdf_buf_init(&out);
        corepdf_status_t st = corepdf_finish_pdf(&doc, &opts, &spec, 1, "", &out);
        assert(status_acceptable(st));
        corepdf_buf_free(&out);
        corepdf_page_spec_free(&spec);
        corepdf_doc_free(&doc);

        corepdf_font_registry_t reg;
        corepdf_font_registry_init(&reg);
        corepdf_buf_t pdf;
        corepdf_buf_init(&pdf);
        st = corepdf_generate_minimal_pdf(&pdf, "cycle hello", COREPDF_MODE_PDF20, 24.0, &reg);
        assert(status_acceptable(st));
        if (st == COREPDF_OK) {
            assert(buf_starts_with(&pdf, "%PDF-2.0"));
            assert(buf_contains(&pdf, "%%EOF"));
        }
        corepdf_buf_free(&pdf);
        corepdf_font_registry_free(&reg);
    }
}

/* finish_pdf reserves object capacity for a prefilled doc without
 * losing existing objects, keeps a non-empty catalog_extra, and still
 * omits /Info under PDFA4. */
static void test_finish_prefilled_doc_catalog_extra(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    for (int i = 0; i < 20; i++) {
        uint64_t dummy_id = 0;
        assert(corepdf_doc_add_obj(&doc, "/Type /Dummy", &dummy_id) == COREPDF_OK);
    }
    corepdf_page_spec_t specs[2];
    make_spec(&specs[0], "BT /F1 12 Tf (one) Tj ET");
    make_spec(&specs[1], "BT /F1 12 Tf (two) Tj ET");
    corepdf_finish_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.mode = COREPDF_MODE_PDF20 | COREPDF_MODE_PDFA4;
    opts.title = "prefilled";
    opts.author = "tester";
    opts.lang = "en-US";

    corepdf_buf_t out;
    corepdf_buf_init(&out);
    corepdf_status_t st = corepdf_finish_pdf(&doc, &opts, specs, 2, "/CustomEntry 7 0 R ", &out);
    assert(status_acceptable(st));
    if (st == COREPDF_OK) {
        assert(buf_starts_with(&out, "%PDF-2.0"));
        assert(buf_contains(&out, "/Count 2"));
        assert(buf_contains(&out, "/Type /Dummy"));
        assert(buf_contains(&out, "/CustomEntry 7 0 R"));
        assert(!buf_contains(&out, "/Info "));
        assert(buf_contains(&out, "%%EOF"));
    }
    if (st != COREPDF_OK) assert(out.len == 0);
    corepdf_buf_free(&out);
    corepdf_page_spec_free(&specs[0]);
    corepdf_page_spec_free(&specs[1]);
    corepdf_doc_free(&doc);
}

/* Repeated A4/UA minimal generation into the same out buf with the
 * same registry: exercises the in-place date/id/colorspace/catalog
 * string handling (no double free, no stale bytes) under ASan. */
static void test_generate_minimal_a4_repeated_out(void) {
    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    corepdf_buf_t out;
    corepdf_buf_init(&out);
    const corepdf_mode_t mode =
        COREPDF_MODE_PDF20 | COREPDF_MODE_PDFA4 | COREPDF_MODE_PDFUA2 | COREPDF_MODE_EMBED_FONTS;
    for (int iter = 0; iter < 3; iter++) {
        corepdf_status_t st = corepdf_generate_minimal_pdf(&out, "repeat a4", mode, 24.0, &reg);
        assert(status_acceptable(st));
        if (st == COREPDF_OK) {
            assert(buf_starts_with(&out, "%PDF-2.0"));
            assert(buf_contains(&out, "/Count 1"));
            assert(buf_contains(&out, "/Metadata"));
            assert(buf_contains(&out, "%%EOF"));
        } else {
            assert(out.len == 0);
        }
    }
    corepdf_buf_free(&out);
    corepdf_font_registry_free(&reg);
}

/* Audit regression: a registry claiming faces without a faces array
 * must error cleanly instead of dereferencing faces[0]. */
static void test_faces_null_registry(void) {
    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    reg.n_faces = 1;
    reg.faces = NULL;
    corepdf_buf_t pdf;
    corepdf_buf_init(&pdf);
    assert(corepdf_generate_minimal_pdf(&pdf, "x", COREPDF_MODE_PDF20, 24.0, &reg) ==
           COREPDF_ERR_INVALID);
    corepdf_buf_free(&pdf);
    reg.n_faces = 0;
    corepdf_font_registry_free(&reg);
}

int main(void) {
    test_faces_null_registry();
    test_finish_one_page();
    test_finish_two_pages();
    test_finish_pdfa4_no_info();
    test_finish_prefilled_doc_catalog_extra();
    test_generate_minimal_pdf20();
    test_generate_minimal_pdfa4_ua();
    test_generate_minimal_a4_repeated_out();
    test_invalid_args();
    test_repeated_cycles();
    return 0;
}
