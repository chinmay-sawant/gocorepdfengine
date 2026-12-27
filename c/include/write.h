#ifndef COREPDF_WRITE_H
#define COREPDF_WRITE_H

#include <stddef.h>
#include <stdint.h>
#include "buf.h"
#include "status.h"

/* Low-level PDF syntax helpers (Blood write.blood). All append to buf. */
corepdf_status_t corepdf_push_ref(corepdf_buf_t *buf, uint64_t id); /* "12 0 R" */
/* Round to 2 decimals, trim trailing zeros/dot (100.0->"100", 0.5->"0.5"). */
corepdf_status_t corepdf_push_fmt_num(corepdf_buf_t *buf, double value);
/* Literal string "(...)" with PDF escapes; bytes >= 128 and < 32 as octal. */
corepdf_status_t corepdf_push_pdf_string(corepdf_buf_t *buf, const char *text);
corepdf_status_t corepdf_push_hex_string(corepdf_buf_t *buf, const unsigned char *data, size_t len);

#endif /* COREPDF_WRITE_H */
