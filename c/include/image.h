#ifndef COREPDF_IMAGE_H
#define COREPDF_IMAGE_H

#include <stddef.h>
#include <stdint.h>
#include "buf.h"
#include "status.h"
#include "types.h"

/* Raster images (Blood image.blood, phase 2). JPEG passes through as
 * DCTDecode; PNG (8-bit gray/RGB/RGBA) is unfiltered to raw rows and
 * FlateDecode'd by the assembler. Palette/interlaced/16-bit PNGs are
 * COREPDF_ERR_PARSE. PNG CRCs are not verified (same limitation as Blood). */
typedef struct corepdf_pdf_image {
    uint64_t w, h;
    char *colorspace; /* owned, e.g. "DeviceRGB" */
    uint64_t bpc;
    char *filter; /* owned, "DCTDecode" or "FlateDecode" */
    unsigned char *data; /* owned */
    size_t len;
} corepdf_pdf_image_t;

corepdf_status_t corepdf_image_from_jpeg(corepdf_pdf_image_t *out, const unsigned char *data, size_t len);
corepdf_status_t corepdf_image_from_png(corepdf_pdf_image_t *out, const unsigned char *data, size_t len);
void corepdf_pdf_image_free(corepdf_pdf_image_t *img);
corepdf_status_t corepdf_image_dict_inner(corepdf_buf_t *buf, const corepdf_pdf_image_t *img, const char *colorspace);
corepdf_status_t corepdf_add_image_obj(corepdf_doc_t *doc, const corepdf_pdf_image_t *img,
                                       const char *colorspace, uint64_t *out_id); /* copies data */
corepdf_status_t corepdf_image_name(corepdf_buf_t *buf, uint64_t n); /* "Im<n>" */
corepdf_status_t corepdf_push_draw_image_ops(corepdf_buf_t *buf, const char *name,
                                             double x, double y, double w, double h);

#endif /* COREPDF_IMAGE_H */
