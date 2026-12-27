#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "buf.h"
#include "doc.h"
#include "image.h"
#include "types.h"

/* ---- helpers ---- */

static bool buf_contains(const corepdf_buf_t *buf, const char *needle) {
    size_t nlen = strlen(needle);
    if (buf->len < nlen) return false;
    for (size_t i = 0; i + nlen <= buf->len; i++) {
        if (memcmp(buf->data + i, needle, nlen) == 0) return true;
    }
    return false;
}

static bool buf_equals(const corepdf_buf_t *buf, const char *expect) {
    size_t elen = strlen(expect);
    return buf->len == elen && (elen == 0 || memcmp(buf->data, expect, elen) == 0);
}

static bool bytes_equal(const unsigned char *data, size_t len,
                        const unsigned char *expect, size_t elen) {
    return len == elen && (elen == 0 || memcmp(data, expect, elen) == 0);
}

static size_t find_sub(const unsigned char *data, size_t len, const char *needle) {
    size_t nlen = strlen(needle);
    assert(len >= nlen);
    for (size_t i = 0; i + nlen <= len; i++) {
        if (memcmp(data + i, needle, nlen) == 0) return i;
    }
    assert(0 && "needle not found");
    return 0;
}

static void push_u32be(corepdf_buf_t *buf, uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        assert(corepdf_buf_push_byte(buf, (unsigned char)((v >> (unsigned int)shift) & 0xFFu)) == COREPDF_OK);
    }
}

/* Chunk with zero CRC bytes: the parser does not verify CRCs (Blood). */
static void push_chunk(corepdf_buf_t *buf, const char *type,
                       const unsigned char *payload, size_t payload_len) {
    static const unsigned char crc[4] = {0, 0, 0, 0};
    push_u32be(buf, (uint32_t)payload_len);
    assert(corepdf_buf_push_str(buf, type) == COREPDF_OK);
    if (payload_len != 0) {
        assert(corepdf_buf_push_bytes(buf, payload, payload_len) == COREPDF_OK);
    }
    assert(corepdf_buf_push_bytes(buf, crc, 4) == COREPDF_OK);
}

static void push_png_sig(corepdf_buf_t *buf) {
    static const unsigned char sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    assert(corepdf_buf_push_bytes(buf, sig, 8) == COREPDF_OK);
}

static void ihdr_payload(unsigned char out[13], uint32_t w, uint32_t h,
                         unsigned char bitdepth, unsigned char colortype,
                         unsigned char compression, unsigned char filter_method,
                         unsigned char interlace) {
    out[0] = (unsigned char)(w >> 24);
    out[1] = (unsigned char)(w >> 16);
    out[2] = (unsigned char)(w >> 8);
    out[3] = (unsigned char)w;
    out[4] = (unsigned char)(h >> 24);
    out[5] = (unsigned char)(h >> 16);
    out[6] = (unsigned char)(h >> 8);
    out[7] = (unsigned char)h;
    out[8] = bitdepth;
    out[9] = colortype;
    out[10] = compression;
    out[11] = filter_method;
    out[12] = interlace;
}

static unsigned char *zlib_compress(const unsigned char *raw, size_t raw_len,
                                    size_t *out_len) {
    uLongf bound = compressBound((uLong)raw_len);
    unsigned char *comp = (unsigned char *)malloc(bound != 0 ? (size_t)bound : 1);
    assert(comp != NULL);
    uLongf clen = bound;
    int rc = compress2(comp, &clen, raw, (uLong)raw_len, Z_DEFAULT_COMPRESSION);
    assert(rc == Z_OK);
    *out_len = (size_t)clen;
    return comp;
}

static void make_png_ex(corepdf_buf_t *out, uint32_t w, uint32_t h,
                        unsigned char bitdepth, unsigned char colortype,
                        unsigned char compression, unsigned char filter_method,
                        unsigned char interlace,
                        const unsigned char *raw, size_t raw_len) {
    corepdf_buf_init(out);
    push_png_sig(out);
    unsigned char ihdr[13];
    ihdr_payload(ihdr, w, h, bitdepth, colortype, compression, filter_method, interlace);
    push_chunk(out, "IHDR", ihdr, 13);
    size_t clen = 0;
    unsigned char *comp = zlib_compress(raw, raw_len, &clen);
    push_chunk(out, "IDAT", comp, clen);
    free(comp);
    push_chunk(out, "IEND", NULL, 0);
}

static void make_png(corepdf_buf_t *out, uint32_t w, uint32_t h,
                     unsigned char colortype, const unsigned char *raw, size_t raw_len) {
    make_png_ex(out, w, h, 8, colortype, 0, 0, 0, raw, raw_len);
}

static corepdf_pdf_image_t decode_png(const unsigned char *data, size_t len) {
    corepdf_pdf_image_t img;
    memset(&img, 0, sizeof(img));
    assert(corepdf_image_from_png(&img, data, len) == COREPDF_OK);
    return img;
}

static corepdf_pdf_image_t decode_jpeg(const unsigned char *data, size_t len) {
    corepdf_pdf_image_t img;
    memset(&img, 0, sizeof(img));
    assert(corepdf_image_from_jpeg(&img, data, len) == COREPDF_OK);
    return img;
}

static void expect_png_parse(const unsigned char *data, size_t len) {
    corepdf_pdf_image_t img;
    memset(&img, 0, sizeof(img));
    assert(corepdf_image_from_png(&img, data, len) == COREPDF_ERR_PARSE);
    /* Out-param untouched on error. */
    assert(img.w == 0 && img.h == 0 && img.bpc == 0 && img.len == 0);
    assert(img.data == NULL && img.colorspace == NULL && img.filter == NULL);
}

