#include "content.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "write.h"

corepdf_status_t corepdf_content_init(corepdf_content_t *content) {
    if (content == NULL) return COREPDF_ERR_INVALID;
    corepdf_buf_init(&content->buf);
    return COREPDF_OK;
}

void corepdf_content_free(corepdf_content_t *content) {
    if (content == NULL) return;
    corepdf_buf_free(&content->buf);
}

const unsigned char *corepdf_content_data(const corepdf_content_t *content) {
    return content != NULL ? content->buf.data : NULL;
}

size_t corepdf_content_len(const corepdf_content_t *content) {
    return content != NULL ? content->buf.len : 0;
}

/* Append directly to c (Blood pattern: c.buf.push). On error, truncate
 * back to the pre-op length so c is byte-identical to before the call
 * (capacity may have grown; the bytes and length are untouched). */
static corepdf_status_t content_done(corepdf_content_t *c, size_t mark,
                                     corepdf_status_t st) {
    if (st != COREPDF_OK) c->buf.len = mark;
    return st;
}

/* Manual number formatting, identical output to corepdf_push_fmt_num
 * (write.c): round to 2 decimals via the scaled integer, trim trailing
 * zeros/dot. Inlined here to avoid vsnprintf per number (corepdf_push_fmt
 * does two vsnprintf passes per push_fmt_num call). */
static corepdf_status_t push_num(corepdf_buf_t *buf, double value) {
    double scaled_d = value * 100.0;
    if (!(scaled_d > -9.0e18 && scaled_d < 9.0e18)) return COREPDF_ERR_RANGE;
    long long scaled = llround(scaled_d);
    if (scaled == 0) return corepdf_buf_push_str(buf, "0");
    bool neg = scaled < 0;
    unsigned long long mag = neg ? (unsigned long long)(-scaled) : (unsigned long long)scaled;
    unsigned long long int_part = mag / 100;
    unsigned int frac = (unsigned int)(mag % 100);
    char tmp[24];
    char rev[20];
    size_t n = 0;
    size_t pos = 0;
    do {
        rev[n++] = (char)('0' + (int)(int_part % 10));
        int_part /= 10;
    } while (int_part != 0);
    if (neg) tmp[pos++] = '-';
    while (n > 0) tmp[pos++] = rev[--n];
    if (frac % 10 == 0 && frac != 0) {
        tmp[pos++] = '.';
        tmp[pos++] = (char)('0' + (int)(frac / 10));
    } else if (frac < 10 && frac != 0) {
        tmp[pos++] = '.';
        tmp[pos++] = '0';
        tmp[pos++] = (char)('0' + (int)frac);
    } else if (frac != 0) {
        tmp[pos++] = '.';
        tmp[pos++] = (char)('0' + (int)(frac / 10));
        tmp[pos++] = (char)('0' + (int)(frac % 10));
    }
    return corepdf_buf_push_bytes(buf, tmp, pos);
}

/* Decimal uint64 without printf (push_fmt does two vsnprintf passes). */
static corepdf_status_t push_u64(corepdf_buf_t *buf, uint64_t value) {
    char rev[20];
    char tmp[20];
    size_t n = 0;
    size_t pos = 0;
    do {
        rev[n++] = (char)('0' + (int)(value % 10));
        value /= 10;
    } while (value != 0);
    while (n > 0) tmp[pos++] = rev[--n];
    return corepdf_buf_push_bytes(buf, tmp, pos);
}

/* Decode one UTF-8 codepoint at p (p[0] != '\0'). Continuation bytes are
 * validated one at a time before the next byte is read, so a truncated
 * sequence at the terminating NUL is never read past. Strict: rejects
 * overlong forms, surrogates, and values above U+10FFFF. */
