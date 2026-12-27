#include "image.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "doc.h"
#include "write.h"

/* Raster images (Blood image.blood).
 *
 * JPEG: original bytes pass through (/DCTDecode, assembler compress=false).
 * PNG: only bit depth 8, color types 0 (gray), 2 (RGB) and 6 (RGBA, alpha
 * stripped); data is the unfiltered raw rows and the assembler
 * Flate-compresses it (compress=true), so image_dict_inner omits /Filter
 * for FlateDecode images. Palette (3), gray+alpha (4), color type 1,
 * 16-bit and interlaced PNGs are COREPDF_ERR_PARSE. PNG chunk CRCs are NOT
 * verified (same documented limitation as Blood); chunk lengths are
 * bounds-checked before every read, and the 4 CRC bytes are skipped.
 *
 * Colorspace/filter strings are stored Blood-style with a leading '/'
 * ("/DeviceRGB", "/DCTDecode"). image_dict_inner also accepts a caller
 * supplied colorspace/filter without the slash and normalizes it, so the
 * emitted dict is identical either way.
 */

/* Upper bound on the unfiltered PNG size (h * (stride + 1)). Blood caps
 * each dimension at 16777216, which would otherwise let a tiny crafted
 * PNG demand a ~10^15-byte allocation. Sizes above this are PARSE. */
#define PNG_MAX_RAW_BYTES ((size_t)512u * (size_t)1024u * (size_t)1024u)

static char *dup_cstr(const char *s) {
    size_t n = strlen(s) + 1;
    char *copy = (char *)malloc(n);
    if (copy == NULL) return NULL;
    memcpy(copy, s, n);
    return copy;
}

/* Caller has bounds-checked that at+1 is within the buffer. */
static unsigned int be16_at(const unsigned char *data, size_t at) {
    return ((unsigned int)data[at] << 8) | (unsigned int)data[at + 1];
}

/* Caller has bounds-checked that at+3 is within the buffer. */
static uint32_t be32_at(const unsigned char *data, size_t at) {
    return ((uint32_t)data[at] << 24) | ((uint32_t)data[at + 1] << 16) |
           ((uint32_t)data[at + 2] << 8) | (uint32_t)data[at + 3];
}

static bool has_eoi(const unsigned char *data, size_t len, size_t from) {
    for (size_t j = from; j + 1 < len; j++) {
        if (data[j] == 0xFFu && data[j + 1] == 0xD9u) return true;
    }
    return false;
}

static bool is_flate_filter(const char *filter) {
    if (filter == NULL) return false;
    if (filter[0] == '/') filter++;
    return strcmp(filter, "FlateDecode") == 0;
}

/* Checked a*b into *out; false on overflow. */
static bool mul_size_checked(size_t a, size_t b, size_t *out) {
    if (a != 0 && b > SIZE_MAX / a) return false;
    *out = a * b;
    return true;
}

/* Streaming zlib inflater for PNG rows. The caller pulls exactly one
 * filtered row (stride + 1 bytes) at a time, so no buffer holding the
 * whole inflated image is ever allocated. Input and output are fed to
 * zlib in bounded chunks so uInt-sized avail_* fields can never
 * overflow. Any output length other than the demanded total, a corrupt
 * stream, or a truncated stream is COREPDF_ERR_PARSE. */
typedef struct {
    z_stream zs;
    const unsigned char *in;
    size_t in_len;
    size_t in_pos;
    bool ended; /* Z_STREAM_END seen */
} png_inflater_t;

static const unsigned char kPngEmptyByte = 0;

static corepdf_status_t png_inflater_init(png_inflater_t *inf,
                                          const unsigned char *in, size_t in_len) {
    memset(inf, 0, sizeof(*inf));
    inf->in = (in != NULL) ? in : &kPngEmptyByte;
    inf->in_len = (in != NULL) ? in_len : 0;
    if (inflateInit(&inf->zs) != Z_OK) return COREPDF_ERR_NOMEM;
    return COREPDF_OK;
}