static void expect_jpeg_parse(const unsigned char *data, size_t len) {
    corepdf_pdf_image_t img;
    memset(&img, 0, sizeof(img));
    assert(corepdf_image_from_jpeg(&img, data, len) == COREPDF_ERR_PARSE);
    assert(img.w == 0 && img.h == 0 && img.bpc == 0 && img.len == 0);
    assert(img.data == NULL && img.colorspace == NULL && img.filter == NULL);
}

static void check_img(const corepdf_pdf_image_t *img, uint64_t w, uint64_t h,
                      const char *cs, uint64_t bpc, const char *filter,
                      const unsigned char *data, size_t len) {
    assert(img->w == w && img->h == h);
    assert(img->bpc == bpc);
    assert(img->colorspace != NULL && strcmp(img->colorspace, cs) == 0);
    assert(img->filter != NULL && strcmp(img->filter, filter) == 0);
    if (!bytes_equal(img->data, img->len, data, len)) {
        fprintf(stderr, "check_img data mismatch: w=%llu h=%llu cs=%s len=%zu want_len=%zu\n",
                (unsigned long long)img->w, (unsigned long long)img->h,
                img->colorspace, img->len, len);
        for (size_t k = 0; k < img->len && k < len; k++) {
            if (img->data[k] != data[k]) {
                fprintf(stderr, "  first diff at %zu: got %u want %u\n", k,
                        (unsigned int)img->data[k], (unsigned int)data[k]);
                break;
            }
        }
    }
    assert(bytes_equal(img->data, img->len, data, len));
}

static unsigned char *dup_bytes(const unsigned char *data, size_t len) {
    unsigned char *copy = (unsigned char *)malloc(len != 0 ? len : 1);
    assert(copy != NULL);
    if (len != 0) memcpy(copy, data, len);
    return copy;
}

/* Minimal JPEGs (same vectors as blood/image.blood tests). */
static const unsigned char kJpegSof0[] = {
    255, 216, 255, 192, 0, 17, 8, 0, 16, 0, 32, 3, 1, 17, 0, 2, 17, 1, 3, 17, 1, 255, 217};
static const unsigned char kJpegSof2Gray[] = {
    255, 216, 255, 194, 0, 11, 8, 0, 5, 0, 7, 1, 1, 17, 0, 255, 217};

/* ---- JPEG ---- */

static void test_jpeg_minimal(void) {
    corepdf_pdf_image_t img = decode_jpeg(kJpegSof0, sizeof(kJpegSof0));
    check_img(&img, 32, 16, "/DeviceRGB", 8, "/DCTDecode",
              kJpegSof0, sizeof(kJpegSof0));
    corepdf_buf_t dict;
    corepdf_buf_init(&dict);
    assert(corepdf_image_dict_inner(&dict, &img, "/DeviceRGB") == COREPDF_OK);
    assert(buf_equals(&dict,
        "/Type /XObject /Subtype /Image /Width 32 /Height 16 "
        "/ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode"));
    /* Empty colorspace falls back to the image's own; a colorspace given
     * without the leading slash is normalized to the same dict. */
    corepdf_buf_reset(&dict);
    assert(corepdf_image_dict_inner(&dict, &img, "") == COREPDF_OK);
    assert(buf_contains(&dict, "/ColorSpace /DeviceRGB"));
    corepdf_buf_reset(&dict);
    assert(corepdf_image_dict_inner(&dict, &img, "DeviceRGB") == COREPDF_OK);
    assert(buf_contains(&dict, "/ColorSpace /DeviceRGB"));
    assert(!buf_contains(&dict, "//DeviceRGB"));
    corepdf_buf_free(&dict);
    corepdf_pdf_image_free(&img);

    img = decode_jpeg(kJpegSof2Gray, sizeof(kJpegSof2Gray));
    check_img(&img, 7, 5, "/DeviceGray", 8, "/DCTDecode",
              kJpegSof2Gray, sizeof(kJpegSof2Gray));
    corepdf_pdf_image_free(&img);

    /* SOF1 (193) with 4 components -> DeviceCMYK (Blood accepts C0/C1/C2). */
    static const unsigned char jpeg_sof1_cmyk[] = {
        255, 216, 255, 193, 0, 17, 8, 0, 9, 0, 11, 4,
        1, 17, 0, 2, 17, 0, 3, 17, 0, 4, 17, 0, 255, 217};
    img = decode_jpeg(jpeg_sof1_cmyk, sizeof(jpeg_sof1_cmyk));
    check_img(&img, 11, 9, "/DeviceCMYK", 8, "/DCTDecode",
              jpeg_sof1_cmyk, sizeof(jpeg_sof1_cmyk));
    corepdf_pdf_image_free(&img);

    /* APP0 segment and a standalone TEM marker before SOF0 are skipped. */
    static const unsigned char jpeg_app0[] = {
        255, 216, 255, 224, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0,
        255, 1,
        255, 192, 0, 17, 8, 0, 16, 0, 32, 3, 1, 17, 0, 2, 17, 1, 3, 17, 1, 255, 217};
    img = decode_jpeg(jpeg_app0, sizeof(jpeg_app0));
    check_img(&img, 32, 16, "/DeviceRGB", 8, "/DCTDecode",
              jpeg_app0, sizeof(jpeg_app0));
    corepdf_pdf_image_free(&img);

    /* RST0 standalone marker before SOF0. */
    static const unsigned char jpeg_rst[] = {
        255, 216, 255, 208,
        255, 192, 0, 17, 8, 0, 16, 0, 32, 3, 1, 17, 0, 2, 17, 1, 3, 17, 1, 255, 217};
    img = decode_jpeg(jpeg_rst, sizeof(jpeg_rst));
    assert(img.w == 32 && img.h == 16);
    corepdf_pdf_image_free(&img);
}

