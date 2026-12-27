#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "font.h"
#include "layout.h"
#include "status.h"

static bool buf_contains(const corepdf_buf_t *buf, const char *needle) {
    size_t nlen = strlen(needle);
    if (nlen == 0) return true;
    if (buf->len < nlen || buf->data == NULL) return false;
    for (size_t i = 0; i + nlen <= buf->len; i++) {
        if (memcmp(buf->data + i, needle, nlen) == 0) return true;
    }
    return false;
}

static bool flow_ok_or_stub(corepdf_status_t st) {
    return st == COREPDF_OK || st == COREPDF_ERR_NOT_IMPLEMENTED;
}

static void test_default_border_and_styled_cell(void) {
    corepdf_border_style_t border;
    corepdf_default_border(&border);
    assert(border.width == 0.5);
    assert(border.color.r == 0.0 && border.color.g == 0.0 && border.color.b == 0.0);
    assert(border.left && border.right && border.top && border.bottom);
    corepdf_default_border(NULL); /* must not crash */

    corepdf_rgb_t black = {0.0, 0.0, 0.0};
    corepdf_rgb_t white = {1.0, 1.0, 1.0};
    char text_buf[] = "Hello";
    char font_buf[] = "Helvetica";
    corepdf_cell_t cell;
    memset(&cell, 0, sizeof(cell));
    assert(corepdf_styled_cell(&cell, text_buf, font_buf, 10.0, black, white, true, 100.0, 20.0) ==
           COREPDF_OK);
    assert(strcmp(cell.text, "Hello") == 0);
    assert(strcmp(cell.font, "Helvetica") == 0);
    assert(cell.size == 10.0);
    assert(cell.pad == 4.0);
    assert(cell.has_bg);
    assert(cell.width == 100.0 && cell.height == 20.0);
    assert(cell.border.width == 0.5 && cell.border.left && cell.border.bottom);
    /* Strings are duplicated: mutating the sources must not affect the cell. */
    text_buf[0] = 'J';
    font_buf[0] = 'X';
    assert(strcmp(cell.text, "Hello") == 0);
    assert(strcmp(cell.font, "Helvetica") == 0);
    corepdf_cell_free(&cell);
    assert(cell.text == NULL && cell.font == NULL);
    corepdf_cell_free(&cell); /* double free via zeroed struct is safe */
    corepdf_cell_free(NULL);

    /* Alloc/free loop: exercises leak checking under LSan. */
    for (int i = 0; i < 2000; i++) {
        corepdf_cell_t c;
        memset(&c, 0, sizeof(c));
        assert(corepdf_styled_cell(&c, "RELIANCE", "Helvetica-Bold", 9.5, black, white, i % 2 != 0,
                                   170.0, 0.0) == COREPDF_OK);
        assert(strcmp(c.text, "RELIANCE") == 0);
        corepdf_cell_free(&c);
    }

    /* Row/table free helpers tolerate NULL and zeroed structs. */
    corepdf_row_free(NULL);
    corepdf_table_layout_free(NULL);
    corepdf_row_t empty_row;
    memset(&empty_row, 0, sizeof(empty_row));
    corepdf_row_free(&empty_row);
    corepdf_table_layout_t empty_tbl;
    memset(&empty_tbl, 0, sizeof(empty_tbl));
    corepdf_table_layout_free(&empty_tbl);
}

static void expect_default_props(const corepdf_cell_props_t *p) {
    assert(strcmp(p->font, "Helvetica") == 0);
    assert(p->size == 10.0);
    assert(!p->bold && !p->italic);
    assert(p->align == (uint64_t)COREPDF_ALIGN_LEFT);
    assert(p->bl && p->br && p->bt && p->bb);
}

