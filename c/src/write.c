#include "write.h"

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

corepdf_status_t corepdf_push_ref(corepdf_buf_t *buf, uint64_t id) {
    return corepdf_buf_push_fmt(buf, "%llu 0 R", (unsigned long long)id);
}

corepdf_status_t corepdf_push_fmt_num(corepdf_buf_t *buf, double value) {
    if (buf == NULL) return COREPDF_ERR_INVALID;
    /* Round to 2 decimals via scaled integer (Blood/Go fmt_num). */
    double scaled_d = value * 100.0;
    if (!(scaled_d > -9.0e18 && scaled_d < 9.0e18)) return COREPDF_ERR_RANGE;
    long long scaled = llround(scaled_d);
    if (scaled == 0) return corepdf_buf_push_str(buf, "0");
    bool neg = scaled < 0;
    unsigned long long mag = neg ? (unsigned long long)(-scaled) : (unsigned long long)scaled;
    unsigned long long int_part = mag / 100;
    unsigned int frac = (unsigned int)(mag % 100);
    corepdf_status_t st = COREPDF_OK;
    if (neg) st = corepdf_buf_push_byte(buf, (unsigned char)'-');
    if (st == COREPDF_OK) st = corepdf_buf_push_fmt(buf, "%llu", (unsigned long long)int_part);
    if (st != COREPDF_OK) return st;
    if (frac == 0) return COREPDF_OK;
    if (frac % 10 == 0) return corepdf_buf_push_fmt(buf, ".%u", frac / 10);
    if (frac < 10) return corepdf_buf_push_fmt(buf, ".0%u", frac);
    return corepdf_buf_push_fmt(buf, ".%u", frac);
}

static corepdf_status_t push_octal3(corepdf_buf_t *buf, unsigned int byte) {
    char tmp[4];
    tmp[0] = (char)('0' + (int)((byte >> 6) & 7u));
    tmp[1] = (char)('0' + (int)((byte >> 3) & 7u));
    tmp[2] = (char)('0' + (int)(byte & 7u));
    tmp[3] = '\0';
    corepdf_status_t st = corepdf_buf_push_byte(buf, (unsigned char)'\\');
    if (st != COREPDF_OK) return st;
    return corepdf_buf_push_str(buf, tmp);
}

corepdf_status_t corepdf_push_pdf_string(corepdf_buf_t *buf, const char *text) {
    if (buf == NULL || text == NULL) return COREPDF_ERR_INVALID;
    corepdf_status_t st = corepdf_buf_push_byte(buf, (unsigned char)'(');
    if (st != COREPDF_OK) return st;
    for (const unsigned char *p = (const unsigned char *)text; *p != '\0'; p++) {
        unsigned char ch = *p;
        const char *esc = NULL;
        switch (ch) {
            case '(': esc = "\\("; break;
            case ')': esc = "\\)"; break;
            case '\\': esc = "\\\\"; break;
            case '\n': esc = "\\n"; break;
            case '\r': esc = "\\r"; break;
            case '\t': esc = "\\t"; break;
            default: break;
        }
        if (esc != NULL) {
            st = corepdf_buf_push_str(buf, esc);
        } else if (ch < 32 || ch >= 128) {
            st = push_octal3(buf, ch);
        } else {
            st = corepdf_buf_push_byte(buf, ch);
        }
        if (st != COREPDF_OK) return st;
    }
    return corepdf_buf_push_byte(buf, (unsigned char)')');
}

corepdf_status_t corepdf_push_hex_string(corepdf_buf_t *buf, const unsigned char *data, size_t len) {
    static const char digits[] = "0123456789ABCDEF";
    if (buf == NULL || (data == NULL && len != 0)) return COREPDF_ERR_INVALID;
    corepdf_status_t st = corepdf_buf_push_byte(buf, (unsigned char)'<');
    if (st != COREPDF_OK) return st;
    for (size_t i = 0; i < len; i++) {
        unsigned char pair[2];
        pair[0] = (unsigned char)digits[(data[i] >> 4) & 0xF];
        pair[1] = (unsigned char)digits[data[i] & 0xF];
        st = corepdf_buf_push_bytes(buf, pair, 2);
        if (st != COREPDF_OK) return st;
    }
    return corepdf_buf_push_byte(buf, (unsigned char)'>');
}
