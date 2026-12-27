#include "color.h"

#include "doc.h"

#include <ctype.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Color + ICC profiles (port of blood/color.blood). Profiles are appended
 * to the caller's buffer; on error the buffer may hold partial bytes only
 * when a single push_bytes into it fails after a fully built temp profile. */

corepdf_rgb_t corepdf_rgb_black(void) { corepdf_rgb_t c = {0.0, 0.0, 0.0}; return c; }
corepdf_rgb_t corepdf_rgb_white(void) { corepdf_rgb_t c = {1.0, 1.0, 1.0}; return c; }

static corepdf_status_t hex_digit_value(unsigned char ch, unsigned int *out_value) {
    if (out_value == NULL) return COREPDF_ERR_INVALID;
    if (ch >= '0' && ch <= '9') {
        *out_value = (unsigned int)(ch - '0');
    } else if (ch >= 'A' && ch <= 'F') {
        *out_value = (unsigned int)(ch - 'A') + 10u;
    } else if (ch >= 'a' && ch <= 'f') {
        *out_value = (unsigned int)(ch - 'a') + 10u;
    } else {
        return COREPDF_ERR_PARSE;
    }
    return COREPDF_OK;
}

corepdf_status_t corepdf_parse_hex(corepdf_rgb_t *out, const char *text) {
    if (out == NULL || text == NULL) return COREPDF_ERR_INVALID;

    /* Mirror Blood parse_hex: trim surrounding whitespace, optional '#',
     * then exactly 3 (expanded) or 6 hex digits. */
    const unsigned char *s = (const unsigned char *)text;
    size_t len = strlen(text);
    while (len != 0 && isspace(s[0]) != 0) {
        s++;
        len--;
    }
    while (len != 0 && isspace(s[len - 1]) != 0) {
        len--;
    }

    size_t start = (len != 0 && s[0] == '#') ? 1u : 0u;
    size_t n = len - start;
    corepdf_rgb_t result;
    if (n == 3) {
        unsigned int r = 0, g = 0, b = 0;
        corepdf_status_t st = hex_digit_value(s[start], &r);
        if (st != COREPDF_OK) return st;
        st = hex_digit_value(s[start + 1], &g);
        if (st != COREPDF_OK) return st;
        st = hex_digit_value(s[start + 2], &b);
        if (st != COREPDF_OK) return st;
        result.r = (double)(r * 16u + r) / 255.0;
        result.g = (double)(g * 16u + g) / 255.0;
        result.b = (double)(b * 16u + b) / 255.0;
    } else if (n == 6) {
        unsigned int r1 = 0, r2 = 0, g1 = 0, g2 = 0, b1 = 0, b2 = 0;
        corepdf_status_t st = hex_digit_value(s[start], &r1);
        if (st != COREPDF_OK) return st;
        st = hex_digit_value(s[start + 1], &r2);
        if (st != COREPDF_OK) return st;
        st = hex_digit_value(s[start + 2], &g1);
        if (st != COREPDF_OK) return st;
        st = hex_digit_value(s[start + 3], &g2);
        if (st != COREPDF_OK) return st;
        st = hex_digit_value(s[start + 4], &b1);
        if (st != COREPDF_OK) return st;
        st = hex_digit_value(s[start + 5], &b2);
        if (st != COREPDF_OK) return st;
        result.r = (double)(r1 * 16u + r2) / 255.0;
        result.g = (double)(g1 * 16u + g2) / 255.0;
        result.b = (double)(b1 * 16u + b2) / 255.0;
    } else {
        return COREPDF_ERR_PARSE;
    }
    *out = result;
    return COREPDF_OK;
}

corepdf_rgb_t corepdf_must_hex(const char *text) {
    corepdf_rgb_t c = {0.0, 0.0, 0.0};
    /* parse_hex leaves *out untouched on error, so malformed input (and
     * NULL) keeps the black fallback, like Blood must_hex. */
    (void)corepdf_parse_hex(&c, text);
    return c;
}

