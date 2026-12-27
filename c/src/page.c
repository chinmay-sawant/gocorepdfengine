#include "page.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "write.h"

/* Each builder appends straight to the caller's buf after one reserve
 * sized for the whole dict, so a page costs no temporary buffer, no
 * doubling regrowth, and no final copy. Integer fields go through the
 * manual decimal writers below instead of push_fmt (two vsnprintf
 * passes per call). On any error buf->len is restored to its entry
 * value, which keeps the old untouched-on-error behaviour. */

static size_t sat_add(size_t a, size_t b) {
    return (b > SIZE_MAX - a) ? SIZE_MAX : a + b;
}

static corepdf_status_t push_u64(corepdf_buf_t *buf, uint64_t v) {
    char rev[20];
    size_t n = 0;
    do {
        rev[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0);
    corepdf_status_t st = corepdf_buf_reserve(buf, n);
    if (st != COREPDF_OK) return st;
    for (size_t i = 0; i < n; i++) {
        buf->data[buf->len + i] = (unsigned char)rev[n - 1 - i];
    }
    buf->len += n;
    return COREPDF_OK;
}

static corepdf_status_t push_i64(corepdf_buf_t *buf, int64_t v) {
    if (v >= 0) return push_u64(buf, (uint64_t)v);
    corepdf_status_t st = corepdf_buf_push_byte(buf, (unsigned char)'-');
    if (st != COREPDF_OK) return st;
    return push_u64(buf, (uint64_t)(-(v + 1)) + 1u);
}

/* Append " <id> 0 R". */
static corepdf_status_t push_ref_tail(corepdf_buf_t *buf, uint64_t id) {
    corepdf_status_t st = corepdf_buf_push_byte(buf, (unsigned char)' ');
    if (st == COREPDF_OK) st = push_u64(buf, id);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(buf, " 0 R");
    return st;
}

corepdf_status_t corepdf_push_page_dict(corepdf_buf_t *buf,
                                        const corepdf_page_spec_t *spec,
                                        uint64_t pages_id, uint64_t content_id) {
    if (buf == NULL || spec == NULL) return COREPDF_ERR_INVALID;
    if (spec->n_fonts > 0 && spec->fonts == NULL) return COREPDF_ERR_INVALID;
    if (spec->n_images > 0 && spec->images == NULL) return COREPDF_ERR_INVALID;
    if (spec->n_annots > 0 && spec->annots == NULL) return COREPDF_ERR_INVALID;
    for (size_t i = 0; i < spec->n_fonts; i++) {
        if (spec->fonts[i].name == NULL) return COREPDF_ERR_INVALID;
    }
    for (size_t i = 0; i < spec->n_images; i++) {
        if (spec->images[i].name == NULL) return COREPDF_ERR_INVALID;
    }

    size_t saved_len = buf->len;
    /* Reserve hint: worst-case ids and fmt_num output fit in the base;
     * names, colorspace_extra and annots add their own share. */
    size_t est = 256;
    if (spec->colorspace_extra != NULL) {
        est = sat_add(est, sat_add(strlen(spec->colorspace_extra), 1));
    }
    for (size_t i = 0; i < spec->n_fonts; i++) {
        est = sat_add(est, sat_add(strlen(spec->fonts[i].name), 24));
    }
    for (size_t i = 0; i < spec->n_images; i++) {
        est = sat_add(est, sat_add(strlen(spec->images[i].name), 24));
    }
    for (size_t i = 0; i < spec->n_annots; i++) {
        est = sat_add(est, 24);
    }

    corepdf_status_t st = corepdf_buf_reserve(buf, est);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(buf, "/Type /Page /Parent ");
    if (st == COREPDF_OK) st = push_u64(buf, pages_id);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(buf, " 0 R /MediaBox [0 0 ");
    if (st == COREPDF_OK) st = corepdf_push_fmt_num(buf, spec->w);
    if (st == COREPDF_OK) st = corepdf_buf_push_byte(buf, (unsigned char)' ');
    if (st == COREPDF_OK) st = corepdf_push_fmt_num(buf, spec->h);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(buf, "] /Contents ");
    if (st == COREPDF_OK) st = push_u64(buf, content_id);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(buf, " 0 R /Resources <<");
    /* colorspace_extra is documented as may-be-NULL: NULL means empty. */
    if (st == COREPDF_OK && spec->colorspace_extra != NULL &&
        spec->colorspace_extra[0] != '\0') {
        st = corepdf_buf_push_byte(buf, (unsigned char)' ');
        if (st == COREPDF_OK) st = corepdf_buf_push_str(buf, spec->colorspace_extra);
    }
    if (st == COREPDF_OK && spec->n_fonts > 0) {
        st = corepdf_buf_push_str(buf, " /Font <<");
        for (size_t i = 0; st == COREPDF_OK && i < spec->n_fonts; i++) {
            st = corepdf_buf_push_str(buf, " /");
            if (st == COREPDF_OK) st = corepdf_buf_push_str(buf, spec->fonts[i].name);
            if (st == COREPDF_OK) st = push_ref_tail(buf, spec->fonts[i].obj);
        }
        if (st == COREPDF_OK) st = corepdf_buf_push_str(buf, " >>");
    }
    if (st == COREPDF_OK && spec->n_images > 0) {
        st = corepdf_buf_push_str(buf, " /XObject <<");
        for (size_t i = 0; st == COREPDF_OK && i < spec->n_images; i++) {
            st = corepdf_buf_push_str(buf, " /");
            if (st == COREPDF_OK) st = corepdf_buf_push_str(buf, spec->images[i].name);
            if (st == COREPDF_OK) st = push_ref_tail(buf, spec->images[i].obj);
        }
        if (st == COREPDF_OK) st = corepdf_buf_push_str(buf, " >>");
    }
    if (st == COREPDF_OK) st = corepdf_buf_push_str(buf, " >>");
    if (st == COREPDF_OK && spec->struct_parents >= 0) {
        st = corepdf_buf_push_str(buf, " /StructParents ");
        if (st == COREPDF_OK) st = push_i64(buf, spec->struct_parents);
    }
    if (st == COREPDF_OK && spec->tabs_s) st = corepdf_buf_push_str(buf, " /Tabs /S");
    if (st == COREPDF_OK && spec->n_annots > 0) {
        st = corepdf_buf_push_str(buf, " /Annots [");
        for (size_t i = 0; st == COREPDF_OK && i < spec->n_annots; i++) {
            st = push_ref_tail(buf, spec->annots[i]);
        }
        if (st == COREPDF_OK) st = corepdf_buf_push_str(buf, " ]");
    }
    if (st != COREPDF_OK) buf->len = saved_len;
    return st;
}

corepdf_status_t corepdf_push_pages_dict(corepdf_buf_t *buf, const uint64_t *kids,
                                         size_t n_kids) {
    if (buf == NULL) return COREPDF_ERR_INVALID;
    if (kids == NULL && n_kids != 0) return COREPDF_ERR_INVALID;

    size_t saved_len = buf->len;
    size_t est = 64;
    for (size_t i = 0; i < n_kids; i++) {
        est = sat_add(est, 26);
    }
    corepdf_status_t st = corepdf_buf_reserve(buf, est);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(buf, "/Type /Pages /Kids [");
    for (size_t i = 0; st == COREPDF_OK && i < n_kids; i++) {
        st = push_ref_tail(buf, kids[i]);
    }
    if (st == COREPDF_OK) st = corepdf_buf_push_str(buf, " ] /Count ");
    if (st == COREPDF_OK) st = push_u64(buf, (uint64_t)n_kids);
    if (st != COREPDF_OK) buf->len = saved_len;
    return st;
}

corepdf_status_t corepdf_push_catalog_dict(corepdf_buf_t *buf, uint64_t pages_id,
                                           const char *extra) {
    if (buf == NULL || extra == NULL) return COREPDF_ERR_INVALID;

    size_t saved_len = buf->len;
    size_t est = sat_add(48, sat_add(strlen(extra), 1));
    corepdf_status_t st = corepdf_buf_reserve(buf, est);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(buf, "/Type /Catalog /Pages ");
    if (st == COREPDF_OK) st = push_u64(buf, pages_id);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(buf, " 0 R");
    if (st == COREPDF_OK && extra[0] != '\0') {
        st = corepdf_buf_push_byte(buf, (unsigned char)' ');
        if (st == COREPDF_OK) st = corepdf_buf_push_str(buf, extra);
    }
    if (st != COREPDF_OK) buf->len = saved_len;
    return st;
}

corepdf_status_t corepdf_push_info_dict(corepdf_buf_t *buf, const char *title,
                                        const char *author) {
    if (buf == NULL || title == NULL || author == NULL) return COREPDF_ERR_INVALID;

    size_t saved_len = buf->len;
    /* pdf_string can expand a byte to a 4-byte octal escape. */
    size_t est = 128;
    est = sat_add(est, sat_add(strlen(title) * 4, strlen(author) * 4));
    corepdf_status_t st = corepdf_buf_reserve(buf, est);
    if (st == COREPDF_OK && title[0] != '\0') {
        st = corepdf_buf_push_str(buf, "/Title ");
        if (st == COREPDF_OK) st = corepdf_push_pdf_string(buf, title);
        if (st == COREPDF_OK) st = corepdf_buf_push_byte(buf, (unsigned char)' ');
    }
    if (st == COREPDF_OK && author[0] != '\0') {
        st = corepdf_buf_push_str(buf, "/Author ");
        if (st == COREPDF_OK) st = corepdf_push_pdf_string(buf, author);
        if (st == COREPDF_OK) st = corepdf_buf_push_byte(buf, (unsigned char)' ');
    }
    if (st == COREPDF_OK) {
        st = corepdf_buf_push_str(buf, "/Creator (gocorepdfengine) /Producer (gocorepdfengine)");
    }
    if (st != COREPDF_OK) buf->len = saved_len;
    return st;
}
