#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "doc.h"
#include "engine.h"
#include "types.h"
#include "write.h"

static bool buf_contains(const corepdf_buf_t *buf, const char *needle) {
    size_t nlen = strlen(needle);
    if (buf->len < nlen) return false;
    for (size_t i = 0; i + nlen <= buf->len; i++) {
        if (memcmp(buf->data + i, needle, nlen) == 0) return true;
    }
    return false;
}

static void test_buf(void) {
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_buf_push_str(&buf, "hello") == COREPDF_OK);
    assert(corepdf_buf_push_fmt(&buf, " %d", 42) == COREPDF_OK);
    assert(buf.len == strlen("hello 42"));
    assert(memcmp(buf.data, "hello 42", buf.len) == 0);
    corepdf_buf_reset(&buf);
    assert(buf.len == 0 && buf.cap != 0);
    corepdf_buf_free(&buf);
}

static bool fmt_num_is(double value, const char *expect) {
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    corepdf_status_t st = corepdf_push_fmt_num(&buf, value);
    bool ok = st == COREPDF_OK && buf.len == strlen(expect) &&
              (buf.len == 0 || memcmp(buf.data, expect, buf.len) == 0);
    corepdf_buf_free(&buf);
    return ok;
}

static void test_write(void) {
    assert(fmt_num_is(100.0, "100"));
    assert(fmt_num_is(595.28, "595.28"));
    assert(fmt_num_is(0.5, "0.5"));
    assert(fmt_num_is(3.3333, "3.33"));
    assert(fmt_num_is(-0.0, "0"));
    assert(fmt_num_is(-12.30, "-12.3"));

    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_push_ref(&buf, 12) == COREPDF_OK);
    assert(buf_contains(&buf, "12 0 R"));
    corepdf_buf_reset(&buf);
    assert(corepdf_push_pdf_string(&buf, "a(b)\\c") == COREPDF_OK);
    assert(buf_contains(&buf, "(a\\(b\\)\\\\c)"));
    corepdf_buf_reset(&buf);
    unsigned char bytes[2] = {0xAB, 0x0C};
    assert(corepdf_push_hex_string(&buf, bytes, 2) == COREPDF_OK);
    assert(buf_contains(&buf, "<AB0C>"));
    corepdf_buf_free(&buf);
}

static void test_doc_build(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    uint64_t catalog = 0, pages = 0, page = 0, content = 0;
    assert(corepdf_doc_alloc_id(&doc, &catalog) == COREPDF_OK);
    assert(corepdf_doc_alloc_id(&doc, &pages) == COREPDF_OK);
    assert(corepdf_doc_alloc_id(&doc, &page) == COREPDF_OK);
    assert(corepdf_doc_alloc_id(&doc, &content) == COREPDF_OK);
    doc.catalog_id = catalog;
    doc.pages_id = pages;
    /* Insert out of order on purpose: add_obj_at keeps ids sorted. */
    assert(corepdf_doc_add_obj_at(&doc, page,
        "/Type /Page /Parent 2 0 R /MediaBox [0 0 595.28 841.89] /Contents 4 0 R /Resources << >>") == COREPDF_OK);
    assert(corepdf_doc_add_obj_at(&doc, catalog, "/Type /Catalog /Pages 2 0 R") == COREPDF_OK);
    const char *body = "BT /F1 24 Tf (hi) Tj ET";
    assert(corepdf_doc_add_stream_obj_at(&doc, content, "",
        (const unsigned char *)body, strlen(body), true) == COREPDF_OK);
    assert(corepdf_doc_add_obj_at(&doc, pages, "/Type /Pages /Kids [3 0 R] /Count 1") == COREPDF_OK);
    /* Duplicate id must be rejected. */
    assert(corepdf_doc_add_obj_at(&doc, catalog, "/Type /Catalog") == COREPDF_ERR_INVALID);

    corepdf_buf_t pdf;
    corepdf_buf_init(&pdf);
    assert(corepdf_doc_build_pdf(&doc, &pdf) == COREPDF_OK);
    assert(pdf.len > 0 && memcmp(pdf.data, "%PDF-2.0\n", 9) == 0);
    assert(buf_contains(&pdf, "/Root 1 0 R"));
    assert(buf_contains(&pdf, "/Size 5"));
    assert(buf_contains(&pdf, "startxref"));
    assert(buf_contains(&pdf, "%%EOF"));
    assert(pdf.data[pdf.len - 1] == '\n');
    /* Compressed stream must be present as FlateDecode with a length. */
    assert(buf_contains(&pdf, "/Filter /FlateDecode"));
    corepdf_buf_free(&pdf);
    corepdf_doc_free(&doc);
}