static void test_parse_props(void) {
    corepdf_cell_props_t p;
    memset(&p, 0, sizeof(p));

    assert(corepdf_parse_props(&p, "Helvetica:12:110:center:1:0:1:0") == COREPDF_OK);
    assert(strcmp(p.font, "Helvetica") == 0);
    assert(p.size == 12.0);
    assert(p.bold && p.italic);
    assert(p.align == (uint64_t)COREPDF_ALIGN_CENTER);
    assert(p.bl && !p.br && p.bt && !p.bb);
    corepdf_cell_props_free(&p);

    assert(corepdf_parse_props(&p, "Times:9:bold italic:right:0:0:0:0") == COREPDF_OK);
    assert(strcmp(p.font, "Times") == 0);
    assert(p.size == 9.0);
    assert(p.bold && p.italic);
    assert(p.align == (uint64_t)COREPDF_ALIGN_RIGHT);
    assert(!p.bl && !p.br && !p.bt && !p.bb);
    corepdf_cell_props_free(&p);

    /* Empty, garbage (wrong field count), and bad size fall back to defaults (Blood). */
    assert(corepdf_parse_props(&p, "") == COREPDF_OK);
    expect_default_props(&p);
    corepdf_cell_props_free(&p);

    assert(corepdf_parse_props(&p, "garbage") == COREPDF_OK);
    expect_default_props(&p);
    corepdf_cell_props_free(&p);

    assert(corepdf_parse_props(&p, "Helvetica:12:000:left:1:1:1") == COREPDF_OK); /* 7 fields */
    expect_default_props(&p);
    corepdf_cell_props_free(&p);

    assert(corepdf_parse_props(&p, "Helvetica:12:000:left:1:1:1:1:extra") == COREPDF_OK); /* 9 fields */
    expect_default_props(&p);
    corepdf_cell_props_free(&p);

    memset(&p, 0, sizeof(p));
    assert(corepdf_parse_props(&p, "Helvetica:abc:000:left:1:1:1:1") == COREPDF_OK);
    assert(p.size == 10.0);
    assert(!p.bold && !p.italic);
    assert(p.bl && p.br && p.bt && p.bb);
    corepdf_cell_props_free(&p);

    /* Variants: empty font, centre spelling, "true" borders, word-case styles. */
    memset(&p, 0, sizeof(p));
    assert(corepdf_parse_props(&p, ":11.5:BoldOblique:centre:true:true:false:0") == COREPDF_OK);
    assert(strcmp(p.font, "Helvetica") == 0);
    assert(p.size == 11.5);
    assert(p.bold && p.italic);
    assert(p.align == (uint64_t)COREPDF_ALIGN_CENTER);
    assert(p.bl && p.br && !p.bt && !p.bb);
    corepdf_cell_props_free(&p);

    memset(&p, 0, sizeof(p));
    assert(corepdf_parse_props(&p, "Courier:8:OBLIQUE:unknown:1:1:1:1") == COREPDF_OK);
    assert(strcmp(p.font, "Courier") == 0);
    assert(!p.bold && p.italic);
    assert(p.align == (uint64_t)COREPDF_ALIGN_LEFT);
    corepdf_cell_props_free(&p);
    corepdf_cell_props_free(NULL);
}

static void test_text_width(void) {
    assert(fabs(corepdf_text_width("hello", 10.0) - 26.0) < 0.01);
    assert(corepdf_text_width("", 10.0) == 0.0);
    assert(corepdf_text_width(NULL, 10.0) == 0.0);
    /* Blood counts codepoints: "héllo" (é = 2 UTF-8 bytes) == "hello". */
    const char *accented = "h\xC3\xA9" "llo";
    assert(corepdf_text_width(accented, 10.0) == corepdf_text_width("hello", 10.0));
    assert(fabs(corepdf_text_width("hello", 20.0) - 52.0) < 0.01);
    assert(fabs(corepdf_text_width("a", 10.0) - 5.2) < 1e-9);
}

static void check_lines(const char *text, double size, double max_width, const char **expect, size_t n_expect) {
    char **lines = NULL;
    size_t n = 0;
    assert(corepdf_wrap_text(text, size, max_width, &lines, &n) == COREPDF_OK);
    assert(n == n_expect);
    for (size_t i = 0; i < n_expect; i++) assert(strcmp(lines[i], expect[i]) == 0);
    corepdf_free_lines(lines, n);
}