static void png_inflater_feed(png_inflater_t *inf) {
    size_t chunk = inf->in_len - inf->in_pos;
    if (chunk > (size_t)1u << 30) chunk = (size_t)1u << 30;
    inf->zs.next_in = (Bytef *)(inf->in + inf->in_pos);
    inf->zs.avail_in = (uInt)chunk;
    inf->in_pos += chunk;
}

/* Fill dst with exactly `want` inflated bytes, or COREPDF_ERR_PARSE if
 * the stream ends, fails, or stalls before that many bytes. */
static corepdf_status_t png_inflater_fill(png_inflater_t *inf, unsigned char *dst,
                                          size_t want) {
    size_t filled = 0;
    while (filled < want && !inf->ended) {
        if (inf->zs.avail_in == 0 && inf->in_pos < inf->in_len) png_inflater_feed(inf);
        if (inf->zs.avail_out == 0) {
            size_t chunk = want - filled;
            if (chunk > (size_t)1u << 30) chunk = (size_t)1u << 30;
            inf->zs.next_out = dst + filled;
            inf->zs.avail_out = (uInt)chunk;
        }
        uInt before_in = inf->zs.avail_in;
        uInt before_out = inf->zs.avail_out;
        int rc = inflate(&inf->zs, Z_NO_FLUSH);
        uInt consumed = before_in - inf->zs.avail_in;
        uInt produced = before_out - inf->zs.avail_out;
        filled += (size_t)produced;
        if (rc == Z_STREAM_END) {
            inf->ended = true;
            break;
        }
        if (rc != Z_OK) return COREPDF_ERR_PARSE; /* data error or truncated */
        if (produced == 0 && consumed == 0) {
            /* No progress: truncated input (or a stuck decoder). Feed
             * more input at the loop top if any remains. */
            if (inf->zs.avail_in == 0 && inf->in_pos >= inf->in_len) break;
            if (inf->zs.avail_in != 0) break;
        }
    }
    return (filled == want) ? COREPDF_OK : COREPDF_ERR_PARSE;
}

/* After the demanded bytes: accept only a clean stream end with no
 * further output byte. Trailing input after the stream end is ignored,
 * matching the previous whole-buffer inflate. */
static corepdf_status_t png_inflater_finish(png_inflater_t *inf) {
    if (inf->ended) return COREPDF_OK;
    if (inf->zs.avail_in == 0 && inf->in_pos < inf->in_len) png_inflater_feed(inf);
    unsigned char extra = 0;
    inf->zs.next_out = &extra;
    inf->zs.avail_out = 1;
    uInt before_out = inf->zs.avail_out;
    int rc = inflate(&inf->zs, Z_NO_FLUSH);
    uInt produced = before_out - inf->zs.avail_out;
    if (rc == Z_STREAM_END) return (produced == 0) ? COREPDF_OK : COREPDF_ERR_PARSE;
    return COREPDF_ERR_PARSE; /* extra byte, data error, or truncated */
}

static unsigned int paeth_pred(unsigned int a, unsigned int b, unsigned int c) {
    int p = (int)a + (int)b - (int)c;
    int pa_dist = p - (int)a;
    if (pa_dist < 0) pa_dist = -pa_dist;
    int pb_dist = p - (int)b;
    if (pb_dist < 0) pb_dist = -pb_dist;
    int pc_dist = p - (int)c;
    if (pc_dist < 0) pc_dist = -pc_dist;
    if (pa_dist <= pb_dist && pa_dist <= pc_dist) return a;
    if (pb_dist <= pc_dist) return b;
    return c;
}

void corepdf_pdf_image_free(corepdf_pdf_image_t *img) {
    if (img == NULL) return;
    free(img->colorspace);
    free(img->filter);
    free(img->data);
    memset(img, 0, sizeof(*img));
}