/* --- ICC profile generation (port of Blood build_* helpers) --- */

static corepdf_status_t align4_checked(size_t len, size_t *out_aligned) {
    if (out_aligned == NULL) return COREPDF_ERR_INVALID;
    size_t rem = len % 4u;
    if (rem == 0) {
        *out_aligned = len;
        return COREPDF_OK;
    }
    size_t add = 4u - rem;
    if (len > SIZE_MAX - add) return COREPDF_ERR_RANGE;
    *out_aligned = len + add;
    return COREPDF_OK;
}

static uint32_t s15_fixed16(double v) {
    return (uint32_t)(v * 65536.0);
}

static corepdf_status_t push_u16_be(corepdf_buf_t *buf, uint16_t v) {
    unsigned char bytes[2];
    bytes[0] = (unsigned char)(v >> 8);
    bytes[1] = (unsigned char)v;
    return corepdf_buf_push_bytes(buf, bytes, sizeof(bytes));
}

static corepdf_status_t push_u32_be(corepdf_buf_t *buf, uint32_t v) {
    unsigned char bytes[4];
    bytes[0] = (unsigned char)(v >> 24);
    bytes[1] = (unsigned char)(v >> 16);
    bytes[2] = (unsigned char)(v >> 8);
    bytes[3] = (unsigned char)v;
    return corepdf_buf_push_bytes(buf, bytes, sizeof(bytes));
}

static void put_u16_be_at(unsigned char *dst, size_t at, uint16_t v) {
    dst[at] = (unsigned char)(v >> 8);
    dst[at + 1] = (unsigned char)v;
}

static void put_u32_be_at(unsigned char *dst, size_t at, uint32_t v) {
    dst[at] = (unsigned char)(v >> 24);
    dst[at + 1] = (unsigned char)(v >> 16);
    dst[at + 2] = (unsigned char)(v >> 8);
    dst[at + 3] = (unsigned char)v;
}

static corepdf_status_t build_desc_data(corepdf_buf_t *out, const char *text) {
    if (out == NULL || text == NULL) return COREPDF_ERR_INVALID;
    size_t text_len = strlen(text);
    if (text_len + 1u < text_len || text_len + 1u > UINT32_MAX) return COREPDF_ERR_RANGE;
    corepdf_status_t st = corepdf_buf_push_str(out, "desc");
    if (st != COREPDF_OK) return st;
    st = push_u32_be(out, 0u);
    if (st != COREPDF_OK) return st;
    st = push_u32_be(out, (uint32_t)(text_len + 1u));
    if (st != COREPDF_OK) return st;
    st = corepdf_buf_push_bytes(out, text, text_len);
    if (st != COREPDF_OK) return st;
    st = corepdf_buf_push_byte(out, 0);
    if (st != COREPDF_OK) return st;
    st = push_u32_be(out, 0u);
    if (st != COREPDF_OK) return st;
    return push_u16_be(out, 0u);
}

static corepdf_status_t build_xyz_data(corepdf_buf_t *out, double x, double y, double z) {
    if (out == NULL) return COREPDF_ERR_INVALID;
    corepdf_status_t st = corepdf_buf_push_str(out, "XYZ ");
    if (st != COREPDF_OK) return st;
    st = push_u32_be(out, 0u);
    if (st != COREPDF_OK) return st;
    st = push_u32_be(out, s15_fixed16(x));
    if (st != COREPDF_OK) return st;
    st = push_u32_be(out, s15_fixed16(y));
    if (st != COREPDF_OK) return st;
    return push_u32_be(out, s15_fixed16(z));
}

static corepdf_status_t build_curve_data(corepdf_buf_t *out, double gamma) {
    if (out == NULL) return COREPDF_ERR_INVALID;
    corepdf_status_t st = corepdf_buf_push_str(out, "curv");
    if (st != COREPDF_OK) return st;
    st = push_u32_be(out, 0u);
    if (st != COREPDF_OK) return st;
    st = push_u32_be(out, 1u);
    if (st != COREPDF_OK) return st;
    return push_u16_be(out, (uint16_t)(uint32_t)(gamma * 256.0 + 0.5));
}

