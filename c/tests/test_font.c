#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "buf.h"
#include "doc.h"
#include "font.h"
#include "types.h"

#define PATH_SANS_BOLD "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf"
#define PATH_SERIF_REG "/usr/share/fonts/truetype/liberation/LiberationSerif-Regular.ttf"
#define PATH_SANS_REG "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf"

static bool buf_eq_str(const corepdf_buf_t *buf, const char *expect) {
    size_t n = strlen(expect);
    return buf->len == n && (n == 0 || memcmp(buf->data, expect, n) == 0);
}

static bool buf_ends_with_str(const corepdf_buf_t *buf, const char *suffix) {
    size_t n = strlen(suffix);
    if (buf->len < n) return false;
    return memcmp(buf->data + (buf->len - n), suffix, n) == 0;
}

static bool bytes_contain(const unsigned char *data, size_t len, const char *needle) {
    if (data == NULL) return false;
    size_t nlen = strlen(needle);
    if (len < nlen) return false;
    for (size_t i = 0; i + nlen <= len; i++) {
        if (memcmp(data + i, needle, nlen) == 0) return true;
    }
    return false;
}

static bool doc_any_dict_contains(const corepdf_doc_t *doc, const char *needle) {
    for (size_t i = 0; i < doc->n_objects; i++) {
        if (doc->objects[i].dict != NULL && strstr(doc->objects[i].dict, needle) != NULL) {
            return true;
        }
    }
    return false;
}

static const corepdf_obj_t *doc_find_obj(const corepdf_doc_t *doc, uint64_t id) {
    for (size_t i = 0; i < doc->n_objects; i++) {
        if (doc->objects[i].id == id) return &doc->objects[i];
    }
    return NULL;
}

static const corepdf_obj_t *doc_find_stream_containing(const corepdf_doc_t *doc,
                                                       const char *needle) {
    for (size_t i = 0; i < doc->n_objects; i++) {
        const corepdf_obj_t *obj = &doc->objects[i];
        if (obj->is_stream && bytes_contain(obj->stream, obj->stream_len, needle)) {
            return obj;
        }
    }
    return NULL;
}

static bool map_get(const corepdf_font_map_entry_t *entries, size_t n, uint32_t key,
                    uint32_t *out) {
    for (size_t i = 0; i < n; i++) {
        if (entries[i].key == key) {
            *out = entries[i].value;
            return true;
        }
    }
    return false;
}

static uint64_t width_of_cp(const corepdf_font_face_t *face, uint32_t cp) {
    uint32_t gid = 0;
    uint32_t w = 0;
    if (!map_get(face->cmap, face->n_cmap, cp, &gid)) gid = 0;
    if (map_get(face->widths, face->n_widths, gid, &w)) return w;
    if (map_get(face->widths, face->n_widths, 0, &w)) return w;
    return 1000;
}

static unsigned char *read_all(const char *path, size_t *out_len) {
    FILE *fp = fopen(path, "rb");
    assert(fp != NULL);
    assert(fseek(fp, 0, SEEK_END) == 0);
    long sz = ftell(fp);
    assert(sz > 0);
    assert(fseek(fp, 0, SEEK_SET) == 0);
    size_t len = (size_t)sz;
    unsigned char *data = (unsigned char *)malloc(len);
    assert(data != NULL);
    assert(fread(data, 1, len, fp) == len);
    assert(fclose(fp) == 0);
    *out_len = len;
    return data;
}

static bool res_name_is(const corepdf_font_registry_t *reg, const char *font,
                        const char *expect) {
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    corepdf_status_t st = corepdf_font_resource_name(&buf, reg, font);
    bool ok = st == COREPDF_OK && buf_eq_str(&buf, expect);
    corepdf_buf_free(&buf);
    return ok;
}