corepdf_status_t corepdf_image_from_jpeg(corepdf_pdf_image_t *out,
                                         const unsigned char *data, size_t len) {
    if (out == NULL || data == NULL) return COREPDF_ERR_INVALID;
    if (len < 2 || data[0] != 0xFFu || data[1] != 0xD8u) return COREPDF_ERR_PARSE;
    uint64_t width = 0;
    uint64_t height = 0;
    uint64_t precision = 0;
    const char *cs = "/DeviceRGB";
    bool found = false;
    size_t i = 2;
    while (i < len) {
        if (data[i] != 0xFFu) {
            i++;
            continue;
        }
        i++;
        if (i >= len) return COREPDF_ERR_PARSE;
        if (data[i] == 0u || data[i] == 0xFFu) {
            i++;
            continue;
        }
        unsigned int marker = data[i];
        if (marker == 192u || marker == 193u || marker == 194u) {
            /* Need bytes i+3..i+8; subtraction form cannot overflow. */
            if (len - i <= 8) return COREPDF_ERR_PARSE;
            precision = data[i + 3];
            height = be16_at(data, i + 4);
            width = be16_at(data, i + 6);
            unsigned int comps = data[i + 8];
            if (precision == 0 || width == 0 || height == 0) return COREPDF_ERR_PARSE;
            if (comps == 1) {
                cs = "/DeviceGray";
            } else if (comps == 3) {
                cs = "/DeviceRGB";
            } else if (comps == 4) {
                cs = "/DeviceCMYK";
            } else {
                return COREPDF_ERR_PARSE;
            }
            if (!has_eoi(data, len, i + 1)) return COREPDF_ERR_PARSE;
            found = true;
            break;
        }
        if (marker == 217u) return COREPDF_ERR_PARSE; /* EOI before SOF */
        if (marker == 218u) return COREPDF_ERR_PARSE; /* SOS before SOF */
        if (marker == 1u || (marker >= 208u && marker <= 215u)) {
            i++;
            continue;
        }
        if (len - i <= 2) return COREPDF_ERR_PARSE;
        unsigned int seglen = be16_at(data, i + 1);
        if (seglen < 2) return COREPDF_ERR_PARSE;
        i += 1 + (size_t)seglen;
    }
    if (!found) return COREPDF_ERR_PARSE;

    corepdf_pdf_image_t tmp;
    memset(&tmp, 0, sizeof(tmp));
    tmp.w = width;
    tmp.h = height;
    tmp.bpc = precision;
    tmp.colorspace = dup_cstr(cs);
    if (tmp.colorspace == NULL) return COREPDF_ERR_NOMEM;
    tmp.filter = dup_cstr("/DCTDecode");
    if (tmp.filter == NULL) {
        corepdf_pdf_image_free(&tmp);
        return COREPDF_ERR_NOMEM;
    }
    tmp.data = (unsigned char *)malloc(len);
    if (tmp.data == NULL) {
        corepdf_pdf_image_free(&tmp);
        return COREPDF_ERR_NOMEM;
    }
    memcpy(tmp.data, data, len);
    tmp.len = len;
    *out = tmp;
    return COREPDF_OK;
}