/* Descending inserts (binary-search path), sparse xref gaps wider than
 * the 51-entry gap block, several compressed streams of differing sizes
 * (shared scratch reuse), and a rebuild into the same buffer producing
 * byte-identical output. */
static void test_doc_build_order_and_reuse(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    doc.catalog_id = 1;
    for (uint64_t id = 20; id >= 1; id--) {
        char dict[32];
        int dn = snprintf(dict, sizeof(dict), "/Type /Page /N %llu",
                          (unsigned long long)id);
        assert(dn > 0 && (size_t)dn < sizeof(dict));
        assert(corepdf_doc_add_obj_at(&doc, id, dict) == COREPDF_OK);
    }
    /* Duplicate in the middle of the sorted array is rejected. */
    assert(corepdf_doc_add_obj_at(&doc, 10, "/Type /Other") == COREPDF_ERR_INVALID);
    assert(doc.n_objects == 20);
    for (size_t i = 1; i < doc.n_objects; i++)
        assert(doc.objects[i - 1].id < doc.objects[i].id);

    unsigned char big[600];
    memset(big, 'A', sizeof(big));
    assert(corepdf_doc_add_stream_obj_at(&doc, 100, "",
        big, sizeof(big), true) == COREPDF_OK);
    assert(corepdf_doc_add_stream_obj_at(&doc, 200, "/Type /Metadata",
        (const unsigned char *)"x", 1, true) == COREPDF_OK);
    assert(corepdf_doc_add_stream_obj_at(&doc, 51, "",
        (const unsigned char *)"raw", 3, false) == COREPDF_OK);

    corepdf_buf_t pdf;
    corepdf_buf_init(&pdf);
    assert(corepdf_doc_build_pdf(&doc, &pdf) == COREPDF_OK);
    assert(buf_contains(&pdf, "/Size 201"));
    assert(buf_contains(&pdf, "/Filter /FlateDecode"));
    assert(buf_contains(&pdf, "100 0 obj\n"));
    assert(buf_contains(&pdf, "200 0 obj\n"));
    size_t len1 = pdf.len;
    unsigned char *first = (unsigned char *)malloc(len1);
    assert(first != NULL);
    memcpy(first, pdf.data, len1);
    /* Rebuild into the same (reset) buffer: byte-identical. */
    assert(corepdf_doc_build_pdf(&doc, &pdf) == COREPDF_OK);
    assert(pdf.len == len1 && memcmp(pdf.data, first, len1) == 0);
    free(first);
    corepdf_buf_free(&pdf);
    corepdf_doc_free(&doc);
}

static void test_types_and_usage(void) {
    corepdf_page_spec_t spec;
    assert(corepdf_page_spec_init(&spec, 595.0, 842.0) == COREPDF_OK);
    assert(spec.struct_parents == -1);
    assert(spec.n_fonts == 0 && spec.n_images == 0 && spec.n_annots == 0);
    corepdf_page_spec_free(&spec);
    const char *usage = corepdf_usage_text();
    assert(strstr(usage, "usage:") != NULL);
    assert(strstr(usage, "bench") != NULL);
    assert(strstr(usage, "pdf <tier>") != NULL);
}

/* Audit regressions: inconsistent buf state, id exhaustion / wrap, and
 * build_pdf guards must error without crashing or mutating out-params. */