static void test_liberation_mapping(void) {
    static const struct {
        const char *logical;
        const char *suffix;
    } cases[] = {
        {"Helvetica", "LiberationSans-Regular.ttf"},
        {"Helvetica-Bold", "LiberationSans-Bold.ttf"},
        {"Helvetica-Oblique", "LiberationSans-Italic.ttf"},
        {"Helvetica-BoldOblique", "LiberationSans-BoldItalic.ttf"},
        {"Times-Roman", "LiberationSerif-Regular.ttf"},
        {"Times-Bold", "LiberationSerif-Bold.ttf"},
        {"Times-Italic", "LiberationSerif-Italic.ttf"},
        {"Times-BoldItalic", "LiberationSerif-BoldItalic.ttf"},
        {"Courier", "LiberationMono-Regular.ttf"},
        {"Courier-Bold", "LiberationMono-Bold.ttf"},
        {"Courier-Oblique", "LiberationMono-Italic.ttf"},
        {"Courier-BoldOblique", "LiberationMono-BoldItalic.ttf"},
        {"SomethingElse", "LiberationSans-Regular.ttf"},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        corepdf_buf_t buf;
        corepdf_buf_init(&buf);
        assert(corepdf_liberation_path(&buf, cases[i].logical) == COREPDF_OK);
        assert(buf_ends_with_str(&buf, cases[i].suffix));
        corepdf_buf_free(&buf);
    }
}

static void test_robustness(const unsigned char *orig, size_t orig_len) {
    /* Truncated copies at many lengths: error or OK, never crash. */
    static const size_t lens[] = {0, 1, 2, 3, 4, 5, 11, 12, 13, 16, 20, 50,
                                  100, 127, 128, 200, 256, 512, 1000, 2000,
                                  4000, 8000, 16000, 32000, 64000, 100000};
    for (size_t i = 0; i < sizeof(lens) / sizeof(lens[0]); i++) {
        size_t trunc_len = lens[i] < orig_len ? lens[i] : orig_len;
        corepdf_font_face_t face;
        memset(&face, 0, sizeof(face));
        corepdf_status_t st = corepdf_font_from_bytes(&face, "Nope", orig, trunc_len);
        assert(st == COREPDF_OK || st == COREPDF_ERR_PARSE);
        if (st == COREPDF_OK) corepdf_font_face_free(&face);
    }
    for (size_t i = 0; i <= 50; i++) {
        size_t trunc_len = (orig_len * i) / 50;
        corepdf_font_face_t face;
        memset(&face, 0, sizeof(face));
        corepdf_status_t st = corepdf_font_from_bytes(&face, "Nope", orig, trunc_len);
        assert(st == COREPDF_OK || st == COREPDF_ERR_PARSE);
        if (st == COREPDF_OK) corepdf_font_face_free(&face);
    }

    unsigned char *copy = (unsigned char *)malloc(orig_len);
    assert(copy != NULL);

    /* Byte flips across the sfnt header + table directory. */
    size_t flip_limit = orig_len < 256 ? orig_len : 256;
    for (size_t pos = 0; pos < flip_limit; pos++) {
        memcpy(copy, orig, orig_len);
        copy[pos] = (unsigned char)(copy[pos] ^ 0xFFu);
        corepdf_font_face_t face;
        memset(&face, 0, sizeof(face));
        corepdf_status_t st = corepdf_font_from_bytes(&face, "Nope", copy, orig_len);
        assert(st == COREPDF_OK || st == COREPDF_ERR_PARSE);
        if (st == COREPDF_OK) corepdf_font_face_free(&face);
    }

    /* Mutated table directory offsets/lengths (0xFFFFFFFF each). */
    uint32_t num_tables =
        ((uint32_t)orig[4] << 8) | (uint32_t)orig[5];
    assert(num_tables > 0 && num_tables < 64);
    for (uint32_t t = 0; t < num_tables; t++) {
        for (size_t field = 0; field < 2; field++) {
            memcpy(copy, orig, orig_len);
            size_t at = 12 + (size_t)t * 16 + 8 + field * 4;
            copy[at] = 0xFF;
            copy[at + 1] = 0xFF;
            copy[at + 2] = 0xFF;
            copy[at + 3] = 0xFF;
            corepdf_font_face_t face;
            memset(&face, 0, sizeof(face));
            corepdf_status_t st =
                corepdf_font_from_bytes(&face, "Nope", copy, orig_len);
            assert(st == COREPDF_OK || st == COREPDF_ERR_PARSE);
            if (st == COREPDF_OK) corepdf_font_face_free(&face);
        }
    }

    /* Flips inside the cmap table (mutated group counts/ranges). */
    size_t cmap_off = 0;
    size_t cmap_len = 0;
    for (uint32_t t = 0; t < num_tables; t++) {
        size_t dir = 12 + (size_t)t * 16;
        if (memcmp(orig + dir, "cmap", 4) == 0) {
            cmap_off = ((size_t)orig[dir + 8] << 24) | ((size_t)orig[dir + 9] << 16) |
                       ((size_t)orig[dir + 10] << 8) | (size_t)orig[dir + 11];
            cmap_len = ((size_t)orig[dir + 12] << 24) |
                       ((size_t)orig[dir + 13] << 16) |
                       ((size_t)orig[dir + 14] << 8) | (size_t)orig[dir + 15];
            break;
        }
    }
    assert(cmap_off > 0 && cmap_len > 0 && cmap_off + cmap_len <= orig_len);
    size_t cmap_flips = cmap_len < 512 ? cmap_len : 512;
    for (size_t pos = 0; pos < cmap_flips; pos += 7) {
        memcpy(copy, orig, orig_len);
        size_t at = cmap_off + pos;
        copy[at] = (unsigned char)(copy[at] ^ 0xFFu);
        corepdf_font_face_t face;
        memset(&face, 0, sizeof(face));
        corepdf_status_t st = corepdf_font_from_bytes(&face, "Nope", copy, orig_len);
        assert(st == COREPDF_OK || st == COREPDF_ERR_PARSE);
        if (st == COREPDF_OK) corepdf_font_face_free(&face);
    }
    free(copy);
}