corepdf_status_t corepdf_image_from_png(corepdf_pdf_image_t *out,
                                        const unsigned char *data, size_t len) {
    if (out == NULL || data == NULL) return COREPDF_ERR_INVALID;
    static const unsigned char sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (len < 8 || memcmp(data, sig, 8) != 0) return COREPDF_ERR_PARSE;

    uint64_t w = 0;
    uint64_t h = 0;
    uint64_t colortype = 0;
    const char *cs = "/DeviceRGB";
    bool seen_ihdr = false;
    bool seen_idat = false;
    bool seen_iend = false;
    corepdf_buf_t idat;
    corepdf_buf_init(&idat);
    corepdf_status_t st = COREPDF_OK;
    size_t pos = 8;
    while (pos < len && !seen_iend) {
        if (len - pos < 8) {
            st = COREPDF_ERR_PARSE;
            goto done;
        }
        uint32_t clen = be32_at(data, pos);
        /* Chunk is 4 len + 4 type + clen data + 4 CRC. */
        size_t remaining = len - pos;
        if (remaining < 12 || (uint64_t)clen > (uint64_t)(remaining - 12)) {
            st = COREPDF_ERR_PARSE;
            goto done;
        }
        const unsigned char *ctype = data + pos + 4;
        if (memcmp(ctype, "IHDR", 4) == 0) {
            if (clen != 13) {
                st = COREPDF_ERR_PARSE;
                goto done;
            }
            w = be32_at(data, pos + 8);
            h = be32_at(data, pos + 12);
            uint64_t bitdepth = data[pos + 16];
            colortype = data[pos + 17];
            uint64_t compression = data[pos + 18];
            uint64_t filter_method = data[pos + 19];
            uint64_t interlace = data[pos + 20];
            if (w == 0 || h == 0 || w > 16777216u || h > 16777216u) {
                st = COREPDF_ERR_PARSE;
                goto done;
            }
            if (bitdepth != 8 || compression != 0 || filter_method != 0 || interlace != 0) {
                st = COREPDF_ERR_PARSE;
                goto done;
            }
            if (colortype == 0) {
                cs = "/DeviceGray";
            } else if (colortype == 2 || colortype == 6) {
                cs = "/DeviceRGB";
            } else {
                st = COREPDF_ERR_PARSE;
                goto done;
            }
            seen_ihdr = true;
        } else if (memcmp(ctype, "IDAT", 4) == 0) {
            if (!seen_ihdr) {
                st = COREPDF_ERR_PARSE;
                goto done;
            }
            seen_idat = true;
            st = corepdf_buf_push_bytes(&idat, data + pos + 8, (size_t)clen);
            if (st != COREPDF_OK) goto done;
        } else if (memcmp(ctype, "IEND", 4) == 0) {
            seen_iend = true;
        }
        /* CRC bytes are skipped without verification (Blood limitation). */
        pos += 12 + (size_t)clen;
    }
    if (!seen_ihdr || !seen_idat) {
        st = COREPDF_ERR_PARSE;
        goto done;
    }
    {
        size_t bpp = (colortype == 0) ? 1u : (colortype == 2) ? 3u : 4u;
        size_t ws = (size_t)w;
        size_t hs = (size_t)h;
        size_t stride = 0;
        size_t row_bytes = 0; /* stride + 1 (filter byte) */
        size_t expected = 0;
        size_t out_len = 0;
        size_t out_row = 0;
        if (!mul_size_checked(ws, bpp, &stride) || stride == SIZE_MAX ||
            !mul_size_checked(hs, stride + 1, &expected)) {
            st = COREPDF_ERR_PARSE;
            goto done;
        }
        row_bytes = stride + 1;
        if (expected > PNG_MAX_RAW_BYTES) {
            st = COREPDF_ERR_PARSE;
            goto done;
        }
        if (colortype == 6) {
            if (!mul_size_checked(ws, 3, &out_row) ||
                !mul_size_checked(hs, out_row, &out_len)) {
                st = COREPDF_ERR_PARSE;
                goto done;
            }
        } else {
            out_row = stride;
            if (!mul_size_checked(hs, stride, &out_len)) {
                st = COREPDF_ERR_PARSE;
                goto done;
            }
        }
        /* Stream the inflated rows through reusable row buffers instead
         * of allocating the whole inflated image. Unfiltering runs in
         * place in the row buffer (left predictors are already-decoded
         * bytes there). Gray/RGB rows read `prev` from the output row
         * above, so one row buffer suffices; RGBA needs two ping-pong
         * buffers because the stripped output row cannot serve as the
         * next row's predictor. */
        unsigned char *row_a = (unsigned char *)malloc(row_bytes);
        unsigned char *row_b = NULL;
        if (colortype == 6) row_b = (unsigned char *)malloc(row_bytes);
        unsigned char *img_data = (unsigned char *)malloc(out_len != 0 ? out_len : 1);
        if (row_a == NULL || (colortype == 6 && row_b == NULL) || img_data == NULL) {
            free(row_a);
            free(row_b);
            free(img_data);
            st = COREPDF_ERR_NOMEM;
            goto done;
        }
        png_inflater_t inf;
        st = png_inflater_init(&inf, idat.data, idat.len);
        if (st != COREPDF_OK) {
            free(row_a);
            free(row_b);
            free(img_data);
            goto done;
        }
        unsigned char *cur_buf = row_a;
        unsigned char *prev_buf = row_b; /* RGBA only; swapped per row */
        st = COREPDF_OK;
        for (size_t y = 0; y < hs; y++) {
            st = png_inflater_fill(&inf, cur_buf, row_bytes);
            if (st != COREPDF_OK) break;
            unsigned int ftype = cur_buf[0];
            if (ftype > 4) {
                st = COREPDF_ERR_PARSE;
                break;
            }
            unsigned char *cur = cur_buf + 1;
            const unsigned char *prev = NULL;
            if (y > 0) {
                prev = (colortype == 6) ? prev_buf + 1 : img_data + (y - 1) * out_row;
            }
            if (ftype == 1) {
                for (size_t idx = bpp; idx < stride; idx++) {
                    cur[idx] = (unsigned char)(cur[idx] + cur[idx - bpp]);
                }
            } else if (ftype == 2) {
                if (prev != NULL) {
                    for (size_t idx = 0; idx < stride; idx++) {
                        cur[idx] = (unsigned char)(cur[idx] + prev[idx]);
                    }
                }
            } else if (ftype == 3) {
                for (size_t idx = 0; idx < stride; idx++) {
                    unsigned int left = (idx >= bpp) ? cur[idx - bpp] : 0u;
                    unsigned int up = (prev != NULL) ? prev[idx] : 0u;
                    cur[idx] = (unsigned char)(cur[idx] + (left + up) / 2);
                }
            } else if (ftype == 4) {
                for (size_t idx = 0; idx < stride; idx++) {
                    unsigned int left = (idx >= bpp) ? cur[idx - bpp] : 0u;
                    unsigned int up = (prev != NULL) ? prev[idx] : 0u;
                    unsigned int up_left =
                        (idx >= bpp && prev != NULL) ? prev[idx - bpp] : 0u;
                    cur[idx] = (unsigned char)(cur[idx] + paeth_pred(left, up, up_left));
                }
            }
            /* ftype 0: predictor is 0, cur already holds the row. */
            if (colortype == 6) {
                unsigned char *dst = img_data + y * out_row;
                for (size_t px = 0; px < ws; px++) {
                    dst[px * 3] = cur[px * 4];
                    dst[px * 3 + 1] = cur[px * 4 + 1];
                    dst[px * 3 + 2] = cur[px * 4 + 2];
                }
                unsigned char *tmp_buf = prev_buf;
                prev_buf = cur_buf;
                cur_buf = tmp_buf;
            } else {
                memcpy(img_data + y * out_row, cur, stride);
            }
        }
        if (st == COREPDF_OK) st = png_inflater_finish(&inf);
        inflateEnd(&inf.zs);
        free(row_a);
        free(row_b);
        if (st != COREPDF_OK) {
            free(img_data);
            goto done;
        }
        corepdf_pdf_image_t tmp;
        memset(&tmp, 0, sizeof(tmp));
        tmp.w = w;
        tmp.h = h;
        tmp.bpc = 8;
        tmp.colorspace = dup_cstr(cs);
        tmp.filter = dup_cstr("/FlateDecode");
        tmp.data = img_data;
        tmp.len = out_len;
        if (tmp.colorspace == NULL || tmp.filter == NULL) {
            corepdf_pdf_image_free(&tmp);
            st = COREPDF_ERR_NOMEM;
            goto done;
        }
        *out = tmp;
    }
done:
    corepdf_buf_free(&idat);
    return st;
}