static void test_jpeg_errors(void) {
    static const unsigned char empty[1] = {0};
    static const unsigned char bad_soi[] = {0, 0};
    static const unsigned char soi_only[] = {255, 216, 255, 217};
    static const unsigned char sos_first[] = {255, 216, 255, 218, 0, 8, 1, 1, 255, 217};
    static const unsigned char trunc_seg[] = {255, 216, 255, 224, 0};
    static const unsigned char seglen_small[] = {255, 216, 255, 224, 0, 1, 0, 255, 217};
    static const unsigned char seglen_past_end[] = {255, 216, 255, 224, 0, 16, 1, 2, 3};
    expect_jpeg_parse(empty, 0);
    expect_jpeg_parse(bad_soi, sizeof(bad_soi));
    expect_jpeg_parse(soi_only, 2);
    expect_jpeg_parse(soi_only, sizeof(soi_only));
    expect_jpeg_parse(sos_first, sizeof(sos_first));
    expect_jpeg_parse(trunc_seg, sizeof(trunc_seg));
    expect_jpeg_parse(seglen_small, sizeof(seglen_small));
    expect_jpeg_parse(seglen_past_end, sizeof(seglen_past_end));
    /* Minimal SOF0 without the trailing EOI. */
    expect_jpeg_parse(kJpegSof0, sizeof(kJpegSof0) - 2);

    unsigned char *mut = dup_bytes(kJpegSof0, sizeof(kJpegSof0));
    mut[6] = 0; /* precision 0 */
    expect_jpeg_parse(mut, sizeof(kJpegSof0));
    memcpy(mut, kJpegSof0, sizeof(kJpegSof0));
    mut[9] = 0; mut[10] = 0; /* width 0 */
    expect_jpeg_parse(mut, sizeof(kJpegSof0));
    memcpy(mut, kJpegSof0, sizeof(kJpegSof0));
    mut[7] = 0; mut[8] = 0; /* height 0 */
    expect_jpeg_parse(mut, sizeof(kJpegSof0));
    memcpy(mut, kJpegSof0, sizeof(kJpegSof0));
    mut[11] = 2; /* 2 components */
    expect_jpeg_parse(mut, sizeof(kJpegSof0));
    memcpy(mut, kJpegSof0, sizeof(kJpegSof0));
    mut[11] = 5; /* 5 components */
    expect_jpeg_parse(mut, sizeof(kJpegSof0));
    memcpy(mut, kJpegSof0, sizeof(kJpegSof0));
    mut[11] = 0; /* 0 components */
    expect_jpeg_parse(mut, sizeof(kJpegSof0));
    memcpy(mut, kJpegSof0, sizeof(kJpegSof0));
    mut[1] = 0xD8; mut[0] = 0xFF; mut[1] = 0xD9; /* bad SOI (second byte) */
    expect_jpeg_parse(mut, sizeof(kJpegSof0));
    free(mut);

    corepdf_pdf_image_t img;
    memset(&img, 0, sizeof(img));
    assert(corepdf_image_from_jpeg(NULL, kJpegSof0, sizeof(kJpegSof0)) == COREPDF_ERR_INVALID);
    assert(corepdf_image_from_jpeg(&img, NULL, 3) == COREPDF_ERR_INVALID);
    assert(corepdf_image_from_png(NULL, kJpegSof0, sizeof(kJpegSof0)) == COREPDF_ERR_INVALID);
    assert(corepdf_image_from_png(&img, NULL, 3) == COREPDF_ERR_INVALID);
}

/* ---- PNG ---- */

static void test_png_minimal(void) {
    corepdf_buf_t png;
    /* 1x1 gray */
    static const unsigned char raw_g1[] = {0, 200};
    static const unsigned char want_g1[] = {200};
    make_png(&png, 1, 1, 0, raw_g1, sizeof(raw_g1));
    corepdf_pdf_image_t img = decode_png(png.data, png.len);
    check_img(&img, 1, 1, "/DeviceGray", 8, "/FlateDecode", want_g1, sizeof(want_g1));
    corepdf_buf_t dict;
    corepdf_buf_init(&dict);
    assert(corepdf_image_dict_inner(&dict, &img, NULL) == COREPDF_OK);
    assert(buf_equals(&dict,
        "/Type /XObject /Subtype /Image /Width 1 /Height 1 "
        "/ColorSpace /DeviceGray /BitsPerComponent 8"));
    corepdf_buf_free(&dict);
    corepdf_pdf_image_free(&img);
    corepdf_buf_free(&png);

    /* 1x1 RGB */
    static const unsigned char raw_rgb1[] = {0, 255, 0, 0};
    static const unsigned char want_rgb1[] = {255, 0, 0};
    make_png(&png, 1, 1, 2, raw_rgb1, sizeof(raw_rgb1));
    img = decode_png(png.data, png.len);
    check_img(&img, 1, 1, "/DeviceRGB", 8, "/FlateDecode", want_rgb1, sizeof(want_rgb1));
    corepdf_buf_init(&dict);
    assert(corepdf_image_dict_inner(&dict, &img, "/DeviceRGB") == COREPDF_OK);
    assert(buf_equals(&dict,
        "/Type /XObject /Subtype /Image /Width 1 /Height 1 "
        "/ColorSpace /DeviceRGB /BitsPerComponent 8"));
    assert(!buf_contains(&dict, "/Filter"));
    assert(!buf_contains(&dict, "/Length"));
    corepdf_buf_free(&dict);
    corepdf_pdf_image_free(&img);
    corepdf_buf_free(&png);

    /* 1x1 RGBA: alpha stripped */
    static const unsigned char raw_rgba1[] = {0, 9, 8, 7, 255};
    static const unsigned char want_rgba1[] = {9, 8, 7};
    make_png(&png, 1, 1, 6, raw_rgba1, sizeof(raw_rgba1));
    img = decode_png(png.data, png.len);
    check_img(&img, 1, 1, "/DeviceRGB", 8, "/FlateDecode",
              want_rgba1, sizeof(want_rgba1));
    corepdf_pdf_image_free(&img);
    corepdf_buf_free(&png);

    /* 2x2 gray */
    static const unsigned char raw_g2[] = {0, 100, 200, 0, 50, 60};
    static const unsigned char want_g2[] = {100, 200, 50, 60};
    make_png(&png, 2, 2, 0, raw_g2, sizeof(raw_g2));
    img = decode_png(png.data, png.len);
    check_img(&img, 2, 2, "/DeviceGray", 8, "/FlateDecode", want_g2, sizeof(want_g2));
    corepdf_pdf_image_free(&img);
    corepdf_buf_free(&png);

    /* 2x2 RGB (Blood vector) */
    static const unsigned char raw_rgb2[] = {0, 255, 0, 0, 0, 255, 0, 0, 0, 0, 255, 255, 255, 255};
    static const unsigned char want_rgb2[] = {255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255};
    make_png(&png, 2, 2, 2, raw_rgb2, sizeof(raw_rgb2));
    img = decode_png(png.data, png.len);
    check_img(&img, 2, 2, "/DeviceRGB", 8, "/FlateDecode", want_rgb2, sizeof(want_rgb2));
    corepdf_pdf_image_free(&img);
    corepdf_buf_free(&png);

    /* 2x2 RGBA: alpha stripped per pixel */
    static const unsigned char raw_rgba2[] = {0, 9, 8, 7, 255, 6, 5, 4, 128,
                                              0, 1, 2, 3, 0, 4, 5, 6, 77};
    static const unsigned char want_rgba2[] = {9, 8, 7, 6, 5, 4, 1, 2, 3, 4, 5, 6};
    make_png(&png, 2, 2, 6, raw_rgba2, sizeof(raw_rgba2));
    img = decode_png(png.data, png.len);
    check_img(&img, 2, 2, "/DeviceRGB", 8, "/FlateDecode",
              want_rgba2, sizeof(want_rgba2));
    corepdf_pdf_image_free(&img);
    corepdf_buf_free(&png);
}