static void test_audit_regressions(void) {
    /* Capacity claimed without storage must allocate, not write NULL. */
    corepdf_buf_t buf;
    buf.data = NULL;
    buf.len = 0;
    buf.cap = 64;
    assert(corepdf_buf_push_byte(&buf, 'x') == COREPDF_OK);
    assert(buf.len == 1 && buf.data != NULL && buf.data[0] == 'x');
    corepdf_buf_free(&buf);

    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    /* UINT64_MAX as an explicit id is rejected; next_id must not wrap. */
    assert(corepdf_doc_add_obj_at(&doc, UINT64_MAX, "/Type /Page") == COREPDF_ERR_RANGE);
    assert(doc.next_id == 1 && doc.n_objects == 0);
    /* Exhausted allocator: out_id untouched on error. */
    doc.next_id = UINT64_MAX;
    uint64_t out_id = 777;
    assert(corepdf_doc_alloc_id(&doc, &out_id) == COREPDF_ERR_RANGE);
    assert(out_id == 777);
    assert(corepdf_doc_add_obj(&doc, "/Type /Page", &out_id) == COREPDF_ERR_RANGE);
    assert(out_id == 777);
    corepdf_doc_free(&doc);

    /* Sparse-but-buildable ids keep zero gap entries in the xref. */
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    doc.catalog_id = 1;
    assert(corepdf_doc_add_obj_at(&doc, 1, "/Type /Catalog /Pages 9 0 R") == COREPDF_OK);
    assert(corepdf_doc_add_obj_at(&doc, 9, "/Type /Page") == COREPDF_OK);
    corepdf_buf_init(&buf);
    assert(corepdf_doc_build_pdf(&doc, &buf) == COREPDF_OK);
    assert(buf_contains(&buf, "/Size 10"));
    assert(buf_contains(&buf, "0000000000 00000 n \n"));
    corepdf_buf_free(&buf);
    corepdf_doc_free(&doc);

    /* An id whose xref could never fit is RANGE, out untouched. */
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    assert(corepdf_doc_add_obj_at(&doc, UINT64_MAX / 2, "/Type /Page") == COREPDF_OK);
    corepdf_buf_init(&buf);
    assert(corepdf_buf_push_str(&buf, "keep") == COREPDF_OK);
    assert(corepdf_doc_build_pdf(&doc, &buf) == COREPDF_ERR_RANGE);
    assert(buf.len == 4 && memcmp(buf.data, "keep", 4) == 0);
    corepdf_buf_free(&buf);
    corepdf_doc_free(&doc);

    /* NULL dict in a hand-assembled doc is INVALID, out untouched. */
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    uint64_t id = 0;
    assert(corepdf_doc_add_obj(&doc, "/Type /Page", &id) == COREPDF_OK);
    free(doc.objects[0].dict);
    doc.objects[0].dict = NULL;
    corepdf_buf_init(&buf);
    assert(corepdf_buf_push_str(&buf, "keep") == COREPDF_OK);
    assert(corepdf_doc_build_pdf(&doc, &buf) == COREPDF_ERR_INVALID);
    assert(buf.len == 4 && memcmp(buf.data, "keep", 4) == 0);
    corepdf_buf_free(&buf);
    corepdf_doc_free(&doc);
}

/* Parallel pre-compression path: several large compressible streams
 * (>=4 jobs, >=256KiB total) must produce byte-identical output to a
 * second build (deterministic per-stream compress2). */
static void test_doc_build_parallel_deflate(void) {
    enum { N_STREAMS = 8, STREAM_LEN = 100 * 1024 };
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    doc.catalog_id = 1;
    assert(corepdf_doc_add_obj_at(&doc, 1, "/Type /Catalog /Pages 2 0 R") == COREPDF_OK);
    assert(corepdf_doc_add_obj_at(&doc, 2, "/Type /Pages /Kids [] /Count 0") == COREPDF_OK);
    unsigned char *blob = (unsigned char *)malloc((size_t)STREAM_LEN);
    assert(blob != NULL);
    for (size_t k = 0; k < (size_t)STREAM_LEN; k++) blob[k] = (unsigned char)(k * 7u + 3u);
    for (uint64_t i = 0; i < (uint64_t)N_STREAMS; i++) {
        assert(corepdf_doc_add_stream_obj_at(&doc, 10 + i, "", blob, (size_t)STREAM_LEN, true) ==
               COREPDF_OK);
    }
    free(blob);
    corepdf_buf_t pdf;
    corepdf_buf_init(&pdf);
    assert(corepdf_doc_build_pdf(&doc, &pdf) == COREPDF_OK);
    assert(pdf.len > 0 && memcmp(pdf.data, "%PDF-2.0\n", 9) == 0);
    assert(buf_contains(&pdf, "/Filter /FlateDecode"));
    size_t len1 = pdf.len;
    unsigned char *first = (unsigned char *)malloc(len1);
    assert(first != NULL);
    memcpy(first, pdf.data, len1);
    assert(corepdf_doc_build_pdf(&doc, &pdf) == COREPDF_OK);
    assert(pdf.len == len1 && memcmp(pdf.data, first, len1) == 0);
    free(first);
    corepdf_buf_free(&pdf);
    corepdf_doc_free(&doc);
}

int main(void) {
    test_buf();
    test_write();
    test_doc_build();
    test_doc_build_order_and_reuse();
    test_types_and_usage();
    test_audit_regressions();
    test_doc_build_parallel_deflate();
    return 0;
}