static const char *name_without_slash(const char *name) {
    return (name != NULL && name[0] == '/') ? name + 1 : name;
}

/* Push "/Name" for a colorspace/filter given with or without '/'. */
static corepdf_status_t push_slash_name(corepdf_buf_t *buf, const char *name) {
    corepdf_status_t st = corepdf_buf_push_byte(buf, (unsigned char)'/');
    if (st != COREPDF_OK) return st;
    return corepdf_buf_push_str(buf, name_without_slash(name));
}

corepdf_status_t corepdf_image_dict_inner(corepdf_buf_t *buf,
                                          const corepdf_pdf_image_t *img,
                                          const char *colorspace) {
    if (buf == NULL || img == NULL) return COREPDF_ERR_INVALID;
    const char *cs = (colorspace != NULL && colorspace[0] != '\0') ? colorspace
                                                                   : img->colorspace;
    if (cs == NULL || name_without_slash(cs)[0] == '\0') return COREPDF_ERR_INVALID;
    corepdf_status_t st = corepdf_buf_push_fmt(
        buf,
        "/Type /XObject /Subtype /Image /Width %llu /Height %llu /ColorSpace ",
        (unsigned long long)img->w, (unsigned long long)img->h);
    if (st != COREPDF_OK) return st;
    st = push_slash_name(buf, cs);
    if (st != COREPDF_OK) return st;
    st = corepdf_buf_push_fmt(buf, " /BitsPerComponent %llu",
                              (unsigned long long)img->bpc);
    if (st != COREPDF_OK) return st;
    /* The assembler adds /Filter /FlateDecode itself (compress=true), so
     * FlateDecode images omit it here, exactly as in Blood. */
    if (img->filter != NULL && img->filter[0] != '\0' &&
        !is_flate_filter(img->filter) && name_without_slash(img->filter)[0] != '\0') {
        st = corepdf_buf_push_str(buf, " /Filter ");
        if (st != COREPDF_OK) return st;
        st = push_slash_name(buf, img->filter);
        if (st != COREPDF_OK) return st;
    }
    return COREPDF_OK;
}