static void test_png_filters(void) {
    corepdf_buf_t png;
    /* Blood vector: filters 1 (Sub), 2 (Up), 3 (Average), 4 (Paeth). */
    static const unsigned char raw[] = {1, 10, 20, 30, 30, 30, 30,
                                        2, 1, 2, 3, 4, 5, 6,
                                        3, 15, 19, 24, 18, 18, 17,
                                        4, 5, 5, 5, 5, 5, 5};
    static const unsigned char want[] = {10, 20, 30, 40, 50, 60,
                                         11, 22, 33, 44, 55, 66,
                                         20, 30, 40, 50, 60, 70,
                                         25, 35, 45, 55, 65, 75};
    make_png(&png, 2, 4, 2, raw, sizeof(raw));
    corepdf_pdf_image_t img = decode_png(png.data, png.len);
    check_img(&img, 2, 4, "/DeviceRGB", 8, "/FlateDecode", want, sizeof(want));
    corepdf_pdf_image_free(&img);
    corepdf_buf_free(&png);

    /* Each filter type on a single gray row (first-row predictors). */
    static const unsigned char raw_sub[] = {1, 10, 10, 10};
    static const unsigned char raw_up[] = {2, 10, 20, 30}; /* up=0 on row 0 */
    static const unsigned char raw_avg[] = {3, 10, 15, 20};
    static const unsigned char raw_paeth[] = {4, 10, 10, 10};
    static const unsigned char want_row[] = {10, 20, 30};
    const unsigned char *raws[4] = {raw_sub, raw_up, raw_avg, raw_paeth};
    for (size_t k = 0; k < 4; k++) {
        make_png(&png, 3, 1, 0, raws[k], 4);
        img = decode_png(png.data, png.len);
        check_img(&img, 3, 1, "/DeviceGray", 8, "/FlateDecode",
                  want_row, sizeof(want_row));
        corepdf_pdf_image_free(&img);
        corepdf_buf_free(&png);
    }

    /* Paeth/Sub/Average on later rows with alpha-bearing RGBA input:
     * row0 Sub, row1 Paeth, alpha stripped after unfiltering. */
    static const unsigned char raw_rgba[] = {
        1, 10, 20, 30, 40, 30, 30, 30, 30, /* row0 -> 10,20,30,40 40,50,60,70 */
        4, 1, 2, 3, 4, 1, 1, 1, 1};        /* row1 -> 11,22,33,44 44,55,66,77 (approx check below) */
    make_png(&png, 2, 2, 6, raw_rgba, sizeof(raw_rgba));
    img = decode_png(png.data, png.len);
    /* Row1 Paeth (bpp=4) with prev=(10,20,30,40,40,50,60,70), filts all 1..4:
     * idx0: paeth(0,10,0)=10 -> 11; idx1: paeth(11,20,10) -> 20 -> 22;
     * idx2: paeth(22,30,20) -> 30 -> 33; idx3: paeth(11,40,30) -> 30 -> 34;
     * idx4: paeth(11,40,10) -> 40 -> 41; idx5: paeth(22,50,20) -> 50 -> 51;
     * idx6: paeth(33,60,30) -> 60 -> 61; idx7: alpha byte, discarded.
     * RGBA rows are stripped to RGB afterwards. */
    static const unsigned char want_rgba[] = {10, 20, 30, 40, 50, 60, 11, 22, 33, 41, 51, 61};
    check_img(&img, 2, 2, "/DeviceRGB", 8, "/FlateDecode",
              want_rgba, sizeof(want_rgba));
    corepdf_pdf_image_free(&img);
    corepdf_buf_free(&png);
}