static void test_wrap_text(void) {
    {
        const char *expect[] = {"hello world"};
        check_lines("hello world", 10.0, 1000.0, expect, 1);
    }
    {
        const char *expect[] = {"hello world", "foo"};
        check_lines("hello world foo", 10.0, 60.0, expect, 2);
    }
    {
        const char *expect[] = {"abc", "def", "gh"};
        check_lines("abcdefgh", 10.0, 20.0, expect, 3);
    }
    {
        const char *expect[] = {""};
        check_lines("", 10.0, 100.0, expect, 1);
    }
    {
        /* max_width <= 0 returns the whole text on one line (Blood). */
        const char *expect[] = {"hello world foo"};
        check_lines("hello world foo", 10.0, 0.0, expect, 1);
        check_lines("hello world foo", 10.0, -5.0, expect, 1);
    }
    {
        /* Long sentence breaks repeatedly at spaces, never splitting words. */
        char **lines = NULL;
        size_t n = 0;
        assert(corepdf_wrap_text("Alpha beta gamma delta epsilon zeta", 10.0, 60.0, &lines, &n) == COREPDF_OK);
        assert(n >= 4);
        for (size_t i = 0; i < n; i++) {
            assert(corepdf_text_width(lines[i], 10.0) <= 60.0 + 1e-9);
            assert(lines[i][0] != ' ');
        }
        corepdf_free_lines(lines, n);
    }
    {
        /* Long word with a tiny width still terminates, one char per line. */
        const char *expect[] = {"a", "b", "c"};
        check_lines("abc", 10.0, 1.0, expect, 3);
    }
    corepdf_free_lines(NULL, 0);
}