static void test_invalid_args(void) {
    corepdf_font_face_t face;
    memset(&face, 0, sizeof(face));
    assert(corepdf_font_from_bytes(NULL, "x", (const unsigned char *)"x", 1) ==
           COREPDF_ERR_INVALID);
    assert(corepdf_font_from_bytes(&face, NULL, (const unsigned char *)"x", 1) ==
           COREPDF_ERR_INVALID);
    assert(corepdf_font_from_bytes(&face, "x", NULL, 0) == COREPDF_ERR_INVALID);
    assert(corepdf_font_from_bytes(&face, "x",
                                   (const unsigned char *)"hello world hello", 17) ==
           COREPDF_ERR_PARSE);
    assert(corepdf_font_from_path(&face, "x", "/nonexistent/nope.ttf") ==
           COREPDF_ERR_IO);
    assert(face.name == NULL);
    assert(corepdf_liberation_path(NULL, "Helvetica") == COREPDF_ERR_INVALID);
    assert(corepdf_font_register_standard(NULL, "Helvetica", NULL) ==
           COREPDF_ERR_INVALID);
    assert(corepdf_font_clear_used(NULL) == COREPDF_ERR_INVALID);
    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    assert(corepdf_font_track_text(&reg, "Helvetica", NULL) == COREPDF_ERR_INVALID);
    /* Unknown font: Blood silently no-ops. */
    assert(corepdf_font_track_text(&reg, "Helvetica", "abc") == COREPDF_OK);
    assert(corepdf_font_ensure_ascii(&reg, "Helvetica") == COREPDF_OK);
    assert(corepdf_font_clear_used(&reg) == COREPDF_OK);
    assert(corepdf_font_face_count(&reg) == 0);
    corepdf_font_registry_free(&reg);
}

static void test_register_standard_reuse(void) {
    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    uint64_t idx = 999;
    assert(corepdf_font_register_standard(&reg, "Helvetica", &idx) == COREPDF_OK);
    assert(idx == 0);
    assert(corepdf_font_face_count(&reg) == 1);
    /* B1: re-registering the same standard font returns the existing
     * face (same index, still one face) without re-parsing from disk. */
    idx = 999;
    assert(corepdf_font_register_standard(&reg, "Helvetica", &idx) == COREPDF_OK);
    assert(idx == 0);
    assert(corepdf_font_face_count(&reg) == 1);
    assert(corepdf_font_register_standard(&reg, "Helvetica", NULL) == COREPDF_OK);
    assert(corepdf_font_face_count(&reg) == 1);
    /* A different resolved face still registers as a new face, once. */
    idx = 999;
    assert(corepdf_font_register_standard(&reg, "Helvetica-Bold", &idx) == COREPDF_OK);
    assert(idx == 1);
    assert(corepdf_font_face_count(&reg) == 2);
    idx = 999;
    assert(corepdf_font_register_standard(&reg, "Helvetica-Bold", &idx) == COREPDF_OK);
    assert(idx == 1);
    assert(corepdf_font_face_count(&reg) == 2);
    corepdf_font_registry_free(&reg);
}