static void test_png_multi_idat_and_ancillary(void) {
    static const unsigned char raw[] = {0, 1, 2, 3, 4, 5, 6};
    static const unsigned char want[] = {1, 2, 3, 4, 5, 6};
    size_t clen = 0;
    unsigned char *comp = zlib_compress(raw, sizeof(raw), &clen);
    assert(clen >= 2);
    corepdf_buf_t png;
    corepdf_buf_init(&png);
    push_png_sig(&png);
    unsigned char ihdr[13];
    ihdr_payload(ihdr, 2, 1, 8, 2, 0, 0, 0);
    push_chunk(&png, "IHDR", ihdr, 13);
    static const unsigned char text[] = {'C', 'o', 'm', 'm', 'e', 'n', 't', 0, 'x'};
    push_chunk(&png, "tEXt", text, sizeof(text)); /* ancillary chunk skipped */
    push_chunk(&png, "IDAT", comp, clen / 2);     /* split IDAT stream */
    push_chunk(&png, "IDAT", comp + clen / 2, clen - clen / 2);
    push_chunk(&png, "IEND", NULL, 0);
    free(comp);
    corepdf_pdf_image_t img = decode_png(png.data, png.len);
    check_img(&img, 2, 1, "/DeviceRGB", 8, "/FlateDecode", want, sizeof(want));
    corepdf_pdf_image_free(&img);
    corepdf_buf_free(&png);
}

static void test_png_unsupported_and_bad(void) {
    corepdf_buf_t png;
    static const unsigned char raw1[] = {0, 1, 2, 3};

    /* Palette / gray+alpha / invalid color types. */
    make_png_ex(&png, 1, 1, 8, 3, 0, 0, 0, raw1, sizeof(raw1));
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);
    make_png_ex(&png, 1, 1, 8, 4, 0, 0, 0, raw1, sizeof(raw1));
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);
    make_png_ex(&png, 1, 1, 8, 1, 0, 0, 0, raw1, sizeof(raw1));
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);
    make_png_ex(&png, 1, 1, 8, 5, 0, 0, 0, raw1, sizeof(raw1));
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);

    /* 16-bit and 1-bit depths. */
    make_png_ex(&png, 1, 1, 16, 2, 0, 0, 0, raw1, sizeof(raw1));
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);
    make_png_ex(&png, 1, 1, 1, 0, 0, 0, 0, raw1, sizeof(raw1));
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);

    /* Interlaced, bad compression method, bad filter method. */
    make_png_ex(&png, 1, 1, 8, 2, 0, 0, 1, raw1, sizeof(raw1));
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);
    make_png_ex(&png, 1, 1, 8, 2, 1, 0, 0, raw1, sizeof(raw1));
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);
    make_png_ex(&png, 1, 1, 8, 2, 0, 1, 0, raw1, sizeof(raw1));
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);

    /* Zero and over-cap dimensions. */
    make_png_ex(&png, 0, 1, 8, 2, 0, 0, 0, raw1, sizeof(raw1));
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);
    make_png_ex(&png, 1, 0, 8, 2, 0, 0, 0, raw1, sizeof(raw1));
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);
    make_png_ex(&png, 16777217u, 1, 8, 2, 0, 0, 0, raw1, sizeof(raw1));
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);
    make_png_ex(&png, 1, 16777217u, 8, 2, 0, 0, 0, raw1, sizeof(raw1));
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);
    /* At-cap dimensions but an unfiltered size far beyond the raw cap:
     * must fail cleanly instead of attempting a giant allocation. */
    make_png_ex(&png, 16777216u, 16777216u, 8, 2, 0, 0, 0, raw1, sizeof(raw1));
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);

    /* Unknown filter type 5. */
    static const unsigned char raw_f5[] = {5, 1, 2, 3};
    make_png(&png, 1, 1, 2, raw_f5, sizeof(raw_f5));
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);

    /* Inflated stream too short / too long for the declared dimensions. */
    static const unsigned char raw_short[] = {0, 1, 2, 3};
    make_png(&png, 2, 2, 2, raw_short, sizeof(raw_short));
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);
    static const unsigned char raw_long[] = {0, 1, 2, 3, 99};
    make_png(&png, 1, 1, 2, raw_long, sizeof(raw_long));
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);

    /* Empty / tiny inputs. */
    static const unsigned char tiny[] = {1, 2, 3};
    static const unsigned char sig_only[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    expect_png_parse(tiny, 0);
    expect_png_parse(tiny, sizeof(tiny));
    expect_png_parse(sig_only, sizeof(sig_only));

    /* Missing IDAT, and IDAT before IHDR. */
    corepdf_buf_init(&png);
    push_png_sig(&png);
    unsigned char ihdr[13];
    ihdr_payload(ihdr, 1, 1, 8, 2, 0, 0, 0);
    push_chunk(&png, "IHDR", ihdr, 13);
    push_chunk(&png, "IEND", NULL, 0);
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);

    corepdf_buf_init(&png);
    push_png_sig(&png);
    size_t clen = 0;
    unsigned char *comp = zlib_compress(raw1, sizeof(raw1), &clen);
    push_chunk(&png, "IDAT", comp, clen);
    free(comp);
    push_chunk(&png, "IHDR", ihdr, 13);
    push_chunk(&png, "IEND", NULL, 0);
    expect_png_parse(png.data, png.len);
    corepdf_buf_free(&png);

    /* Mutations of a valid PNG. */
    static const unsigned char raw_ok[] = {0, 255, 0, 0};
    make_png(&png, 1, 1, 2, raw_ok, sizeof(raw_ok));
    unsigned char *mut = dup_bytes(png.data, png.len);
    size_t mut_len = png.len;
    /* Each signature byte corrupted. */
    for (size_t k = 0; k < 8; k++) {
        unsigned char save = mut[k];
        mut[k] = (unsigned char)(save ^ 0xFFu);
        expect_png_parse(mut, mut_len);
        mut[k] = save;
    }
    /* IHDR length != 13. */
    mut[11] = 12;
    expect_png_parse(mut, mut_len);
    memcpy(mut, png.data, mut_len);
    /* IHDR length huge (bounds check must not read past the buffer). */
    mut[8] = 0xFF; mut[9] = 0xFF; mut[10] = 0xFF; mut[11] = 0xFF;
    expect_png_parse(mut, mut_len);
    memcpy(mut, png.data, mut_len);
    /* IHDR width zeroed. */
    mut[16] = 0; mut[17] = 0; mut[18] = 0; mut[19] = 0;
    expect_png_parse(mut, mut_len);
    memcpy(mut, png.data, mut_len);
    /* IDAT length huge. */
    size_t idat_at = find_sub(mut, mut_len, "IDAT");
    mut[idat_at - 4] = 0xFF; mut[idat_at - 3] = 0xFF;
    mut[idat_at - 2] = 0xFF; mut[idat_at - 1] = 0xFF;
    expect_png_parse(mut, mut_len);
    memcpy(mut, png.data, mut_len);
    /* First zlib byte corrupted (invalid compression method). */
    mut[idat_at + 4] = (unsigned char)(mut[idat_at + 4] ^ 0xFFu);
    expect_png_parse(mut, mut_len);
    memcpy(mut, png.data, mut_len);
    /* Last zlib byte (Adler-32) corrupted. */
    uint32_t idat_len = ((uint32_t)mut[idat_at - 4] << 24) |
                        ((uint32_t)mut[idat_at - 3] << 16) |
                        ((uint32_t)mut[idat_at - 2] << 8) |
                        (uint32_t)mut[idat_at - 1];
    assert(idat_len >= 2);
    size_t last = idat_at + 4 + (size_t)idat_len - 1;
    mut[last] = (unsigned char)(mut[last] ^ 0xFFu);
    expect_png_parse(mut, mut_len);
    /* Corrupted chunk type IHDR -> IHDR is never seen. */
    memcpy(mut, png.data, mut_len);
    size_t ihdr_at = find_sub(mut, mut_len, "IHDR");
    mut[ihdr_at] = (unsigned char)'X';
    expect_png_parse(mut, mut_len);
    free(mut);
    corepdf_buf_free(&png);
}