corepdf_status_t corepdf_add_image_obj(corepdf_doc_t *doc,
                                       const corepdf_pdf_image_t *img,
                                       const char *colorspace, uint64_t *out_id) {
    if (doc == NULL || img == NULL || out_id == NULL) return COREPDF_ERR_INVALID;
    if (img->data == NULL && img->len != 0) return COREPDF_ERR_INVALID;
    corepdf_buf_t dict;
    corepdf_buf_init(&dict);
    /* One reserve covers a typical image dict (about 110 bytes plus
     * id and name digits); growth still handles longer names. */
    corepdf_status_t st = corepdf_buf_reserve(&dict, 192);
    if (st == COREPDF_OK) st = corepdf_image_dict_inner(&dict, img, colorspace);
    if (st == COREPDF_OK) st = corepdf_buf_push_byte(&dict, (unsigned char)'\0');
    if (st != COREPDF_OK) {
        corepdf_buf_free(&dict);
        return st;
    }
    /* doc_add_stream_obj copies the stream bytes. */
    bool compress = is_flate_filter(img->filter);
    st = corepdf_doc_add_stream_obj(doc, (const char *)dict.data, img->data,
                                    img->len, compress, out_id);
    corepdf_buf_free(&dict);
    return st;
}

corepdf_status_t corepdf_image_name(corepdf_buf_t *buf, uint64_t n) {
    if (buf == NULL) return COREPDF_ERR_INVALID;
    return corepdf_buf_push_fmt(buf, "Im%llu", (unsigned long long)n);
}

corepdf_status_t corepdf_push_draw_image_ops(corepdf_buf_t *buf, const char *name,
                                             double x, double y, double w, double h) {
    if (buf == NULL || name == NULL || name[0] == '\0') return COREPDF_ERR_INVALID;
    corepdf_status_t st = corepdf_buf_push_str(buf, "q\n");
    if (st != COREPDF_OK) return st;
    st = corepdf_push_fmt_num(buf, w);
    if (st != COREPDF_OK) return st;
    st = corepdf_buf_push_str(buf, " 0 0 ");
    if (st != COREPDF_OK) return st;
    st = corepdf_push_fmt_num(buf, h);
    if (st != COREPDF_OK) return st;
    st = corepdf_buf_push_str(buf, " ");
    if (st != COREPDF_OK) return st;
    st = corepdf_push_fmt_num(buf, x);
    if (st != COREPDF_OK) return st;
    st = corepdf_buf_push_str(buf, " ");
    if (st != COREPDF_OK) return st;
    st = corepdf_push_fmt_num(buf, y);
    if (st != COREPDF_OK) return st;
    st = corepdf_buf_push_str(buf, " cm\n/");
    if (st != COREPDF_OK) return st;
    st = corepdf_buf_push_str(buf, name);
    if (st != COREPDF_OK) return st;
    return corepdf_buf_push_str(buf, " Do\nQ\n");
}