static void test_track_text_hash_set(void) {
    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    uint64_t idx = 0;
    assert(corepdf_font_register_standard(&reg, "Helvetica", &idx) == COREPDF_OK);
    /* B5: 100,000 codepoints cycling 1,000 distinct values
     * (U+0100..U+04E7, 2-byte UTF-8 each). Membership must stay correct
     * (and fast -- no per-character linear scan) with exactly the 1,000
     * distinct codepoints recorded, in insertion order. */
    const size_t n_chars = 100000;
    const size_t n_distinct = 1000;
    char *text = (char *)malloc(n_chars * 2 + 1);
    assert(text != NULL);
    for (size_t i = 0; i < n_chars; i++) {
        uint32_t cp = 0x100u + (uint32_t)(i % n_distinct);
        text[2 * i] = (char)(0xC0u | (cp >> 6));
        text[2 * i + 1] = (char)(0x80u | (cp & 0x3Fu));
    }
    text[n_chars * 2] = '\0';
    assert(corepdf_font_track_text(&reg, "Helvetica", text) == COREPDF_OK);
    assert(reg.used_len[0] == n_distinct);
    for (size_t i = 0; i < n_distinct; i++) {
        assert(reg.used[0][i] == 0x100u + (uint32_t)i);
    }
    /* Repeats are hash-set hits: still exactly n_distinct. */
    assert(corepdf_font_track_text(&reg, "Helvetica", text) == COREPDF_OK);
    assert(reg.used_len[0] == n_distinct);
    free(text);
    /* clear_used clears the membership set too: a previously seen
     * codepoint (U+0100) is recorded again afterwards. */
    assert(corepdf_font_clear_used(&reg) == COREPDF_OK);
    assert(reg.used_len[0] == 0);
    const char one[] = {(char)0xC4, (char)0x80, 0};
    assert(corepdf_font_track_text(&reg, "Helvetica", one) == COREPDF_OK);
    assert(reg.used_len[0] == 1);
    assert(reg.used[0][0] == 0x100u);
    corepdf_font_registry_free(&reg);
}