static void test_truncations(void) {
    /* JPEG: every proper prefix of the minimal SOF0 file is malformed. */
    for (size_t cut = 0; cut < sizeof(kJpegSof0); cut++) {
        expect_jpeg_parse(kJpegSof0, cut);
    }
    {
        corepdf_pdf_image_t img = decode_jpeg(kJpegSof0, sizeof(kJpegSof0));
        corepdf_pdf_image_free(&img);
    }
    /* PNG: every proper prefix fails except exactly at the IEND chunk
     * boundary, which Blood also accepts (IEND is not required). */
    static const unsigned char raw[] = {0, 255, 0, 0, 0, 255, 0, 0, 0, 0, 255, 255, 255, 255};
    corepdf_buf_t png;
    make_png(&png, 2, 2, 2, raw, sizeof(raw));
    size_t iend_at = png.len - 12; /* 4 len + 4 type + 0 data + 4 CRC */
    assert(iend_at + 12 == png.len);
    assert(memcmp(png.data + iend_at + 4, "IEND", 4) == 0);
    for (size_t cut = 0; cut < png.len; cut++) {
        corepdf_pdf_image_t img;
        memset(&img, 0, sizeof(img));
        corepdf_status_t st = corepdf_image_from_png(&img, png.data, cut);
        if (cut == iend_at) {
            assert(st == COREPDF_OK);
            corepdf_pdf_image_free(&img);
        } else {
            assert(st == COREPDF_ERR_PARSE);
            assert(img.data == NULL && img.colorspace == NULL);
        }
    }
    {
        corepdf_pdf_image_t img = decode_png(png.data, png.len);
        corepdf_pdf_image_free(&img);
    }
    corepdf_buf_free(&png);
}

/* ---- dict / add_image_obj / draw ops ---- */

