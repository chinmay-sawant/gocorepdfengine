#ifndef COREPDF_TYPES_H
#define COREPDF_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "buf.h"
#include "status.h"

/* Mode flags (same values as blood/types.blood and the Go engine modes). */
#define COREPDF_MODE_PDF20 1u
#define COREPDF_MODE_PDFA4 2u
#define COREPDF_MODE_PDFUA2 4u
#define COREPDF_MODE_EMBED_FONTS 8u
typedef uint32_t corepdf_mode_t;

enum corepdf_align {
    COREPDF_ALIGN_LEFT = 0,
    COREPDF_ALIGN_CENTER = 1,
    COREPDF_ALIGN_RIGHT = 2
};

typedef struct corepdf_rgb {
    double r, g, b; /* 0..1 (Blood RGB) */
} corepdf_rgb_t;

typedef struct corepdf_point {
    double x, y;
} corepdf_point_t;

typedef struct corepdf_rect {
    double x, y, w, h;
} corepdf_rect_t;

/* One PDF object. dict is the dict INNER text WITHOUT the surrounding
 * << >> and WITHOUT /Length (doc.c assembler adds them). stream is owned
 * and is the RAW bytes; when compress is true the assembler zlib-deflates
 * it (level 1) and adds /Filter /FlateDecode. */
typedef struct corepdf_obj {
    uint64_t id;
    char *dict;               /* owned, NUL-terminated */
    unsigned char *stream;    /* owned, may be NULL */
    size_t stream_len;
    bool is_stream;
    bool compress;
} corepdf_obj_t;

typedef struct corepdf_doc {
    corepdf_mode_t mode;
    uint64_t next_id;         /* next id to allocate, first id is 1 */
    uint64_t catalog_id;
    uint64_t pages_id;
    corepdf_obj_t *objects;   /* owned array, kept sorted by id */
    size_t n_objects;
    size_t cap_objects;
} corepdf_doc_t;

typedef struct corepdf_font_res {
    char *name; /* owned, e.g. "F1" */
    uint64_t obj;
} corepdf_font_res_t;

typedef struct corepdf_image_res {
    char *name; /* owned */
    uint64_t obj;
} corepdf_image_res_t;

typedef struct corepdf_page_spec {
    double w, h;
    corepdf_buf_t content;              /* content-stream bytes */
    corepdf_font_res_t *fonts;          /* owned array */
    size_t n_fonts;
    corepdf_image_res_t *images;        /* owned array */
    size_t n_images;
    uint64_t *annots;                   /* owned array of object ids */
    size_t n_annots;
    int64_t struct_parents;             /* -1 = none */
    bool tabs_s;
    char *colorspace_extra;             /* owned, may be NULL */
} corepdf_page_spec_t;

corepdf_status_t corepdf_page_spec_init(corepdf_page_spec_t *spec, double w, double h);
void corepdf_page_spec_free(corepdf_page_spec_t *spec); /* frees owned arrays/strings */
corepdf_status_t corepdf_font_res_clone_vec(const corepdf_font_res_t *src, size_t n,
                                            corepdf_font_res_t **out);
corepdf_status_t corepdf_image_res_clone_vec(const corepdf_image_res_t *src, size_t n,
                                             corepdf_image_res_t **out);
void corepdf_font_res_free_vec(corepdf_font_res_t *vec, size_t n);
void corepdf_image_res_free_vec(corepdf_image_res_t *vec, size_t n);

#endif /* COREPDF_TYPES_H */
