#ifndef COREPDF_FONT_H
#define COREPDF_FONT_H

#include <stddef.h>
#include <stdint.h>
#include "buf.h"
#include "status.h"
#include "types.h"

/* TTF parsing/subsetting + registry (Blood font.blood, phase 3).
 * widths/cmap are small sorted arrays owned by the face; the registry
 * caches parsed faces, per-face compressed font bytes and CIDToGIDMaps
 * across documents (bench path reuses one registry, clear_used resets
 * only usage tracking). */

typedef struct corepdf_font_map_entry {
    uint32_t key;   /* glyph id in widths, codepoint in cmap */
    uint32_t value; /* width scaled to 1000-em, or glyph id */
} corepdf_font_map_entry_t;

typedef struct corepdf_font_face {
    char *name; /* owned */
    uint64_t units_per_em;
    int64_t ascent, descent, bbox_xmin, bbox_ymin, bbox_xmax, bbox_ymax;
    int64_t italic_angle, cap_height;
    uint64_t stem_v, flags, num_glyphs;
    corepdf_font_map_entry_t *widths; /* owned, keyed by glyph id */
    size_t n_widths;
    corepdf_font_map_entry_t *cmap;   /* owned, keyed by codepoint */
    size_t n_cmap;
    unsigned char *raw; /* owned TTF bytes */
    size_t raw_len;
} corepdf_font_face_t;

/* Per-face open-addressing membership set for `used` (B5): keys[i] is a
 * member codepoint iff occupied[i] != 0. cap is a power of two (0 = unset);
 * kept in sync with the insertion-ordered `used` array, whose external
 * semantics are unchanged (emit sorts a copy). */
typedef struct corepdf_font_used_set {
    uint32_t *keys;          /* owned, cap entries when cap > 0 */
    unsigned char *occupied; /* owned, cap entries when cap > 0 */
    size_t cap;
} corepdf_font_used_set_t;

typedef struct corepdf_font_registry {
    corepdf_font_face_t *faces; /* owned */
    size_t n_faces, cap_faces;
    char **res_names;           /* owned strings, parallel to faces */
    uint32_t **used;            /* owned per-face codepoint arrays */
    size_t *used_len, *used_cap;
    corepdf_font_used_set_t *used_sets; /* owned per-face membership sets */
    unsigned char **compressed; /* owned per-face zlib'd font bytes (cached) */
    size_t *compressed_len;
    unsigned char **cidmaps;    /* owned per-face CIDToGIDMap bytes (cached) */
    size_t *cidmaps_len;
    uint64_t counter;
} corepdf_font_registry_t;

corepdf_status_t corepdf_font_from_bytes(corepdf_font_face_t *out, const char *name,
                                         const unsigned char *data, size_t len);
corepdf_status_t corepdf_font_from_path(corepdf_font_face_t *out, const char *name, const char *path);
void corepdf_font_face_free(corepdf_font_face_t *face);
corepdf_status_t corepdf_liberation_path(corepdf_buf_t *out, const char *logical);

void corepdf_font_registry_init(corepdf_font_registry_t *reg);
void corepdf_font_registry_free(corepdf_font_registry_t *reg); /* frees faces + caches */
corepdf_status_t corepdf_font_register_face(corepdf_font_registry_t *reg, corepdf_font_face_t *face,
                                            uint64_t *out_index); /* takes ownership on success */
corepdf_status_t corepdf_font_register_standard(corepdf_font_registry_t *reg, const char *logical,
                                                uint64_t *out_index);
corepdf_status_t corepdf_font_track_text(corepdf_font_registry_t *reg, const char *font_name, const char *text);
corepdf_status_t corepdf_font_ensure_ascii(corepdf_font_registry_t *reg, const char *font_name);
corepdf_status_t corepdf_font_clear_used(corepdf_font_registry_t *reg);
corepdf_status_t corepdf_font_resource_name(corepdf_buf_t *out, const corepdf_font_registry_t *reg,
                                            const char *font_name);
size_t corepdf_font_face_count(const corepdf_font_registry_t *reg);

/* Emit font objects into doc; allocates a resource array the caller
 * frees with corepdf_font_res_free_vec (types.h). */
struct corepdf_doc;
corepdf_status_t corepdf_emit_fonts(struct corepdf_doc *doc, corepdf_font_registry_t *reg,
                                    uint32_t mode, corepdf_font_res_t **out, size_t *out_n);

#endif /* COREPDF_FONT_H */