static void test_dict_add_and_draw(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);

    static const unsigned char raw_rgb[] = {0, 255, 0, 0};
    corepdf_buf_t png;
    make_png(&png, 1, 1, 2, raw_rgb, sizeof(raw_rgb));
    corepdf_pdf_image_t pimg = decode_png(png.data, png.len);
    corepdf_buf_free(&png);

    uint64_t id = 0;
    assert(corepdf_add_image_obj(&doc, &pimg, "/DeviceRGB", &id) == COREPDF_OK);
    assert(id == 1 && doc.n_objects == 1);
    assert(doc.objects[0].id == 1 && doc.objects[0].is_stream);
    assert(doc.objects[0].compress); /* PNG -> assembler adds /FlateDecode */
    assert(strcmp(doc.objects[0].dict,
        "/Type /XObject /Subtype /Image /Width 1 /Height 1 "
        "/ColorSpace /DeviceRGB /BitsPerComponent 8") == 0);
    static const unsigned char want_rgb[] = {255, 0, 0};
    assert(bytes_equal(doc.objects[0].stream, doc.objects[0].stream_len,
                       want_rgb, sizeof(want_rgb)));
    /* Stream bytes were copied into the doc. */
    pimg.data[0] = 0;
    assert(doc.objects[0].stream[0] == 255);

    corepdf_pdf_image_t jimg = decode_jpeg(kJpegSof0, sizeof(kJpegSof0));
    assert(corepdf_add_image_obj(&doc, &jimg, "", &id) == COREPDF_OK);
    assert(id == 2 && doc.n_objects == 2);
    assert(!doc.objects[1].compress); /* JPEG passes through uncompressed */
    assert(strcmp(doc.objects[1].dict,
        "/Type /XObject /Subtype /Image /Width 32 /Height 16 "
        "/ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode") == 0);
    assert(bytes_equal(doc.objects[1].stream, doc.objects[1].stream_len,
                       kJpegSof0, sizeof(kJpegSof0)));

    /* Explicit colorspace overrides the image's own (with or without '/'). */
    assert(corepdf_add_image_obj(&doc, &jimg, "/DeviceCMYK", &id) == COREPDF_OK);
    assert(id == 3);
    assert(strstr(doc.objects[2].dict, "/ColorSpace /DeviceCMYK") != NULL);
    assert(corepdf_add_image_obj(&doc, &jimg, "DeviceGray", &id) == COREPDF_OK);
    assert(id == 4);
    assert(strstr(doc.objects[3].dict, "/ColorSpace /DeviceGray") != NULL);
    assert(strstr(doc.objects[3].dict, "//DeviceGray") == NULL);

    /* Invalid arguments. */
    assert(corepdf_add_image_obj(NULL, &jimg, "", &id) == COREPDF_ERR_INVALID);
    assert(corepdf_add_image_obj(&doc, NULL, "", &id) == COREPDF_ERR_INVALID);
    assert(corepdf_add_image_obj(&doc, &jimg, "", NULL) == COREPDF_ERR_INVALID);

    /* Assembled PDF contains both filter spellings. */
    corepdf_buf_t pdf;
    corepdf_buf_init(&pdf);
    assert(corepdf_doc_build_pdf(&doc, &pdf) == COREPDF_OK);
    assert(buf_contains(&pdf, "/Subtype /Image"));
    assert(buf_contains(&pdf, "/Filter /DCTDecode"));
    assert(buf_contains(&pdf, "/Filter /FlateDecode"));
    corepdf_buf_free(&pdf);

    corepdf_pdf_image_free(&pimg);
    corepdf_pdf_image_free(&jimg);
    corepdf_doc_free(&doc);

    /* Hand-built image: slash-less colorspace/filter are normalized, and
     * "FlateDecode" without '/' still omits the /Filter entry. */
    corepdf_pdf_image_t manual;
    memset(&manual, 0, sizeof(manual));
    manual.w = 3;
    manual.h = 4;
    manual.bpc = 8;
    manual.colorspace = "DeviceRGB";
    manual.filter = "DCTDecode";
    corepdf_buf_t dict;
    corepdf_buf_init(&dict);
    assert(corepdf_image_dict_inner(&dict, &manual, NULL) == COREPDF_OK);
    assert(buf_equals(&dict,
        "/Type /XObject /Subtype /Image /Width 3 /Height 4 "
        "/ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode"));
    corepdf_buf_reset(&dict);
    manual.filter = "FlateDecode";
    manual.colorspace = NULL;
    assert(corepdf_image_dict_inner(&dict, &manual, "/DeviceGray") == COREPDF_OK);
    assert(buf_equals(&dict,
        "/Type /XObject /Subtype /Image /Width 3 /Height 4 "
        "/ColorSpace /DeviceGray /BitsPerComponent 8"));
    /* No effective colorspace at all. */
    corepdf_buf_reset(&dict);
    assert(corepdf_image_dict_inner(&dict, &manual, "") == COREPDF_ERR_INVALID);
    assert(corepdf_image_dict_inner(NULL, &manual, "") == COREPDF_ERR_INVALID);
    assert(corepdf_image_dict_inner(&dict, NULL, "") == COREPDF_ERR_INVALID);
    corepdf_buf_free(&dict);

    /* image_name appends "Im<n>". */
    corepdf_buf_t name;
    corepdf_buf_init(&name);
    assert(corepdf_buf_push_str(&name, "X") == COREPDF_OK);
    assert(corepdf_image_name(&name, 12) == COREPDF_OK);
    assert(buf_equals(&name, "XIm12"));
    corepdf_buf_reset(&name);
    assert(corepdf_image_name(&name, 3) == COREPDF_OK);
    assert(buf_equals(&name, "Im3"));
    assert(corepdf_image_name(NULL, 3) == COREPDF_ERR_INVALID);
    corepdf_buf_free(&name);

    /* Draw ops: exact byte layout via fmt_num formatting. */
    corepdf_buf_t ops;
    corepdf_buf_init(&ops);
    assert(corepdf_buf_push_str(&ops, "BT\n") == COREPDF_OK);
    assert(corepdf_push_draw_image_ops(&ops, "Im1", 10.0, 20.0, 100.0, 50.0) == COREPDF_OK);
    assert(buf_equals(&ops, "BT\nq\n100 0 0 50 10 20 cm\n/Im1 Do\nQ\n"));
    corepdf_buf_reset(&ops);
    assert(corepdf_push_draw_image_ops(&ops, "Im12", 10.5, 20.25, 100.5, 50.25) == COREPDF_OK);
    assert(buf_equals(&ops, "q\n100.5 0 0 50.25 10.5 20.25 cm\n/Im12 Do\nQ\n"));
    corepdf_buf_reset(&ops);
    assert(corepdf_push_draw_image_ops(&ops, "Im1", -0.5, 0.5, 595.28, 3.3333) == COREPDF_OK);
    assert(buf_equals(&ops, "q\n595.28 0 0 3.33 -0.5 0.5 cm\n/Im1 Do\nQ\n"));
    assert(corepdf_push_draw_image_ops(NULL, "Im1", 0, 0, 1, 1) == COREPDF_ERR_INVALID);
    assert(corepdf_push_draw_image_ops(&ops, NULL, 0, 0, 1, 1) == COREPDF_ERR_INVALID);
    assert(corepdf_push_draw_image_ops(&ops, "", 0, 0, 1, 1) == COREPDF_ERR_INVALID);
    corepdf_buf_free(&ops);

    corepdf_pdf_image_free(NULL); /* must be a no-op */
}

