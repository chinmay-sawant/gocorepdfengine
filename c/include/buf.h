#ifndef COREPDF_BUF_H
#define COREPDF_BUF_H

#include <stddef.h>
#include <stdint.h>
#include "status.h"

/* Growable byte buffer. This is the C replacement for Blood's Vec<u8> /
 * std.bytes.Bytes and Go's bytes.Buffer: binary-safe (data + len, never
 * assume NUL termination), capacity doubles on growth, always resettable
 * for reuse in hot loops (phase 6). A zeroed buffer is a valid empty
 * buffer; buf_init is provided for symmetry. */
typedef struct corepdf_buf {
    unsigned char *data; /* owned, may be NULL when cap == 0 */
    size_t len;
    size_t cap;
} corepdf_buf_t;

void corepdf_buf_init(corepdf_buf_t *buf);
void corepdf_buf_free(corepdf_buf_t *buf);   /* frees storage, zeroes struct */
void corepdf_buf_reset(corepdf_buf_t *buf);  /* len = 0, keeps capacity */

corepdf_status_t corepdf_buf_reserve(corepdf_buf_t *buf, size_t extra);
corepdf_status_t corepdf_buf_push_byte(corepdf_buf_t *buf, unsigned char byte);
corepdf_status_t corepdf_buf_push_bytes(corepdf_buf_t *buf, const void *data, size_t len);
corepdf_status_t corepdf_buf_push_str(corepdf_buf_t *buf, const char *text);
corepdf_status_t corepdf_buf_push_fmt(corepdf_buf_t *buf, const char *fmt, ...);
corepdf_status_t corepdf_buf_clone(corepdf_buf_t *dst, const corepdf_buf_t *src);

#endif /* COREPDF_BUF_H */