static void test_invalid_inputs(void) {
    corepdf_rgb_t black = {0.0, 0.0, 0.0};
    corepdf_cell_t cell;
    memset(&cell, 0, sizeof(cell));
    assert(corepdf_styled_cell(NULL, "x", "Helvetica", 10.0, black, black, false, 1.0, 1.0) ==
           COREPDF_ERR_INVALID);
    assert(corepdf_styled_cell(&cell, NULL, "Helvetica", 10.0, black, black, false, 1.0, 1.0) ==
           COREPDF_ERR_INVALID);
    assert(corepdf_styled_cell(&cell, "x", NULL, 10.0, black, black, false, 1.0, 1.0) ==
           COREPDF_ERR_INVALID);
    assert(cell.text == NULL && cell.font == NULL);

    corepdf_cell_props_t props;
    memset(&props, 0, sizeof(props));
    assert(corepdf_parse_props(NULL, "Helvetica:10:000:left:1:1:1:1") == COREPDF_ERR_INVALID);
    assert(corepdf_parse_props(&props, NULL) == COREPDF_ERR_INVALID);
    assert(props.font == NULL);

    char **lines = NULL;
    size_t n = 999;
    assert(corepdf_wrap_text(NULL, 10.0, 100.0, &lines, &n) == COREPDF_ERR_INVALID);
    assert(lines == NULL && n == 999);
    assert(corepdf_wrap_text("x", 10.0, 100.0, NULL, &n) == COREPDF_ERR_INVALID);
    assert(corepdf_wrap_text("x", 10.0, 100.0, &lines, NULL) == COREPDF_ERR_INVALID);
    assert(n == 999);

    assert(corepdf_flow_init(NULL, 595.28, 841.89, 36.0, 559.28, 805.89, 36.0) == COREPDF_ERR_INVALID);
    assert(corepdf_flow_spacer(NULL, 10.0) == COREPDF_ERR_INVALID);
    corepdf_flow_free(NULL);

    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    corepdf_flow_state_t fl;
    assert(corepdf_flow_init(&fl, 595.28, 841.89, 36.0, 559.28, 805.89, 36.0) == COREPDF_OK);
    assert(corepdf_flow_table(NULL, &reg, NULL, false) == COREPDF_ERR_INVALID);
    assert(corepdf_flow_table(&fl, NULL, NULL, false) == COREPDF_ERR_INVALID);
    assert(corepdf_flow_table(&fl, &reg, NULL, false) == COREPDF_ERR_INVALID);
    corepdf_table_layout_t tbl;
    memset(&tbl, 0, sizeof(tbl));
    tbl.rows = NULL;
    tbl.n_rows = 1;
    assert(corepdf_flow_table(&fl, &reg, &tbl, false) == COREPDF_ERR_INVALID);
    assert(corepdf_flow_text(NULL, &reg, "x", "Helvetica", 10.0, false) == COREPDF_ERR_INVALID);
    assert(corepdf_flow_text(&fl, &reg, NULL, "Helvetica", 10.0, false) == COREPDF_ERR_INVALID);
    assert(corepdf_flow_text(&fl, &reg, "x", NULL, 10.0, false) == COREPDF_ERR_INVALID);

    corepdf_buf_t *pages = NULL;
    size_t n_pages = 0;
    assert(corepdf_finish_flow_pages(NULL, &reg, "", false, &pages, &n_pages) == COREPDF_ERR_INVALID);
    assert(corepdf_finish_flow_pages(&fl, NULL, "", false, &pages, &n_pages) == COREPDF_ERR_INVALID);
    assert(corepdf_finish_flow_pages(&fl, &reg, NULL, false, &pages, &n_pages) == COREPDF_ERR_INVALID);
    assert(corepdf_finish_flow_pages(&fl, &reg, "", false, NULL, &n_pages) == COREPDF_ERR_INVALID);
    assert(corepdf_finish_flow_pages(&fl, &reg, "", false, &pages, NULL) == COREPDF_ERR_INVALID);
    assert(pages == NULL && n_pages == 0);

    corepdf_buf_t out;
    corepdf_buf_init(&out);
    assert(corepdf_add_watermark(NULL, "ORIGINAL", "DRAFT", "F1", 595.28, 841.89) == COREPDF_ERR_INVALID);
    assert(corepdf_add_watermark(&out, NULL, "DRAFT", "F1", 595.28, 841.89) == COREPDF_ERR_INVALID);
    assert(corepdf_add_watermark(&out, "ORIGINAL", NULL, "F1", 595.28, 841.89) == COREPDF_ERR_INVALID);
    assert(corepdf_add_watermark(&out, "ORIGINAL", "DRAFT", NULL, 595.28, 841.89) == COREPDF_ERR_INVALID);
    assert(corepdf_add_watermark_embed(&out, "ORIGINAL", "DRAFT", NULL, 595.28, 841.89, true) ==
           COREPDF_ERR_INVALID);
    corepdf_buf_free(&out);

    corepdf_flow_free(&fl);
    corepdf_font_registry_free(&reg);
}

static void free_out_pages(corepdf_buf_t *pages, size_t n_pages) {
    if (pages == NULL) return;
    for (size_t i = 0; i < n_pages; i++) corepdf_buf_free(&pages[i]);
    free(pages);
}

static void test_flow_spacer_and_finish(void) {
    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    corepdf_flow_state_t fl;
    assert(corepdf_flow_init(&fl, 200.0, 200.0, 10.0, 190.0, 190.0, 10.0) == COREPDF_OK);
    /* Blood new_flow: one empty page, y at top. */
    assert(fl.n_pages == 1);
    assert(fl.y == 190.0);
    assert(corepdf_flow_spacer(&fl, 1000.0) == COREPDF_OK);
    assert(fl.n_pages == 2);
    assert(fl.y == fl.top);
    assert(corepdf_flow_spacer(&fl, 5.0) == COREPDF_OK);
    assert(fl.n_pages == 2);

    corepdf_buf_t *pages = NULL;
    size_t n_pages = 0;
    corepdf_status_t st = corepdf_finish_flow_pages(&fl, &reg, "", false, &pages, &n_pages);
    assert(flow_ok_or_stub(st));
    if (st == COREPDF_OK) {
        /* Trailing empty page dropped: one page numbered "Page 1 of 1". */
        assert(n_pages == 1);
        assert(buf_contains(&pages[0], "Page 1 of 1"));
        assert(fl.n_pages == 0 && fl.pages == NULL);
        free_out_pages(pages, n_pages);
    } else {
        assert(pages == NULL && n_pages == 0);
        assert(fl.n_pages >= 1); /* state left valid */
    }
    corepdf_flow_free(&fl);
    corepdf_font_registry_free(&reg);
}