typedef struct {
    const char *sig; /* exactly 4 chars */
    corepdf_buf_t data;
} icc_tag_t;

static void icc_tags_free(icc_tag_t *tags, size_t n_tags) {
    for (size_t i = 0; i < n_tags; i++) {
        corepdf_buf_free(&tags[i].data);
    }
}

static corepdf_status_t build_icc_profile(corepdf_buf_t *out, const char *device_class,
                                          const char *color_space, const char *pcs,
                                          const icc_tag_t *tags, size_t n_tags) {
    if (out == NULL || device_class == NULL || color_space == NULL || pcs == NULL ||
        tags == NULL || n_tags == 0) {
        return COREPDF_ERR_INVALID;
    }
    if (strlen(device_class) != 4 || strlen(color_space) != 4 || strlen(pcs) != 4) {
        return COREPDF_ERR_INVALID;
    }
    if (n_tags > (SIZE_MAX - 4u) / 12u) return COREPDF_ERR_RANGE;
    if (n_tags > UINT32_MAX) return COREPDF_ERR_RANGE;

    size_t tag_table_size = 4u + n_tags * 12u;
    if (tag_table_size > SIZE_MAX - 128u) return COREPDF_ERR_RANGE;
    size_t data_start = 128u + tag_table_size;

    size_t total_data_size = 0;
    for (size_t i = 0; i < n_tags; i++) {
        if (tags[i].sig == NULL || strlen(tags[i].sig) != 4) return COREPDF_ERR_INVALID;
        if (tags[i].data.data == NULL && tags[i].data.len != 0) return COREPDF_ERR_INVALID;
        size_t aligned = 0;
        corepdf_status_t st = align4_checked(tags[i].data.len, &aligned);
        if (st != COREPDF_OK) return st;
        if (aligned > SIZE_MAX - total_data_size) return COREPDF_ERR_RANGE;
        total_data_size += aligned;
    }
    if (data_start > SIZE_MAX - total_data_size) return COREPDF_ERR_RANGE;
    size_t size = data_start + total_data_size;
    if (size > UINT32_MAX) return COREPDF_ERR_RANGE;

    /* Build into a temp buffer first so `out` stays untouched on failure. */
    corepdf_buf_t tmp;
    corepdf_buf_init(&tmp);

    unsigned char header[128];
    memset(header, 0, sizeof(header));
    put_u32_be_at(header, 0, (uint32_t)size);
    memcpy(header + 4, "appl", 4);
    put_u32_be_at(header, 8, 0x02100000u);
    memcpy(header + 12, device_class, 4);
    memcpy(header + 16, color_space, 4);
    memcpy(header + 20, pcs, 4);
    put_u16_be_at(header, 24, 2024u);
    put_u16_be_at(header, 26, 1u);
    put_u16_be_at(header, 28, 1u);
    put_u16_be_at(header, 30, 0u);
    put_u16_be_at(header, 32, 0u);
    put_u16_be_at(header, 34, 0u);
    memcpy(header + 36, "acsp", 4);
    memcpy(header + 40, "APPL", 4);
    put_u32_be_at(header, 64, 0u);
    put_u32_be_at(header, 68, s15_fixed16(0.9642));
    put_u32_be_at(header, 72, s15_fixed16(1.0));
    put_u32_be_at(header, 76, s15_fixed16(0.8249));
    memcpy(header + 80, "appl", 4);

    corepdf_status_t st = corepdf_buf_push_bytes(&tmp, header, sizeof(header));
    if (st != COREPDF_OK) goto done;
    st = push_u32_be(&tmp, (uint32_t)n_tags);
    if (st != COREPDF_OK) goto done;

    {
        size_t offset = data_start;
        for (size_t i = 0; i < n_tags && st == COREPDF_OK; i++) {
            size_t aligned = 0;
            st = align4_checked(tags[i].data.len, &aligned);
            if (st != COREPDF_OK) break;
            st = corepdf_buf_push_bytes(&tmp, tags[i].sig, 4);
            if (st != COREPDF_OK) break;
            st = push_u32_be(&tmp, (uint32_t)offset);
            if (st != COREPDF_OK) break;
            st = push_u32_be(&tmp, (uint32_t)tags[i].data.len);
            if (st != COREPDF_OK) break;
            offset += aligned;
        }
    }
    if (st != COREPDF_OK) goto done;

    for (size_t i = 0; i < n_tags && st == COREPDF_OK; i++) {
        st = corepdf_buf_push_bytes(&tmp, tags[i].data.data, tags[i].data.len);
        while (st == COREPDF_OK && tmp.len % 4u != 0) {
            st = corepdf_buf_push_byte(&tmp, 0);
        }
    }
    if (st != COREPDF_OK) goto done;

    st = corepdf_buf_push_bytes(out, tmp.data, tmp.len);
done:
    corepdf_buf_free(&tmp);
    return st;
}