static void test_registry_and_emit(void) {
    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    uint64_t idx = 999;
    assert(corepdf_font_register_standard(&reg, "Helvetica", &idx) == COREPDF_OK);
    assert(idx == 0);
    assert(corepdf_font_face_count(&reg) == 1);
    assert(reg.faces[0].name != NULL);
    assert(strcmp(reg.faces[0].name, "LiberationSans-Regular") == 0);
    assert(reg.faces[0].units_per_em == 2048);
    assert(reg.faces[0].num_glyphs > 600);
    assert(reg.faces[0].raw_len == 139512);

    /* Direct parse checks (Blood real-liberation expectations). */
    uint32_t gid = 0;
    assert(map_get(reg.faces[0].cmap, reg.faces[0].n_cmap, 65, &gid));
    assert(gid == 36);
    assert(width_of_cp(&reg.faces[0], 72) == 722);
    assert(width_of_cp(&reg.faces[0], 45) == 333);
    assert(width_of_cp(&reg.faces[0], 32) == 278);

    assert(res_name_is(&reg, "LiberationSans-Regular", "F1"));
    assert(res_name_is(&reg, "F1", "F1"));
    assert(res_name_is(&reg, "Helvetica", "F1"));
    assert(res_name_is(&reg, "Nope", ""));

    /* track_text / ensure_ascii / clear_used cycles. */
    assert(corepdf_font_track_text(&reg, "LiberationSans-Regular", "AH-") ==
           COREPDF_OK);
    assert(reg.used_len[0] == 3);
    assert(reg.used[0][0] == 65 && reg.used[0][1] == 72 && reg.used[0][2] == 45);
    assert(corepdf_font_track_text(&reg, "LiberationSans-Regular", "AA") ==
           COREPDF_OK);
    assert(reg.used_len[0] == 3);
    assert(corepdf_font_track_text(&reg, "Helvetica", "B") == COREPDF_OK);
    assert(reg.used_len[0] == 4);
    assert(corepdf_font_ensure_ascii(&reg, "LiberationSans-Regular") == COREPDF_OK);
    assert(reg.used_len[0] == 95);
    assert(corepdf_font_clear_used(&reg) == COREPDF_OK);
    assert(reg.used_len[0] == 0);
    assert(corepdf_font_face_count(&reg) == 1);

    assert(corepdf_font_track_text(&reg, "LiberationSans-Regular", "AH-") ==
           COREPDF_OK);

    /* Embed emit: full Type0/CIDFontType2 chain (Blood behaviour). */
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20 | COREPDF_MODE_EMBED_FONTS);
    corepdf_font_res_t *res = NULL;
    size_t n_res = 0;
    assert(corepdf_emit_fonts(&doc, &reg,
                              COREPDF_MODE_PDF20 | COREPDF_MODE_EMBED_FONTS, &res,
                              &n_res) == COREPDF_OK);
    assert(n_res == 1 && res != NULL);
    assert(strcmp(res[0].name, "F1") == 0);
    assert(doc.n_objects == 6);
    const corepdf_obj_t *type0 = doc_find_obj(&doc, res[0].obj);
    assert(type0 != NULL);
    assert(strstr(type0->dict, "/Subtype /Type0") != NULL);
    assert(doc_any_dict_contains(&doc, "/Subtype /CIDFontType2"));
    assert(doc_any_dict_contains(&doc, "/Subtype /FontDescriptor"));
    assert(doc_any_dict_contains(&doc, "/FontFile2"));
    assert(doc_any_dict_contains(&doc, "/Identity-H"));
    assert(doc_any_dict_contains(&doc, "/Length1 139512"));
    assert(doc_any_dict_contains(&doc, "/Filter /FlateDecode"));
    assert(doc_any_dict_contains(&doc, "/DW 365"));
    assert(doc_any_dict_contains(&doc, "45 [333]"));
    assert(doc_any_dict_contains(&doc, "65 [667]"));
    assert(doc_any_dict_contains(&doc, "72 [722]"));
    assert(doc_any_dict_contains(&doc, "/BaseFont /LiberationSans-Regular"));

    const corepdf_obj_t *fontfile = NULL;
    for (size_t i = 0; i < doc.n_objects; i++) {
        if (doc.objects[i].dict != NULL &&
            strstr(doc.objects[i].dict, "/Length1") != NULL) {
            fontfile = &doc.objects[i];
        }
    }
    assert(fontfile != NULL && fontfile->stream_len > 0);
    assert(fontfile->stream[0] == 0x78);
    unsigned char *inflated = (unsigned char *)malloc(139512);
    assert(inflated != NULL);
    uLongf inflated_len = (uLongf)139512;
    assert(uncompress(inflated, &inflated_len, fontfile->stream,
                      (uLong)fontfile->stream_len) == Z_OK);
    assert(inflated_len == (uLongf)139512);
    assert(inflated[0] == 0 && inflated[1] == 1);
    free(inflated);

    const corepdf_obj_t *tounicode =
        doc_find_stream_containing(&doc, "beginbfchar");
    assert(tounicode != NULL);
    assert(bytes_contain(tounicode->stream, tounicode->stream_len, "<0041> <0041>"));
    assert(bytes_contain(tounicode->stream, tounicode->stream_len, "<0020> <0020>") ==
           false);

    const corepdf_obj_t *cidmap = NULL;
    for (size_t i = 0; i < doc.n_objects; i++) {
        if (doc.objects[i].is_stream && doc.objects[i].compress &&
            doc.objects[i].stream_len == 256) {
            cidmap = &doc.objects[i];
        }
    }
    assert(cidmap != NULL);
    assert(cidmap->stream[2 * 65] == 0 && cidmap->stream[2 * 65 + 1] == 36);
    assert(cidmap->stream[2 * 45 + 1] != 0);
    assert(cidmap->stream[2 * 72 + 1] != 0);

    corepdf_buf_t pdf;
    corepdf_buf_init(&pdf);
    assert(corepdf_doc_build_pdf(&doc, &pdf) == COREPDF_OK);
    assert(bytes_contain(pdf.data, pdf.len, "/FontFile2"));
    assert(bytes_contain(pdf.data, pdf.len, "/Length1 139512"));
    assert(bytes_contain(pdf.data, pdf.len, "%%EOF"));
    corepdf_buf_free(&pdf);

    unsigned char *compressed_ptr = reg.compressed[0];
    unsigned char *cidmap_ptr = reg.cidmaps[0];
    assert(compressed_ptr != NULL && reg.compressed_len[0] > 0);
    assert(cidmap_ptr != NULL && reg.cidmaps_len[0] == 256);
    corepdf_font_res_free_vec(res, n_res);
    res = NULL;
    corepdf_doc_free(&doc);

    /* clear_used resets usage only; caches (and pointers) persist. */
    assert(corepdf_font_clear_used(&reg) == COREPDF_OK);
    assert(reg.used_len[0] == 0);
    assert(reg.compressed[0] == compressed_ptr);
    assert(reg.cidmaps[0] == cidmap_ptr);
    assert(corepdf_font_track_text(&reg, "Helvetica", "Z") == COREPDF_OK);
    assert(reg.used_len[0] == 1);
    assert(corepdf_font_clear_used(&reg) == COREPDF_OK);
    assert(reg.used_len[0] == 0);
    assert(reg.compressed[0] == compressed_ptr);

    /* Second embed reuses the same cache buffers. */
    assert(corepdf_font_track_text(&reg, "LiberationSans-Regular", "AH-") ==
           COREPDF_OK);
    corepdf_doc_t doc2;
    corepdf_doc_init(&doc2, COREPDF_MODE_PDF20 | COREPDF_MODE_EMBED_FONTS);
    assert(corepdf_emit_fonts(&doc2, &reg,
                              COREPDF_MODE_PDF20 | COREPDF_MODE_EMBED_FONTS, &res,
                              &n_res) == COREPDF_OK);
    assert(n_res == 1 && doc2.n_objects == 6);
    assert(reg.compressed[0] == compressed_ptr);
    assert(reg.cidmaps[0] == cidmap_ptr);
    corepdf_font_res_free_vec(res, n_res);
    res = NULL;
    corepdf_doc_free(&doc2);

    /* B3/B4: a codepoint above the cached coverage (max 'H' -> 256-byte
     * map) regenerates the CIDToGIDMap trimmed to the new max
     * (U+0100 -> 514 bytes, new buffer); afterwards a smaller max reuses
     * the grown cache with pointer and length unchanged. */
    {
        const char hi_cp[] = {(char)0xC4, (char)0x80, 0}; /* U+0100 */
        assert(corepdf_font_track_text(&reg, "LiberationSans-Regular", hi_cp) ==
               COREPDF_OK);
        corepdf_doc_t doc2b;
        corepdf_doc_init(&doc2b, COREPDF_MODE_PDF20 | COREPDF_MODE_EMBED_FONTS);
        assert(corepdf_emit_fonts(&doc2b, &reg,
                                  COREPDF_MODE_PDF20 | COREPDF_MODE_EMBED_FONTS, &res,
                                  &n_res) == COREPDF_OK);
        assert(n_res == 1 && doc2b.n_objects == 6);
        assert(reg.cidmaps_len[0] == 514);
        assert(reg.cidmaps[0] != cidmap_ptr);
        assert(reg.compressed[0] == compressed_ptr);
        unsigned char *grown_cidmap_ptr = reg.cidmaps[0];
        corepdf_font_res_free_vec(res, n_res);
        res = NULL;
        corepdf_doc_free(&doc2b);

        assert(corepdf_font_clear_used(&reg) == COREPDF_OK);
        assert(corepdf_font_track_text(&reg, "Helvetica", "Z") == COREPDF_OK);
        corepdf_doc_t doc2c;
        corepdf_doc_init(&doc2c, COREPDF_MODE_PDF20 | COREPDF_MODE_EMBED_FONTS);
        assert(corepdf_emit_fonts(&doc2c, &reg,
                                  COREPDF_MODE_PDF20 | COREPDF_MODE_EMBED_FONTS, &res,
                                  &n_res) == COREPDF_OK);
        assert(n_res == 1 && doc2c.n_objects == 6);
        assert(reg.cidmaps[0] == grown_cidmap_ptr);
        assert(reg.cidmaps_len[0] == 514);
        corepdf_font_res_free_vec(res, n_res);
        res = NULL;
        corepdf_doc_free(&doc2c);
        assert(corepdf_font_clear_used(&reg) == COREPDF_OK);
        assert(reg.used_len[0] == 0);
    }

    /* Non-embed: simple Type1 placeholder, no FontFile2 (Blood). */
    corepdf_doc_t doc3;
    corepdf_doc_init(&doc3, COREPDF_MODE_PDF20);
    assert(corepdf_emit_fonts(&doc3, &reg, COREPDF_MODE_PDF20, &res, &n_res) ==
           COREPDF_OK);
    assert(n_res == 1 && doc3.n_objects == 1);
    assert(strcmp(res[0].name, "F1") == 0);
    assert(strstr(doc3.objects[0].dict, "/Subtype /Type1") != NULL);
    assert(strstr(doc3.objects[0].dict, "/BaseFont /Helvetica") != NULL);
    assert(!doc_any_dict_contains(&doc3, "/FontFile2"));
    assert(res[0].obj == doc3.objects[0].id);
    corepdf_font_res_free_vec(res, n_res);
    res = NULL;
    corepdf_doc_free(&doc3);

    /* Empty registry fallback: Type1 Helvetica F1 even in embed mode. */
    corepdf_font_registry_t empty_reg;
    corepdf_font_registry_init(&empty_reg);
    corepdf_doc_t doc4;
    corepdf_doc_init(&doc4, COREPDF_MODE_PDF20 | COREPDF_MODE_EMBED_FONTS);
    assert(corepdf_emit_fonts(&doc4, &empty_reg,
                              COREPDF_MODE_PDF20 | COREPDF_MODE_EMBED_FONTS, &res,
                              &n_res) == COREPDF_OK);
    assert(n_res == 1 && doc4.n_objects == 1);
    assert(strcmp(res[0].name, "F1") == 0);
    assert(strstr(doc4.objects[0].dict, "/BaseFont /Helvetica") != NULL);
    corepdf_font_res_free_vec(res, n_res);
    res = NULL;
    corepdf_doc_free(&doc4);
    corepdf_font_registry_free(&empty_reg);

    /* register_face ownership: success moves (caller zeroed), failure
     * leaves the face with the caller. */
    corepdf_font_face_t face2;
    memset(&face2, 0, sizeof(face2));
    assert(corepdf_font_from_path(&face2, "LiberationSans-Bold", PATH_SANS_BOLD) ==
           COREPDF_OK);
    uint64_t idx2 = 999;
    assert(corepdf_font_register_face(NULL, &face2, &idx2) == COREPDF_ERR_INVALID);
    assert(face2.name != NULL);
    assert(corepdf_font_register_face(&reg, NULL, &idx2) == COREPDF_ERR_INVALID);
    assert(corepdf_font_register_face(&reg, &face2, &idx2) == COREPDF_OK);
    assert(idx2 == 1);
    assert(face2.name == NULL);
    assert(corepdf_font_face_count(&reg) == 2);
    assert(res_name_is(&reg, "LiberationSans-Bold", "F2"));
    assert(res_name_is(&reg, "F2", "F2"));
    assert(res_name_is(&reg, "Helvetica-Bold", "F2"));

    corepdf_font_face_t face3;
    memset(&face3, 0, sizeof(face3));
    assert(corepdf_font_from_path(&face3, "LiberationSerif-Regular", PATH_SERIF_REG) ==
           COREPDF_OK);
    assert(corepdf_font_register_face(NULL, &face3, &idx2) == COREPDF_ERR_INVALID);
    assert(face3.name != NULL);
    corepdf_font_face_free(&face3);

    corepdf_font_registry_free(&reg);
}

int main(void) {
    test_liberation_mapping();
    test_invalid_args();
    test_register_standard_reuse();
    test_track_text_hash_set();
    test_registry_and_emit();
    size_t orig_len = 0;
    unsigned char *orig = read_all(PATH_SANS_REG, &orig_len);
    assert(orig_len == 139512);
    test_robustness(orig, orig_len);
    free(orig);
    return 0;
}