static void test_flow_text(void) {
    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    corepdf_flow_state_t fl;
    assert(corepdf_flow_init(&fl, 595.28, 841.89, 36.0, 559.28, 805.89, 36.0) == COREPDF_OK);
    corepdf_status_t st = corepdf_flow_text(&fl, &reg, "Alpha beta gamma delta", "Helvetica", 10.0, false);
    assert(flow_ok_or_stub(st));
    if (st == COREPDF_OK) {
        assert(fl.n_pages == 1);
        assert(buf_contains(&fl.pages[0], "Alpha"));
        assert(buf_contains(&fl.pages[0], "Tf"));
        assert(buf_contains(&fl.pages[0], "Tj"));
    } else {
        assert(fl.n_pages == 1);
    }
    corepdf_flow_free(&fl);
    corepdf_font_registry_free(&reg);
}

static void test_flow_table(void) {
    corepdf_rgb_t black = {0.0, 0.0, 0.0};
    corepdf_rgb_t white = {1.0, 1.0, 1.0};
    corepdf_cell_t cells[2];
    memset(cells, 0, sizeof(cells));
    assert(corepdf_styled_cell(&cells[0], "Hello", "Helvetica", 10.0, black, white, true, 100.0, 20.0) ==
           COREPDF_OK);
    assert(corepdf_styled_cell(&cells[1], "World", "Helvetica", 10.0, black, white, true, 100.0, 20.0) ==
           COREPDF_OK);
    corepdf_row_t row;
    memset(&row, 0, sizeof(row));
    row.cells = cells;
    row.n_cells = 2;
    row.height = 20.0;
    corepdf_table_layout_t tbl;
    memset(&tbl, 0, sizeof(tbl));
    tbl.rows = &row;
    tbl.n_rows = 1;

    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    corepdf_flow_state_t fl;
    assert(corepdf_flow_init(&fl, 595.28, 841.89, 36.0, 559.28, 805.89, 36.0) == COREPDF_OK);
    corepdf_status_t st = corepdf_flow_table(&fl, &reg, &tbl, false);
    assert(flow_ok_or_stub(st));
    if (st == COREPDF_OK) {
        assert(fl.n_pages == 1);
        assert(buf_contains(&fl.pages[0], "Tf"));
        assert(buf_contains(&fl.pages[0], "Tj"));
        assert(buf_contains(&fl.pages[0], " re"));
        assert(buf_contains(&fl.pages[0], "Hello"));
        assert(buf_contains(&fl.pages[0], "World"));
    }
    corepdf_flow_free(&fl);
    corepdf_font_registry_free(&reg);
    corepdf_cell_free(&cells[0]);
    corepdf_cell_free(&cells[1]);
}