static corepdf_status_t build_srgb_profile(corepdf_buf_t *out) {
    if (out == NULL) return COREPDF_ERR_INVALID;
    icc_tag_t tags[9];
    memset(tags, 0, sizeof(tags));
    tags[0].sig = "desc";
    tags[1].sig = "cprt";
    tags[2].sig = "wtpt";
    tags[3].sig = "rXYZ";
    tags[4].sig = "gXYZ";
    tags[5].sig = "bXYZ";
    tags[6].sig = "rTRC";
    tags[7].sig = "gTRC";
    tags[8].sig = "bTRC";
    for (size_t i = 0; i < 9; i++) corepdf_buf_init(&tags[i].data);

    corepdf_status_t st = build_desc_data(&tags[0].data, "sRGB IEC61966-2.1");
    if (st == COREPDF_OK) st = build_desc_data(&tags[1].data, "Copyright (c)");
    if (st == COREPDF_OK) st = build_xyz_data(&tags[2].data, 0.9642, 1.0, 0.8249);
    if (st == COREPDF_OK) st = build_xyz_data(&tags[3].data, 0.4361, 0.2225, 0.0139);
    if (st == COREPDF_OK) st = build_xyz_data(&tags[4].data, 0.3851, 0.7169, 0.0971);
    if (st == COREPDF_OK) st = build_xyz_data(&tags[5].data, 0.1431, 0.0606, 0.7140);
    if (st == COREPDF_OK) st = build_curve_data(&tags[6].data, 2.2);
    if (st == COREPDF_OK) st = build_curve_data(&tags[7].data, 2.2);
    if (st == COREPDF_OK) st = build_curve_data(&tags[8].data, 2.2);
    if (st == COREPDF_OK) st = build_icc_profile(out, "mntr", "RGB ", "XYZ ", tags, 9);
    icc_tags_free(tags, 9);
    return st;
}

static corepdf_status_t build_gray_profile(corepdf_buf_t *out) {
    if (out == NULL) return COREPDF_ERR_INVALID;
    icc_tag_t tags[4];
    memset(tags, 0, sizeof(tags));
    tags[0].sig = "desc";
    tags[1].sig = "cprt";
    tags[2].sig = "wtpt";
    tags[3].sig = "kTRC";
    for (size_t i = 0; i < 4; i++) corepdf_buf_init(&tags[i].data);

    corepdf_status_t st = build_desc_data(&tags[0].data, "Gray ICC profile");
    if (st == COREPDF_OK) st = build_desc_data(&tags[1].data, "Copyright (c)");
    if (st == COREPDF_OK) st = build_xyz_data(&tags[2].data, 0.9642, 1.0, 0.8249);
    if (st == COREPDF_OK) st = build_curve_data(&tags[3].data, 2.2);
    if (st == COREPDF_OK) st = build_icc_profile(out, "mntr", "GRAY", "XYZ ", tags, 4);
    icc_tags_free(tags, 4);
    return st;
}