static corepdf_status_t decode_utf8(const unsigned char *p, size_t *out_len,
                                    uint32_t *out_cp) {
    unsigned char b0 = p[0];
    if (b0 < 0x80u) {
        *out_len = 1;
        *out_cp = (uint32_t)b0;
        return COREPDF_OK;
    }
    if (b0 >= 0xC2u && b0 <= 0xDFu) {
        unsigned char b1 = p[1];
        if ((b1 & 0xC0u) != 0x80u) return COREPDF_ERR_PARSE;
        *out_len = 2;
        *out_cp = ((uint32_t)(b0 & 0x1Fu) << 6) | (uint32_t)(b1 & 0x3Fu);
        return COREPDF_OK;
    }
    if (b0 >= 0xE0u && b0 <= 0xEFu) {
        unsigned char b1 = p[1];
        if ((b1 & 0xC0u) != 0x80u) return COREPDF_ERR_PARSE;
        if (b0 == 0xE0u && b1 < 0xA0u) return COREPDF_ERR_PARSE;
        if (b0 == 0xEDu && b1 > 0x9Fu) return COREPDF_ERR_PARSE;
        unsigned char b2 = p[2];
        if ((b2 & 0xC0u) != 0x80u) return COREPDF_ERR_PARSE;
        *out_len = 3;
        *out_cp = ((uint32_t)(b0 & 0x0Fu) << 12) | ((uint32_t)(b1 & 0x3Fu) << 6) |
                  (uint32_t)(b2 & 0x3Fu);
        return COREPDF_OK;
    }
    if (b0 >= 0xF0u && b0 <= 0xF4u) {
        unsigned char b1 = p[1];
        if ((b1 & 0xC0u) != 0x80u) return COREPDF_ERR_PARSE;
        if (b0 == 0xF0u && b1 < 0x90u) return COREPDF_ERR_PARSE;
        if (b0 == 0xF4u && b1 > 0x8Fu) return COREPDF_ERR_PARSE;
        unsigned char b2 = p[2];
        if ((b2 & 0xC0u) != 0x80u) return COREPDF_ERR_PARSE;
        unsigned char b3 = p[3];
        if ((b3 & 0xC0u) != 0x80u) return COREPDF_ERR_PARSE;
        *out_len = 4;
        *out_cp = ((uint32_t)(b0 & 0x07u) << 18) | ((uint32_t)(b1 & 0x3Fu) << 12) |
                  ((uint32_t)(b2 & 0x3Fu) << 6) | (uint32_t)(b3 & 0x3Fu);
        return COREPDF_OK;
    }
    return COREPDF_ERR_PARSE;
}

corepdf_status_t corepdf_c_bt(corepdf_content_t *c) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    return corepdf_buf_push_str(&c->buf, "BT\n");
}

corepdf_status_t corepdf_c_et(corepdf_content_t *c) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    return corepdf_buf_push_str(&c->buf, "ET\n");
}

corepdf_status_t corepdf_c_tf(corepdf_content_t *c, const char *name, double size) {
    if (c == NULL || name == NULL) return COREPDF_ERR_INVALID;
    size_t mark = c->buf.len;
    corepdf_status_t st = corepdf_buf_push_str(&c->buf, "/");
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, name);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, size);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " Tf\n");
    return content_done(c, mark, st);
}

corepdf_status_t corepdf_c_td(corepdf_content_t *c, double tx, double ty) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    size_t mark = c->buf.len;
    corepdf_status_t st = push_num(&c->buf, tx);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, ty);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " Td\n");
    return content_done(c, mark, st);
}

corepdf_status_t corepdf_c_tj(corepdf_content_t *c, const char *text) {
    if (c == NULL || text == NULL) return COREPDF_ERR_INVALID;
    size_t mark = c->buf.len;
    corepdf_status_t st = corepdf_push_pdf_string(&c->buf, text);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " Tj\n");
    return content_done(c, mark, st);
}

corepdf_status_t corepdf_c_tj_cid(corepdf_content_t *c, const char *text) {
    if (c == NULL || text == NULL) return COREPDF_ERR_INVALID;
    static const char hexd[] = "0123456789ABCDEF";
    size_t mark = c->buf.len;
    /* Reserve for the hex expansion (<=4 chars per text byte, plus the
     * "<" / "> Tj\n" framing) so the loop is growth-free. */
    size_t blen = strlen(text);
    corepdf_status_t st = COREPDF_OK;
    if (blen <= (SIZE_MAX - 8) / 4) st = corepdf_buf_reserve(&c->buf, blen * 4 + 8);
    if (st == COREPDF_OK) st = corepdf_buf_push_byte(&c->buf, (unsigned char)'<');
    const unsigned char *p = (const unsigned char *)text;
    while (st == COREPDF_OK && *p != '\0') {
        size_t clen = 0;
        uint32_t cp = 0;
        st = decode_utf8(p, &clen, &cp);
        if (st != COREPDF_OK) break;
        if (cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
            st = COREPDF_ERR_PARSE;
            break;
        }
        /* "%04llX" by hand: zero-pad to a minimum of 4 hex digits. */
        char rev[6];
        char out[6];
        size_t n = 0;
        uint32_t x = cp;
        do {
            rev[n++] = hexd[x & 0xFu];
            x >>= 4;
        } while (x != 0);
        size_t total = n < 4 ? 4 : n;
        size_t pos = 0;
        for (size_t i = n; i < total; i++) out[pos++] = '0';
        while (n > 0) out[pos++] = rev[--n];
        st = corepdf_buf_push_bytes(&c->buf, out, total);
        p += clen;
    }
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, "> Tj\n");
    return content_done(c, mark, st);
}

corepdf_status_t corepdf_c_tm(corepdf_content_t *c, double a, double b, double cc,
                              double dd, double e, double f) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    size_t mark = c->buf.len;
    corepdf_status_t st = push_num(&c->buf, a);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, b);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, cc);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, dd);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, e);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, f);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " Tm\n");
    return content_done(c, mark, st);
}

corepdf_status_t corepdf_c_tl(corepdf_content_t *c, double leading) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    size_t mark = c->buf.len;
    corepdf_status_t st = push_num(&c->buf, leading);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " TL\n");
    return content_done(c, mark, st);
}