/* ---- fuzz + alloc/free cycles ---- */

static uint32_t rng_state = 0x12345678u;

static uint32_t rng_next(void) {
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 8;
}

static void test_fuzz(void) {
    static const unsigned char png_sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    /* Pure random buffers, sometimes with a valid signature prefix so the
     * parsers get past the first check. Any outcome except OK must be a
     * clean error; the sanitizers catch any out-of-bounds access. */
    for (int iter = 0; iter < 300; iter++) {
        size_t len = (size_t)(rng_next() % 160u);
        unsigned char *data = (unsigned char *)malloc(len != 0 ? len : 1);
        assert(data != NULL);
        for (size_t k = 0; k < len; k++) data[k] = (unsigned char)(rng_next() & 0xFFu);
        if (iter % 3 == 0 && len >= 8) memcpy(data, png_sig, 8);
        if (iter % 3 == 1 && len >= 2) {
            data[0] = 0xFF;
            data[1] = 0xD8;
        }
        corepdf_pdf_image_t img;
        memset(&img, 0, sizeof(img));
        corepdf_status_t st = corepdf_image_from_png(&img, data, len);
        if (st == COREPDF_OK) {
            corepdf_pdf_image_free(&img);
        } else {
            assert(st == COREPDF_ERR_PARSE || st == COREPDF_ERR_NOMEM);
        }
        memset(&img, 0, sizeof(img));
        st = corepdf_image_from_jpeg(&img, data, len);
        if (st == COREPDF_OK) {
            corepdf_pdf_image_free(&img);
        } else {
            assert(st == COREPDF_ERR_PARSE || st == COREPDF_ERR_NOMEM);
        }
        free(data);
    }
    /* Mutated copies of valid files. */
    static const unsigned char raw[] = {0, 255, 0, 0, 0, 255, 0, 0, 0, 0, 255, 255, 255, 255};
    corepdf_buf_t png;
    make_png(&png, 2, 2, 2, raw, sizeof(raw));
    for (int iter = 0; iter < 300; iter++) {
        bool use_png = (iter % 2 == 0);
        const unsigned char *base = use_png ? png.data : kJpegSof0;
        size_t base_len = use_png ? png.len : sizeof(kJpegSof0);
        unsigned char *mut = dup_bytes(base, base_len);
        size_t flips = 1 + (size_t)(rng_next() % 3u);
        for (size_t f = 0; f < flips; f++) {
            size_t at = (size_t)(rng_next() % (uint32_t)base_len);
            unsigned char mask = (unsigned char)(1u + (rng_next() % 0xFFu));
            mut[at] = (unsigned char)(mut[at] ^ mask);
        }
        corepdf_pdf_image_t img;
        memset(&img, 0, sizeof(img));
        corepdf_status_t st = use_png ? corepdf_image_from_png(&img, mut, base_len)
                                      : corepdf_image_from_jpeg(&img, mut, base_len);
        if (st == COREPDF_OK) {
            corepdf_pdf_image_free(&img);
        } else {
            assert(st == COREPDF_ERR_PARSE || st == COREPDF_ERR_NOMEM);
        }
        free(mut);
    }
    corepdf_buf_free(&png);
}

static void test_alloc_cycles(void) {
    static const unsigned char raw[] = {1, 10, 20, 30, 30, 30, 30,
                                        2, 1, 2, 3, 4, 5, 6,
                                        3, 15, 19, 24, 18, 18, 17,
                                        4, 5, 5, 5, 5, 5, 5};
    for (int iter = 0; iter < 50; iter++) {
        corepdf_buf_t png;
        make_png(&png, 2, 4, 2, raw, sizeof(raw));
        corepdf_pdf_image_t pimg = decode_png(png.data, png.len);
        corepdf_buf_free(&png);
        corepdf_pdf_image_t jimg = decode_jpeg(kJpegSof0, sizeof(kJpegSof0));

        corepdf_doc_t doc;
        corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
        uint64_t id = 0;
        assert(corepdf_add_image_obj(&doc, &pimg, "/DeviceRGB", &id) == COREPDF_OK);
        assert(corepdf_add_image_obj(&doc, &jimg, "", &id) == COREPDF_OK);
        corepdf_buf_t ops;
        corepdf_buf_init(&ops);
        corepdf_buf_t name;
        corepdf_buf_init(&name);
        assert(corepdf_image_name(&name, id) == COREPDF_OK);
        assert(corepdf_buf_push_byte(&name, (unsigned char)'\0') == COREPDF_OK);
        assert(corepdf_push_draw_image_ops(&ops, (const char *)name.data,
                                           10.0, 20.0, 100.0, 50.0) == COREPDF_OK);
        corepdf_buf_free(&name);
        corepdf_buf_free(&ops);

        corepdf_buf_t pdf;
        corepdf_buf_init(&pdf);
        assert(corepdf_doc_build_pdf(&doc, &pdf) == COREPDF_OK);
        assert(buf_contains(&pdf, "/Subtype /Image"));
        corepdf_buf_free(&pdf);
        corepdf_doc_free(&doc);
        corepdf_pdf_image_free(&pimg);
        corepdf_pdf_image_free(&jimg);
    }
}

int main(void) {
    test_jpeg_minimal();
    test_jpeg_errors();
    test_png_minimal();
    test_png_filters();
    test_png_multi_idat_and_ancillary();
    test_png_unsupported_and_bad();
    test_truncations();
    test_dict_add_and_draw();
    test_fuzz();
    test_alloc_cycles();
    return 0;
}
