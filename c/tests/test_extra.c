#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "doc.h"
#include "extra.h"
#include "types.h"

static char *dup_cstr(const char *text) {
    size_t n = strlen(text) + 1;
    char *copy = (char *)malloc(n);
    assert(copy != NULL);
    memcpy(copy, text, n);
    return copy;
}

static bool dict_has(const char *dict, const char *needle) {
    return strstr(dict, needle) != NULL;
}

static bool dict_ends_with(const char *dict, const char *suffix) {
    size_t dlen = strlen(dict);
    size_t slen = strlen(suffix);
    return dlen >= slen && memcmp(dict + dlen - slen, suffix, slen) == 0;
}

static bool buf_is(const corepdf_buf_t *buf, const char *expect) {
    size_t elen = strlen(expect);
    return buf->len == elen && (elen == 0 || memcmp(buf->data, expect, elen) == 0);
}

static void test_empty_outline(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    uint64_t root = 999;
    assert(corepdf_add_outline(&doc, NULL, 0, &root) == COREPDF_OK);
    assert(root == 0);
    assert(doc.n_objects == 0);

    corepdf_bookmark_t one = {dup_cstr("Unused"), 1, 10.0};
    root = 999;
    assert(corepdf_add_outline(&doc, &one, 0, &root) == COREPDF_OK);
    assert(root == 0);
    assert(doc.n_objects == 0);
    free(one.title);

    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_outline_catalog_extra(&buf, 0) == COREPDF_OK);
    assert(buf_is(&buf, ""));
    corepdf_buf_free(&buf);
    corepdf_doc_free(&doc);
}

static void test_outline_three(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    corepdf_bookmark_t items[3];
    items[0].title = dup_cstr("Chapter (One)");
    items[0].page_id = 10;
    items[0].y = 700.0;
    items[1].title = dup_cstr("Second");
    items[1].page_id = 11;
    items[1].y = 650.5;
    items[2].title = dup_cstr("Back\\slash");
    items[2].page_id = 12;
    items[2].y = 600.25;

    uint64_t root = 0;
    assert(corepdf_add_outline(&doc, items, 3, &root) == COREPDF_OK);
    assert(root == 1);
    assert(doc.n_objects == 4);

    const corepdf_obj_t *root_obj = &doc.objects[0];
    assert(root_obj->id == 1);
    assert(dict_has(root_obj->dict, "/Type /Outlines"));
    assert(dict_has(root_obj->dict, "/Count 3"));
    assert(dict_has(root_obj->dict, "/First 2 0 R"));
    assert(dict_has(root_obj->dict, "/Last 4 0 R"));

    const corepdf_obj_t *first = &doc.objects[1];
    assert(first->id == 2);
    assert(dict_has(first->dict, "/Title (Chapter \\(One\\))"));
    assert(dict_has(first->dict, "/Parent 1 0 R"));
    assert(!dict_has(first->dict, "/Prev"));
    assert(dict_has(first->dict, "/Next 3 0 R"));
    assert(dict_has(first->dict, "/Dest [10 0 R /XYZ 0 700 null]"));

    const corepdf_obj_t *second = &doc.objects[2];
    assert(second->id == 3);
    assert(dict_has(second->dict, "/Title (Second)"));
    assert(dict_has(second->dict, "/Parent 1 0 R"));
    assert(dict_has(second->dict, "/Prev 2 0 R"));
    assert(dict_has(second->dict, "/Next 4 0 R"));
    assert(dict_has(second->dict, "/Dest [11 0 R /XYZ 0 650.5 null]"));

    const corepdf_obj_t *third = &doc.objects[3];
    assert(third->id == 4);
    assert(dict_has(third->dict, "/Title (Back\\\\slash)"));
    assert(dict_has(third->dict, "/Parent 1 0 R"));
    assert(dict_has(third->dict, "/Prev 3 0 R"));
    assert(!dict_has(third->dict, "/Next"));
    assert(dict_has(third->dict, "/Dest [12 0 R /XYZ 0 600.25 null]"));

    /* The borrower's titles are untouched and still ours to free. */
    for (size_t i = 0; i < 3; i++) free(items[i].title);
    corepdf_doc_free(&doc);
}