/* Profiles are constant blobs, but building one allocates a buffer per
 * tag plus a temp profile buffer (~0.7us sRGB / ~0.4us gray per call,
 * measured). Build once into a static cache and copy out per call;
 * add_*_obj passes the cache pointer straight to the assembler, which
 * copies it into the doc (compression to level 1 still happens there,
 * per doc, as in Blood). Lazy init is unsynchronized: documents are
 * built single-threaded in the current engine design, so first calls
 * must not race from multiple threads. */
static corepdf_status_t srgb_profile_cached(const unsigned char **out_data, size_t *out_len) {
    static unsigned char cache[436];
    static bool ready = false;
    if (!ready) {
        corepdf_buf_t tmp;
        corepdf_buf_init(&tmp);
        corepdf_status_t st = build_srgb_profile(&tmp);
        if (st == COREPDF_OK && tmp.len == sizeof(cache)) {
            memcpy(cache, tmp.data, tmp.len);
            ready = true;
        } else if (st == COREPDF_OK) {
            st = COREPDF_ERR_RANGE;
        }
        corepdf_buf_free(&tmp);
        if (st != COREPDF_OK) return st;
    }
    *out_data = cache;
    *out_len = sizeof(cache);
    return COREPDF_OK;
}

static corepdf_status_t gray_profile_cached(const unsigned char **out_data, size_t *out_len) {
    static unsigned char cache[284];
    static bool ready = false;
    if (!ready) {
        corepdf_buf_t tmp;
        corepdf_buf_init(&tmp);
        corepdf_status_t st = build_gray_profile(&tmp);
        if (st == COREPDF_OK && tmp.len == sizeof(cache)) {
            memcpy(cache, tmp.data, tmp.len);
            ready = true;
        } else if (st == COREPDF_OK) {
            st = COREPDF_ERR_RANGE;
        }
        corepdf_buf_free(&tmp);
        if (st != COREPDF_OK) return st;
    }
    *out_data = cache;
    *out_len = sizeof(cache);
    return COREPDF_OK;
}

corepdf_status_t corepdf_srgb_profile(corepdf_buf_t *out) {
    if (out == NULL) return COREPDF_ERR_INVALID;
    const unsigned char *data = NULL;
    size_t len = 0;
    corepdf_status_t st = srgb_profile_cached(&data, &len);
    if (st != COREPDF_OK) return st;
    return corepdf_buf_push_bytes(out, data, len);
}

corepdf_status_t corepdf_gray_profile(corepdf_buf_t *out) {
    if (out == NULL) return COREPDF_ERR_INVALID;
    const unsigned char *data = NULL;
    size_t len = 0;
    corepdf_status_t st = gray_profile_cached(&data, &len);
    if (st != COREPDF_OK) return st;
    return corepdf_buf_push_bytes(out, data, len);
}

corepdf_status_t corepdf_add_srgb_obj(corepdf_doc_t *doc, uint64_t *out_id) {
    if (doc == NULL || out_id == NULL) return COREPDF_ERR_INVALID;
    const unsigned char *data = NULL;
    size_t len = 0;
    corepdf_status_t st = srgb_profile_cached(&data, &len);
    if (st == COREPDF_OK) {
        /* compress=true: the doc assembler deflates at level 1. */
        st = corepdf_doc_add_stream_obj(doc, "/N 3 /Alternate /DeviceRGB",
                                        data, len, true, out_id);
    }
    return st;
}

corepdf_status_t corepdf_add_gray_obj(corepdf_doc_t *doc, uint64_t *out_id) {
    if (doc == NULL || out_id == NULL) return COREPDF_ERR_INVALID;
    const unsigned char *data = NULL;
    size_t len = 0;
    corepdf_status_t st = gray_profile_cached(&data, &len);
    if (st == COREPDF_OK) {
        /* compress=true: the doc assembler deflates at level 1. */
        st = corepdf_doc_add_stream_obj(doc, "/N 1 /Alternate /DeviceGray",
                                        data, len, true, out_id);
    }
    return st;
}
