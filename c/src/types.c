#include "types.h"

#include <stdlib.h>
#include <string.h>

static char *dup_str(const char *s) {
    if (s == NULL) return NULL;
    size_t n = strlen(s) + 1;
    char *copy = (char *)malloc(n);
    if (copy == NULL) return NULL;
    memcpy(copy, s, n);
    return copy;
}

const char *corepdf_status_str(corepdf_status_t status) {
    switch (status) {
        case COREPDF_OK: return "ok";
        case COREPDF_ERR_INVALID: return "invalid argument";
        case COREPDF_ERR_NOMEM: return "out of memory";
        case COREPDF_ERR_IO: return "io error";
        case COREPDF_ERR_PARSE: return "malformed input";
        case COREPDF_ERR_NOT_IMPLEMENTED: return "not implemented yet";
        case COREPDF_ERR_RANGE: return "value out of range";
    }
    return "unknown error";
}

corepdf_status_t corepdf_page_spec_init(corepdf_page_spec_t *spec, double w, double h) {
    if (spec == NULL) return COREPDF_ERR_INVALID;
    memset(spec, 0, sizeof(*spec));
    spec->w = w;
    spec->h = h;
    corepdf_buf_init(&spec->content);
    spec->struct_parents = -1;
    spec->colorspace_extra = dup_str("");
    if (spec->colorspace_extra == NULL) return COREPDF_ERR_NOMEM;
    return COREPDF_OK;
}

void corepdf_page_spec_free(corepdf_page_spec_t *spec) {
    if (spec == NULL) return;
    corepdf_buf_free(&spec->content);
    corepdf_font_res_free_vec(spec->fonts, spec->n_fonts);
    corepdf_image_res_free_vec(spec->images, spec->n_images);
    free(spec->annots);
    free(spec->colorspace_extra);
    memset(spec, 0, sizeof(*spec));
    spec->struct_parents = -1;
}

corepdf_status_t corepdf_font_res_clone_vec(const corepdf_font_res_t *src, size_t n,
                                            corepdf_font_res_t **out) {
    if (out == NULL || (src == NULL && n != 0)) return COREPDF_ERR_INVALID;
    *out = NULL;
    if (n == 0) return COREPDF_OK;
    corepdf_font_res_t *copy = (corepdf_font_res_t *)calloc(n, sizeof(*copy));
    if (copy == NULL) return COREPDF_ERR_NOMEM;
    for (size_t i = 0; i < n; i++) {
        copy[i].name = dup_str(src[i].name != NULL ? src[i].name : "");
        if (copy[i].name == NULL) { corepdf_font_res_free_vec(copy, n); return COREPDF_ERR_NOMEM; }
        copy[i].obj = src[i].obj;
    }
    *out = copy;
    return COREPDF_OK;
}

corepdf_status_t corepdf_image_res_clone_vec(const corepdf_image_res_t *src, size_t n,
                                             corepdf_image_res_t **out) {
    if (out == NULL || (src == NULL && n != 0)) return COREPDF_ERR_INVALID;
    *out = NULL;
    if (n == 0) return COREPDF_OK;
    corepdf_image_res_t *copy = (corepdf_image_res_t *)calloc(n, sizeof(*copy));
    if (copy == NULL) return COREPDF_ERR_NOMEM;
    for (size_t i = 0; i < n; i++) {
        copy[i].name = dup_str(src[i].name != NULL ? src[i].name : "");
        if (copy[i].name == NULL) { corepdf_image_res_free_vec(copy, n); return COREPDF_ERR_NOMEM; }
        copy[i].obj = src[i].obj;
    }
    *out = copy;
    return COREPDF_OK;
}

void corepdf_font_res_free_vec(corepdf_font_res_t *vec, size_t n) {
    if (vec == NULL) return;
    for (size_t i = 0; i < n; i++) free(vec[i].name);
    free(vec);
}

void corepdf_image_res_free_vec(corepdf_image_res_t *vec, size_t n) {
    if (vec == NULL) return;
    for (size_t i = 0; i < n; i++) free(vec[i].name);
    free(vec);
}