static void test_catalog_extra(void) {
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_outline_catalog_extra(&buf, 0) == COREPDF_OK);
    assert(buf_is(&buf, ""));
    assert(corepdf_outline_catalog_extra(&buf, 1) == COREPDF_OK);
    assert(buf_is(&buf, " /Outlines 1 0 R"));
    corepdf_buf_free(&buf);
}

static void test_link_annot(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    corepdf_rect_t rect = {10.0, 20.0, 100.0, 30.0};
    uint64_t id = 0;
    assert(corepdf_add_link_annot(&doc, 7, rect, "https://example.com/a(b)\\c", &id) == COREPDF_OK);
    assert(id == 1);
    assert(doc.n_objects == 1);
    const char *dict = doc.objects[0].dict;
    assert(doc.objects[0].id == 1);
    assert(dict_has(dict, "/Type /Annot"));
    assert(dict_has(dict, "/Subtype /Link"));
    assert(dict_has(dict, "/Rect [10 20 110 50]"));
    assert(dict_has(dict, "/Border [0 0 0]"));
    assert(dict_has(dict, "/P 7 0 R"));
    assert(dict_has(dict, "/A << /S /URI /URI (https://example.com/a\\(b\\)\\\\c) >>"));
    assert(dict_ends_with(dict, " >>"));
    corepdf_doc_free(&doc);
}

static void test_null_inputs(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    corepdf_bookmark_t items[1];
    items[0].title = dup_cstr("X");
    items[0].page_id = 5;
    items[0].y = 100.0;
    corepdf_rect_t rect = {0.0, 0.0, 10.0, 10.0};
    uint64_t out = 999;

    assert(corepdf_add_outline(NULL, items, 1, &out) == COREPDF_ERR_INVALID);
    assert(corepdf_add_outline(&doc, items, 1, NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_add_outline(&doc, NULL, 1, &out) == COREPDF_ERR_INVALID);
    assert(out == 999);
    assert(doc.n_objects == 0);

    corepdf_bookmark_t bad = {NULL, 5, 100.0};
    assert(corepdf_add_outline(&doc, &bad, 1, &out) == COREPDF_ERR_INVALID);
    assert(out == 999);
    assert(doc.n_objects == 0);

    assert(corepdf_outline_catalog_extra(NULL, 1) == COREPDF_ERR_INVALID);
    assert(corepdf_outline_catalog_extra(NULL, 0) == COREPDF_ERR_INVALID);

    assert(corepdf_add_link_annot(NULL, 7, rect, "https://example.com", &out) == COREPDF_ERR_INVALID);
    assert(corepdf_add_link_annot(&doc, 7, rect, NULL, &out) == COREPDF_ERR_INVALID);
    assert(corepdf_add_link_annot(&doc, 7, rect, "https://example.com", NULL) == COREPDF_ERR_INVALID);
    assert(out == 999);
    assert(doc.n_objects == 0);

    free(items[0].title);
    corepdf_doc_free(&doc);
}

static void test_loop_leak_clean(void) {
    for (int iter = 0; iter < 20; iter++) {
        corepdf_doc_t doc;
        corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
        corepdf_bookmark_t items[2];
        items[0].title = dup_cstr("Loop (Item)");
        items[0].page_id = 3;
        items[0].y = 500.0;
        items[1].title = dup_cstr("Second");
        items[1].page_id = 4;
        items[1].y = 400.5;
        uint64_t root = 0;
        assert(corepdf_add_outline(&doc, items, 2, &root) == COREPDF_OK);
        assert(root == 1);
        free(items[0].title);
        free(items[1].title);

        corepdf_rect_t rect = {1.0, 2.0, 3.0, 4.0};
        uint64_t link_id = 0;
        assert(corepdf_add_link_annot(&doc, 9, rect, "https://example.com/x", &link_id) == COREPDF_OK);
        assert(link_id == 4);
        assert(doc.n_objects == 4);

        corepdf_buf_t extra;
        corepdf_buf_init(&extra);
        assert(corepdf_outline_catalog_extra(&extra, root) == COREPDF_OK);
        assert(buf_is(&extra, " /Outlines 1 0 R"));
        corepdf_buf_free(&extra);
        corepdf_doc_free(&doc);
    }
}

int main(void) {
    test_empty_outline();
    test_outline_three();
    test_catalog_extra();
    test_link_annot();
    test_null_inputs();
    test_loop_leak_clean();
    return 0;
}
