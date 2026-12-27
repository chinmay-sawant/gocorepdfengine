#include "buf.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void corepdf_buf_init(corepdf_buf_t *buf) {
    if (buf == NULL) return;
    buf->data = NULL;
    buf->len = 0;
    buf->cap = 0;
}

void corepdf_buf_free(corepdf_buf_t *buf) {
    if (buf == NULL) return;
    free(buf->data);
    buf->data = NULL;
    buf->len = 0;
    buf->cap = 0;
}

void corepdf_buf_reset(corepdf_buf_t *buf) {
    if (buf == NULL) return;
    buf->len = 0;
}

corepdf_status_t corepdf_buf_reserve(corepdf_buf_t *buf, size_t extra) {
    if (buf == NULL) return COREPDF_ERR_INVALID;
    if (extra > SIZE_MAX - buf->len) return COREPDF_ERR_RANGE;
    size_t need = buf->len + extra;
    if (need == 0) return COREPDF_OK;
    /* A hand-built buffer may claim capacity without storage (data NULL
     * with cap > 0); allocating here keeps later writes non-NULL. */
    if (need <= buf->cap && buf->data != NULL) return COREPDF_OK;
    size_t cap = buf->cap != 0 ? buf->cap : 64;
    while (cap < need) {
        if (cap > SIZE_MAX / 2) { cap = need; break; }
        cap *= 2;
    }
    unsigned char *next = (unsigned char *)realloc(buf->data, cap);
    if (next == NULL) return COREPDF_ERR_NOMEM;
    buf->data = next;
    buf->cap = cap;
    return COREPDF_OK;
}

corepdf_status_t corepdf_buf_push_byte(corepdf_buf_t *buf, unsigned char byte) {
    corepdf_status_t st = corepdf_buf_reserve(buf, 1);
    if (st != COREPDF_OK) return st;
    buf->data[buf->len++] = byte;
    return COREPDF_OK;
}

corepdf_status_t corepdf_buf_push_bytes(corepdf_buf_t *buf, const void *data, size_t len) {
    if (buf == NULL || (data == NULL && len != 0)) return COREPDF_ERR_INVALID;
    corepdf_status_t st = corepdf_buf_reserve(buf, len);
    if (st != COREPDF_OK) return st;
    if (len != 0) memcpy(buf->data + buf->len, data, len);
    buf->len += len;
    return COREPDF_OK;
}

corepdf_status_t corepdf_buf_push_str(corepdf_buf_t *buf, const char *text) {
    if (text == NULL) return COREPDF_ERR_INVALID;
    return corepdf_buf_push_bytes(buf, text, strlen(text));
}

corepdf_status_t corepdf_buf_push_fmt(corepdf_buf_t *buf, const char *fmt, ...) {
    if (buf == NULL || fmt == NULL) return COREPDF_ERR_INVALID;
    va_list ap;
    va_start(ap, fmt);
    va_list copy;
    va_copy(copy, ap);
    int needed = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    if (needed < 0) { va_end(ap); return COREPDF_ERR_INVALID; }
    corepdf_status_t st = corepdf_buf_reserve(buf, (size_t)needed + 1);
    if (st != COREPDF_OK) { va_end(ap); return st; }
    int written = vsnprintf((char *)buf->data + buf->len, (size_t)needed + 1, fmt, ap);
    va_end(ap);
    if (written < 0 || (size_t)written != (size_t)needed) return COREPDF_ERR_INVALID;
    buf->len += (size_t)written;
    return COREPDF_OK;
}

corepdf_status_t corepdf_buf_clone(corepdf_buf_t *dst, const corepdf_buf_t *src) {
    if (dst == NULL || src == NULL) return COREPDF_ERR_INVALID;
    corepdf_buf_init(dst);
    return corepdf_buf_push_bytes(dst, src->data, src->len);
}