corepdf_status_t corepdf_c_re(corepdf_content_t *c, double x, double y, double w,
                              double h) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    size_t mark = c->buf.len;
    corepdf_status_t st = push_num(&c->buf, x);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, y);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, w);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, h);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " re\n");
    return content_done(c, mark, st);
}

corepdf_status_t corepdf_c_m(corepdf_content_t *c, double x, double y) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    size_t mark = c->buf.len;
    corepdf_status_t st = push_num(&c->buf, x);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, y);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " m\n");
    return content_done(c, mark, st);
}

corepdf_status_t corepdf_c_l(corepdf_content_t *c, double x, double y) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    size_t mark = c->buf.len;
    corepdf_status_t st = push_num(&c->buf, x);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, y);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " l\n");
    return content_done(c, mark, st);
}

corepdf_status_t corepdf_c_h(corepdf_content_t *c) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    return corepdf_buf_push_str(&c->buf, "h\n");
}

corepdf_status_t corepdf_c_s(corepdf_content_t *c) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    return corepdf_buf_push_str(&c->buf, "s\n");
}

corepdf_status_t corepdf_c_S(corepdf_content_t *c) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    return corepdf_buf_push_str(&c->buf, "S\n");
}

corepdf_status_t corepdf_c_f(corepdf_content_t *c) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    return corepdf_buf_push_str(&c->buf, "f\n");
}

corepdf_status_t corepdf_c_w(corepdf_content_t *c, double width) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    size_t mark = c->buf.len;
    corepdf_status_t st = push_num(&c->buf, width);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " w\n");
    return content_done(c, mark, st);
}

corepdf_status_t corepdf_c_rg(corepdf_content_t *c, double r, double g, double b) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    size_t mark = c->buf.len;
    corepdf_status_t st = push_num(&c->buf, r);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, g);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, b);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " rg\n");
    return content_done(c, mark, st);
}

corepdf_status_t corepdf_c_RG(corepdf_content_t *c, double r, double g, double b) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    size_t mark = c->buf.len;
    corepdf_status_t st = push_num(&c->buf, r);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, g);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, b);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " RG\n");
    return content_done(c, mark, st);
}

corepdf_status_t corepdf_c_g(corepdf_content_t *c, double gray) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    size_t mark = c->buf.len;
    corepdf_status_t st = push_num(&c->buf, gray);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " g\n");
    return content_done(c, mark, st);
}

corepdf_status_t corepdf_c_q(corepdf_content_t *c) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    return corepdf_buf_push_str(&c->buf, "q\n");
}

corepdf_status_t corepdf_c_Q(corepdf_content_t *c) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    return corepdf_buf_push_str(&c->buf, "Q\n");
}

corepdf_status_t corepdf_c_cm(corepdf_content_t *c, double a, double b, double cc,
                              double dd, double e, double f) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    size_t mark = c->buf.len;
    corepdf_status_t st = push_num(&c->buf, a);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, b);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, cc);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, dd);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, e);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " ");
    if (st == COREPDF_OK) st = push_num(&c->buf, f);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " cm\n");
    return content_done(c, mark, st);
}

corepdf_status_t corepdf_c_do(corepdf_content_t *c, const char *name) {
    if (c == NULL || name == NULL) return COREPDF_ERR_INVALID;
    size_t mark = c->buf.len;
    corepdf_status_t st = corepdf_buf_push_str(&c->buf, "/");
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, name);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " Do\n");
    return content_done(c, mark, st);
}

corepdf_status_t corepdf_c_bdc(corepdf_content_t *c, const char *tag, uint64_t mcid) {
    if (c == NULL || tag == NULL) return COREPDF_ERR_INVALID;
    size_t mark = c->buf.len;
    corepdf_status_t st = corepdf_buf_push_str(&c->buf, "/");
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, tag);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " <</MCID ");
    if (st == COREPDF_OK) st = push_u64(&c->buf, mcid);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, ">> BDC\n");
    return content_done(c, mark, st);
}

corepdf_status_t corepdf_c_bmc(corepdf_content_t *c, const char *tag) {
    if (c == NULL || tag == NULL) return COREPDF_ERR_INVALID;
    size_t mark = c->buf.len;
    corepdf_status_t st = corepdf_buf_push_str(&c->buf, "/");
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, tag);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(&c->buf, " BMC\n");
    return content_done(c, mark, st);
}

corepdf_status_t corepdf_c_emc(corepdf_content_t *c) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    return corepdf_buf_push_str(&c->buf, "EMC\n");
}

corepdf_status_t corepdf_c_artifact_top(corepdf_content_t *c) {
    if (c == NULL) return COREPDF_ERR_INVALID;
    return corepdf_buf_push_str(&c->buf,
                                "/Artifact << /Attached [/Top] /Type /Pagination >> BDC\n");
}