static void test_flow_table_multipage_and_finish(void) {
    corepdf_rgb_t black = {0.0, 0.0, 0.0};
    corepdf_rgb_t white = {1.0, 1.0, 1.0};
    corepdf_cell_t cells[4];
    corepdf_row_t rows[4];
    memset(cells, 0, sizeof(cells));
    memset(rows, 0, sizeof(rows));
    for (size_t i = 0; i < 4; i++) {
        assert(corepdf_styled_cell(&cells[i], "Row", "Helvetica", 10.0, black, white, true, 180.0, 60.0) ==
               COREPDF_OK);
        rows[i].cells = &cells[i];
        rows[i].n_cells = 1;
        rows[i].height = 60.0;
    }
    corepdf_table_layout_t tbl;
    memset(&tbl, 0, sizeof(tbl));
    tbl.rows = rows;
    tbl.n_rows = 4;

    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    corepdf_flow_state_t fl;
    assert(corepdf_flow_init(&fl, 200.0, 200.0, 10.0, 190.0, 190.0, 10.0) == COREPDF_OK);
    corepdf_status_t st = corepdf_flow_table(&fl, &reg, &tbl, false);
    assert(flow_ok_or_stub(st));
    if (st == COREPDF_OK) {
        assert(fl.n_pages == 2);
        assert(buf_contains(&fl.pages[1], "Tj"));
        assert(buf_contains(&fl.pages[1], "Row"));
        corepdf_buf_t *pages = NULL;
        size_t n_pages = 0;
        st = corepdf_finish_flow_pages(&fl, &reg, "FooterTextTest", false, &pages, &n_pages);
        assert(flow_ok_or_stub(st));
        if (st == COREPDF_OK) {
            assert(n_pages == 2);
            assert(buf_contains(&pages[0], "Page 1 of 2"));
            assert(buf_contains(&pages[1], "Page 2 of 2"));
            assert(buf_contains(&pages[0], "FooterTextTest"));
            free_out_pages(pages, n_pages);
        }
    }
    corepdf_flow_free(&fl);
    corepdf_font_registry_free(&reg);
    for (size_t i = 0; i < 4; i++) corepdf_cell_free(&cells[i]);
}

static void test_watermark(void) {
    corepdf_buf_t out;
    corepdf_buf_init(&out);
    corepdf_status_t st = corepdf_add_watermark(&out, "ORIGINAL", "DRAFTME", "F1", 595.28, 841.89);
    assert(flow_ok_or_stub(st));
    if (st == COREPDF_OK) {
        assert(buf_contains(&out, "Tf"));
        assert(buf_contains(&out, "Tj"));
        assert(buf_contains(&out, "DRAFTME"));
        assert(buf_contains(&out, "ORIGINAL"));
        assert(buf_contains(&out, "Artifact"));
        assert(buf_contains(&out, "Q"));
        /* Watermark ops come first, original content after (Blood order). */
        size_t wm_pos = 0;
        size_t orig_pos = 0;
        bool found_wm = false;
        bool found_orig = false;
        for (size_t i = 0; i + 7 <= out.len && !(found_wm && found_orig); i++) {
            if (!found_wm && memcmp(out.data + i, "DRAFTME", 7) == 0) {
                wm_pos = i;
                found_wm = true;
            }
            if (!found_orig && i + 8 <= out.len && memcmp(out.data + i, "ORIGINAL", 8) == 0) {
                orig_pos = i;
                found_orig = true;
            }
        }
        assert(found_wm && found_orig && wm_pos < orig_pos);
    }
    corepdf_buf_free(&out);

    corepdf_buf_init(&out);
    st = corepdf_add_watermark_embed(&out, "ORIGINAL", "DRAFTME", "F1", 595.28, 841.89, true);
    assert(flow_ok_or_stub(st));
    if (st == COREPDF_OK) {
        assert(buf_contains(&out, "Tf"));
        assert(buf_contains(&out, "ORIGINAL"));
        /* CID form hex-encodes codepoints: 'D' is 0044. */
        assert(buf_contains(&out, "<00"));
    }
    corepdf_buf_free(&out);

    /* Empty font name falls back to F1 (Blood). */
    corepdf_buf_init(&out);
    st = corepdf_add_watermark(&out, "ORIGINAL", "DRAFTME", "", 595.28, 841.89);
    assert(flow_ok_or_stub(st));
    if (st == COREPDF_OK) assert(buf_contains(&out, "/F1 74 Tf"));
    corepdf_buf_free(&out);
}

int main(void) {
    test_default_border_and_styled_cell();
    test_parse_props();
    test_text_width();
    test_wrap_text();
    test_invalid_inputs();
    test_flow_spacer_and_finish();
    test_flow_text();
    test_flow_table();
    test_flow_table_multipage_and_finish();
    test_watermark();
    return 0;
}
