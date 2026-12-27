#include "font.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "doc.h"

/* Real implementation ported from blood/font.blood (phase 3).
 *
 * Ownership: a parsed face owns name/widths/cmap/raw. The registry owns
 * its faces and the per-face compressed/cidmap caches; clear_used resets
 * ONLY usage (used_len + the membership sets; allocations and caches
 * persist, bench-critical).
 * corepdf_font_register_face takes ownership of *face ONLY on success:
 * on success the struct bytes move into the registry and the caller's
 * struct is zeroed; on failure the caller keeps the face untouched and
 * must free it with corepdf_font_face_free.
 *
 * Behaviour matches Blood emit_fonts exactly: embed mode writes the FULL
 * font program (zlib level 1, Length1 = raw_len, pre-compressed stream
 * with /Filter /FlateDecode) -- Blood has no subsetting, unlike Go.
 * Non-embed mode writes a simple Type1 standard font. A CIDToGIDMap is
 * sized to the max used codepoint (minimum 127, i.e. 256 bytes).
 *
 * Parser safety: every table offset/length and every sub-offset is
 * validated against the backing lengths before any read; cmap insert
 * loops are capped (MAX_CMAP_ENTRIES) so mutated group counts/ranges
 * terminate with COREPDF_ERR_PARSE instead of running away. All size
 * arithmetic is overflow-checked; partial faces are freed on error. */

#define MAX_CMAP_ENTRIES ((size_t)1048576)
#define LIB_NAME_CAP 64
#define FILE_NAME_CAP 128
#define PATH_CAP 512

/* ---------- small helpers ---------- */

static char *dup_cstr(const char *s) {
    if (s == NULL) return NULL;
    size_t n = strlen(s) + 1;
    char *copy = (char *)malloc(n);
    if (copy == NULL) return NULL;
    memcpy(copy, s, n);
    return copy;
}

static uint16_t rd16_at(const unsigned char *data, size_t len, size_t off) {
    if (data == NULL || off > len || len - off < 2) return 0;
    return (uint16_t)(((uint16_t)data[off] << 8) | (uint16_t)data[off + 1]);
}

static uint32_t rd32_at(const unsigned char *data, size_t len, size_t off) {
    if (data == NULL || off > len || len - off < 4) return 0;
    return ((uint32_t)data[off] << 24) | ((uint32_t)data[off + 1] << 16) |
           ((uint32_t)data[off + 2] << 8) | (uint32_t)data[off + 3];
}

static int64_t rdi16_at(const unsigned char *data, size_t len, size_t off) {
    uint32_t v = rd16_at(data, len, off);
    if (v >= 32768u) return (int64_t)v - 65536;
    return (int64_t)v;
}

static uint32_t mod65536_i64(int64_t v) {
    int64_t m = v % 65536;
    if (m < 0) m += 65536;
    return (uint32_t)m;
}

/* (v * 1000) / upem, truncating toward zero, without overflow. Parser
 * inputs are i16 so this is exact there; huge synthetic values clamp. */
static int64_t scale1000(int64_t v, uint64_t upem) {
    if (upem == 0) return v;
    uint64_t mag = v >= 0 ? (uint64_t)v : (uint64_t)(-(v + 1)) + 1u;
    uint64_t limit = (uint64_t)INT64_MAX / 1000u;
    if (mag > limit) mag = limit;
    uint64_t scaled = (mag * 1000u) / upem;
    int64_t res = (int64_t)scaled;
    return v < 0 ? -res : res;
}

static bool contains_str(const char *hay, const char *needle) {
    if (hay == NULL || needle == NULL) return false;
    return strstr(hay, needle) != NULL;
}

static bool starts_with_str(const char *s, const char *prefix) {
    if (s == NULL || prefix == NULL) return false;
    size_t n = strlen(prefix);
    return strncmp(s, prefix, n) == 0;
}

/* Find a table in the sfnt directory. Returns false when absent or when
 * the entry's offset+length falls outside the file (Blood returns
 * (0,0) then, which callers treat as "table too short"). */
static bool find_table(const unsigned char *data, size_t len, const char *tag,
                       size_t *out_off, size_t *out_len) {
    *out_off = 0;
    *out_len = 0;
    if (data == NULL || len < 12 || tag == NULL) return false;
    uint32_t num = rd16_at(data, len, 4);
    for (uint32_t i = 0; i < num; i++) {
        size_t dir = 12 + (size_t)i * 16u;
        if (dir > len || len - dir < 16) return false;
        if (memcmp(data + dir, tag, 4) == 0) {
            uint32_t off32 = rd32_at(data, len, dir + 8);
            uint32_t ln32 = rd32_at(data, len, dir + 12);
            size_t off = (size_t)off32;
            size_t ln = (size_t)ln32;
            if (off > len || ln > len - off) return false;
            *out_off = off;
            *out_len = ln;
            return true;
        }
    }
    return false;
}

static int cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a;
    uint32_t yv = *(const uint32_t *)b;
    if (x < yv) return -1;
    if (x > yv) return 1;
    return 0;
}

static int cmp_map_entry(const void *a, const void *b) {
    const corepdf_font_map_entry_t *x = (const corepdf_font_map_entry_t *)a;
    const corepdf_font_map_entry_t *yv = (const corepdf_font_map_entry_t *)b;
    if (x->key < yv->key) return -1;
    if (x->key > yv->key) return 1;
    if (x->value < yv->value) return -1;
    if (x->value > yv->value) return 1;
    return 0;
}

/* Lookup in a face map array. Parser-produced arrays are sorted and
 * widths are dense (key == position), so try the direct slot, then a
 * binary search, then a linear scan (tolerates hand-built faces). */
static bool map_lookup(const corepdf_font_map_entry_t *entries, size_t n,
                       uint32_t key, uint32_t *out_value) {
    if (entries == NULL || n == 0) return false;
    if ((size_t)key < n && entries[key].key == key) {
        *out_value = entries[key].value;
        return true;
    }
    size_t lo = 0;
    size_t hi = n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (entries[mid].key == key) {
            *out_value = entries[mid].value;
            return true;
        }
        if (entries[mid].key < key) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    for (size_t i = 0; i < n; i++) {
        if (entries[i].key == key) {
            *out_value = entries[i].value;
            return true;
        }
    }
    return false;
}

static uint32_t gid_for_cp(const corepdf_font_face_t *face, uint32_t cp) {
    uint32_t gid = 0;
    if (face != NULL && map_lookup(face->cmap, face->n_cmap, cp, &gid)) return gid;
    return 0;
}

/* Blood width1000: width by glyph id, else by codepoint key, else gid 0. */
static uint64_t width_for_cp(const corepdf_font_face_t *face, uint64_t cp) {
    if (face == NULL) return 1000;
    uint32_t gid = cp <= 0xFFFFFFFFull ? gid_for_cp(face, (uint32_t)cp) : 0;
    uint32_t w = 0;
    if (map_lookup(face->widths, face->n_widths, gid, &w)) return (uint64_t)w;
    if (cp <= 0xFFFFFFFFull && map_lookup(face->widths, face->n_widths, (uint32_t)cp, &w)) {
        return (uint64_t)w;
    }
    if (map_lookup(face->widths, face->n_widths, 0, &w)) return (uint64_t)w;
    return 1000;
}

static uint64_t default_width_of(const corepdf_font_face_t *face) {
    uint32_t w = 0;
    if (face != NULL && map_lookup(face->widths, face->n_widths, 0, &w)) return (uint64_t)w;
    return 1000;
}

/* ---------- Liberation naming (Blood font_liberation_name etc.) ---------- */

static corepdf_status_t liberation_name_into(char *dst, size_t cap, const char *logical) {
    const char *fam = "Sans";
    if (contains_str(logical, "Times") || contains_str(logical, "Serif")) {
        fam = "Serif";
    } else if (contains_str(logical, "Courier") || contains_str(logical, "Mono")) {
        fam = "Mono";
    }
    bool bold = contains_str(logical, "Bold");
    bool ital = contains_str(logical, "Italic") || contains_str(logical, "Oblique");
    const char *suffix = "Regular";
    if (bold && ital) {
        suffix = "BoldItalic";
    } else if (bold) {
        suffix = "Bold";
    } else if (ital) {
        suffix = "Italic";
    }
    int n = snprintf(dst, cap, "Liberation%s-%s", fam, suffix);
    if (n < 0 || (size_t)n >= cap) return COREPDF_ERR_RANGE;
    return COREPDF_OK;
}

static corepdf_status_t standard_basefont_into(char *dst, size_t cap, const char *name) {
    bool serif = contains_str(name, "Serif") || contains_str(name, "Times");
    bool mono = contains_str(name, "Mono") || contains_str(name, "Courier");
    bool bold = contains_str(name, "Bold");
    bool ital = contains_str(name, "Italic") || contains_str(name, "Oblique");
    char combo[64];
    const char *result = NULL;
    if (serif) {
        if (bold && ital) result = "Times-BoldItalic";
        else if (bold) result = "Times-Bold";
        else if (ital) result = "Times-Italic";
        else result = "Times-Roman";
    } else {
        const char *base = mono ? "Courier" : "Helvetica";
        if (bold && ital) {
            int n = snprintf(combo, sizeof(combo), "%s-BoldOblique", base);
            if (n < 0 || (size_t)n >= sizeof(combo)) return COREPDF_ERR_RANGE;
            result = combo;
        } else if (bold) {
            int n = snprintf(combo, sizeof(combo), "%s-Bold", base);
            if (n < 0 || (size_t)n >= sizeof(combo)) return COREPDF_ERR_RANGE;
            result = combo;
        } else if (ital) {
            int n = snprintf(combo, sizeof(combo), "%s-Oblique", base);
            if (n < 0 || (size_t)n >= sizeof(combo)) return COREPDF_ERR_RANGE;
            result = combo;
        } else {
            result = base;
        }
    }
    int n = snprintf(dst, cap, "%s", result);
    if (n < 0 || (size_t)n >= cap) return COREPDF_ERR_RANGE;
    return COREPDF_OK;
}

static bool is_standard_logical(const char *s) {
    return starts_with_str(s, "Helvetica") || starts_with_str(s, "Times") ||
           starts_with_str(s, "Courier");
}

static uint64_t stem_v_for(const char *name, uint64_t stem) {
    if (stem != 0) return stem;
    return contains_str(name, "Bold") ? 85 : 50;
}

static char *pdf_name_alloc(const char *s) {
    if (s == NULL || s[0] == '\0') return dup_cstr("Helvetica");
    size_t n = strlen(s);
    char *out = (char *)malloc(n + 1);
    if (out == NULL) return NULL;
    for (size_t i = 0; i < n; i++) {
        unsigned char b = (unsigned char)s[i];
        bool bad = false;
        if (b < 33 || b >= 127) bad = true;
        if (b == 35 || b == 37 || b == 40 || b == 41 || b == 47 || b == 60 ||
            b == 62 || b == 91 || b == 93 || b == 123 || b == 125) {
            bad = true;
        }
        out[i] = bad ? '_' : (char)b;
    }
    out[n] = '\0';
    return out;
}

static bool file_exists(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) return false;
    fclose(fp);
    return true;
}

/* ---------- cmap parsing (Blood formats 12/4, Go format 0 fallback) ---------- */

static corepdf_status_t cmap_append(corepdf_font_map_entry_t **entries, size_t *len,
                                    size_t *cap, uint32_t key, uint32_t value) {
    if (*len >= MAX_CMAP_ENTRIES) return COREPDF_ERR_PARSE;
    if (*len == *cap) {
        size_t ncap = *cap != 0 ? *cap * 2 : 256;
        if (ncap < *cap) return COREPDF_ERR_RANGE;
        if (ncap > SIZE_MAX / sizeof(corepdf_font_map_entry_t)) return COREPDF_ERR_RANGE;
        corepdf_font_map_entry_t *next =
            (corepdf_font_map_entry_t *)realloc(*entries, ncap * sizeof(*next));
        if (next == NULL) return COREPDF_ERR_NOMEM;
        *entries = next;
        *cap = ncap;
    }
    (*entries)[*len].key = key;
    (*entries)[*len].value = value;
    *len += 1;
    return COREPDF_OK;
}

/* Locate the best subtable of a wanted format (Blood scoring). */
static bool cmap_subtable(const unsigned char *data, size_t len, size_t cmap_off,
                          size_t cmap_len, uint32_t want_format,
                          size_t *out_off, size_t *out_len) {
    *out_off = 0;
    *out_len = 0;
    if (cmap_len < 4) return false;
    uint32_t num = rd16_at(data, len, cmap_off + 2);
    uint64_t best_score = 0;
    size_t best_off = 0;
    size_t best_len = 0;
    for (uint32_t i = 0; i < num; i++) {
        /* record = cmap_off + 4 + i*8, needs 8 bytes inside the table */
        uint64_t rel_rec = 4ull + (uint64_t)i * 8ull;
        if (rel_rec > (uint64_t)cmap_len || (uint64_t)cmap_len - rel_rec < 8) break;
        size_t rec = cmap_off + (size_t)rel_rec;
        uint32_t plat = rd16_at(data, len, rec);
        uint32_t enc = rd16_at(data, len, rec + 2);
        uint32_t rel = rd32_at(data, len, rec + 4);
        if ((uint64_t)rel + 2ull > (uint64_t)cmap_len) continue;
        size_t sub = cmap_off + (size_t)rel;
        uint32_t fmt = rd16_at(data, len, sub);
        if (fmt != want_format) continue;
        uint64_t score = 10;
        if (plat == 3 && enc == 10) score = 40;
        else if (plat == 3 && enc == 1) score = 35;
        else if (plat == 0) score = 30;
        else if (plat == 3) score = 20;
        if (score <= best_score) continue;
        best_score = score;
        best_off = sub;
        size_t blen = 0;
        if (want_format == 12) {
            if ((uint64_t)rel + 8ull <= (uint64_t)cmap_len) {
                blen = (size_t)rd32_at(data, len, sub + 4);
            }
        } else {
            blen = (size_t)rd16_at(data, len, sub + 2);
        }
        size_t avail = cmap_len - (size_t)rel;
        if (blen > avail) blen = avail;
        best_len = blen;
    }
    if (best_len == 0) return false;
    *out_off = best_off;
    *out_len = best_len;
    return true;
}

static corepdf_status_t parse_cmap12(const unsigned char *data, size_t len, size_t off,
                                     size_t ln, corepdf_font_map_entry_t **entries,
                                     size_t *n_entries, size_t *cap, bool *inserted) {
    *inserted = false;
    if (ln < 16) return COREPDF_OK;
    uint32_t groups = rd32_at(data, len, off + 12);
    for (uint32_t i = 0; i < groups; i++) {
        uint64_t rel = 16ull + (uint64_t)i * 12ull;
        if (rel > (uint64_t)ln || (uint64_t)ln - rel < 12) break;
        size_t goff = off + (size_t)rel;
        uint32_t start = rd32_at(data, len, goff);
        uint32_t end = rd32_at(data, len, goff + 4);
        uint32_t sgid = rd32_at(data, len, goff + 8);
        if (end < start || end - start > 700000u) continue;
        for (uint64_t c = (uint64_t)start; c <= (uint64_t)end; c++) {
            uint64_t raw_gid = (uint64_t)sgid + (c - (uint64_t)start);
            uint32_t gm = (uint32_t)(raw_gid & 0xFFFFull);
            if (gm == 0) continue;
            /* cp fits u32 because start..end are u32 values */
            corepdf_status_t st = cmap_append(entries, n_entries, cap, (uint32_t)c, gm);
            if (st != COREPDF_OK) return st;
            *inserted = true;
        }
    }
    return COREPDF_OK;
}

static corepdf_status_t parse_cmap4(const unsigned char *data, size_t len, size_t off,
                                    size_t ln, corepdf_font_map_entry_t **entries,
                                    size_t *n_entries, size_t *cap, bool *inserted) {
    *inserted = false;
    if (ln < 14) return COREPDF_OK;
    size_t seg = (size_t)(rd16_at(data, len, off + 6) / 2);
    if (seg == 0) return COREPDF_OK;
    size_t need = 16 + seg * 8;
    if (ln < need) return COREPDF_OK;
    size_t table_end = off + ln;
    for (size_t si = 0; si < seg; si++) {
        size_t end_off = off + 14 + si * 2;
        size_t start_off = off + 16 + seg * 2 + si * 2;
        size_t delta_off = off + 16 + seg * 4 + si * 2;
        size_t range_entry = off + 16 + seg * 6 + si * 2;
        uint32_t startc = rd16_at(data, len, start_off);
        uint32_t endc = rd16_at(data, len, end_off);
        int64_t delta = rdi16_at(data, len, delta_off);
        uint32_t ro = rd16_at(data, len, range_entry);
        if (startc == 65535u || endc == 65535u || startc > endc) continue;
        for (uint32_t c = startc; c <= endc; c++) {
            uint32_t gid = mod65536_i64((int64_t)c + delta);
            if (ro != 0) {
                size_t goff = range_entry + (size_t)ro + (size_t)(c - startc) * 2;
                if (goff <= table_end && table_end - goff >= 2) {
                    uint32_t g0 = rd16_at(data, len, goff);
                    gid = g0 != 0 ? mod65536_i64((int64_t)g0 + delta) : 0;
                } else {
                    gid = 0;
                }
            }
            if (gid == 0) continue;
            corepdf_status_t st = cmap_append(entries, n_entries, cap, c, gid);
            if (st != COREPDF_OK) return st;
            *inserted = true;
            if (c == 0xFFFFFFFFu) break;
        }
    }
    return COREPDF_OK;
}

static corepdf_status_t parse_cmap0(const unsigned char *data, size_t len, size_t off,
                                    size_t ln, corepdf_font_map_entry_t **entries,
                                    size_t *n_entries, size_t *cap, bool *inserted) {
    *inserted = false;
    (void)len; /* bounds are enforced via the validated table range */
    if (ln < 262) return COREPDF_OK;
    for (uint32_t cp = 0; cp < 256; cp++) {
        uint32_t gid = data[off + 6 + cp];
        if (gid == 0) continue;
        corepdf_status_t st = cmap_append(entries, n_entries, cap, cp, gid);
        if (st != COREPDF_OK) return st;
        *inserted = true;
    }
    return COREPDF_OK;
}

/* ---------- face lifecycle ---------- */

void corepdf_font_face_free(corepdf_font_face_t *face) {
    if (face == NULL) return;
    free(face->name);
    free(face->widths);
    free(face->cmap);
    free(face->raw);
    memset(face, 0, sizeof(*face));
}

corepdf_status_t corepdf_font_from_bytes(corepdf_font_face_t *out, const char *name,
                                         const unsigned char *data, size_t len) {
    if (out == NULL || name == NULL || data == NULL) return COREPDF_ERR_INVALID;
    if (len < 12) return COREPDF_ERR_PARSE;
    uint32_t sfv = rd32_at(data, len, 0);
    if (sfv != 0x00010000u && sfv != 0x4F54544Fu) return COREPDF_ERR_PARSE;

    size_t head_off = 0, head_len = 0;
    if (!find_table(data, len, "head", &head_off, &head_len) || head_len < 54) {
        return COREPDF_ERR_PARSE;
    }
    uint64_t units_per_em = rd16_at(data, len, head_off + 18);
    if (units_per_em == 0) return COREPDF_ERR_PARSE;
    int64_t bbox_xmin = rdi16_at(data, len, head_off + 36);
    int64_t bbox_ymin = rdi16_at(data, len, head_off + 38);
    int64_t bbox_xmax = rdi16_at(data, len, head_off + 40);
    int64_t bbox_ymax = rdi16_at(data, len, head_off + 42);

    size_t maxp_off = 0, maxp_len = 0;
    if (!find_table(data, len, "maxp", &maxp_off, &maxp_len) || maxp_len < 6) {
        return COREPDF_ERR_PARSE;
    }
    uint64_t num_glyphs = rd16_at(data, len, maxp_off + 4);

    size_t hhea_off = 0, hhea_len = 0;
    if (!find_table(data, len, "hhea", &hhea_off, &hhea_len) || hhea_len < 36) {
        return COREPDF_ERR_PARSE;
    }
    int64_t ascent = rdi16_at(data, len, hhea_off + 4);
    int64_t descent = rdi16_at(data, len, hhea_off + 6);
    uint64_t num_h_metrics = rd16_at(data, len, hhea_off + 34);

    size_t hmtx_off = 0, hmtx_len = 0;
    if (!find_table(data, len, "hmtx", &hmtx_off, &hmtx_len) || hmtx_len < 2) {
        return COREPDF_ERR_PARSE;
    }

    corepdf_font_face_t face;
    memset(&face, 0, sizeof(face));
    corepdf_status_t st = COREPDF_OK;
    corepdf_font_map_entry_t *cmap_entries = NULL;
    size_t cmap_n = 0;
    size_t cmap_cap = 0;

    face.name = dup_cstr(name);
    if (face.name == NULL) { st = COREPDF_ERR_NOMEM; goto fail; }
    face.raw = (unsigned char *)malloc(len);
    if (face.raw == NULL) { st = COREPDF_ERR_NOMEM; goto fail; }
    memcpy(face.raw, data, len);
    face.raw_len = len;

    if (num_glyphs > 0) {
        if (num_glyphs > (uint64_t)(SIZE_MAX / sizeof(corepdf_font_map_entry_t))) {
            st = COREPDF_ERR_RANGE;
            goto fail;
        }
        face.widths = (corepdf_font_map_entry_t *)calloc(
            (size_t)num_glyphs, sizeof(corepdf_font_map_entry_t));
        if (face.widths == NULL) { st = COREPDF_ERR_NOMEM; goto fail; }
    }
    face.n_widths = (size_t)num_glyphs;
    {
        uint64_t num_h = num_h_metrics == 0 ? num_glyphs : num_h_metrics;
        uint32_t last_adv = 0;
        for (uint64_t gi = 0; gi < num_glyphs; gi++) {
            uint32_t adv = last_adv;
            if (gi < num_h) {
                size_t rel = (size_t)gi * 4;
                if (rel <= hmtx_len && hmtx_len - rel >= 2) {
                    adv = rd16_at(data, len, hmtx_off + rel);
                    last_adv = adv;
                }
            }
            uint64_t scaled =
                ((uint64_t)adv * 1000ull + units_per_em / 2) / units_per_em;
            face.widths[(size_t)gi].key = (uint32_t)gi;
            face.widths[(size_t)gi].value = (uint32_t)scaled;
        }
    }

    {
        size_t cmap_off = 0, cmap_len = 0;
        if (!find_table(data, len, "cmap", &cmap_off, &cmap_len) || cmap_len < 4) {
            st = COREPDF_ERR_PARSE;
            goto fail;
        }
        bool inserted = false;
        size_t sub_off = 0, sub_len = 0;
        if (cmap_subtable(data, len, cmap_off, cmap_len, 12, &sub_off, &sub_len)) {
            st = parse_cmap12(data, len, sub_off, sub_len, &cmap_entries, &cmap_n,
                              &cmap_cap, &inserted);
            if (st != COREPDF_OK) goto fail;
        }
        if (!inserted &&
            cmap_subtable(data, len, cmap_off, cmap_len, 4, &sub_off, &sub_len)) {
            st = parse_cmap4(data, len, sub_off, sub_len, &cmap_entries, &cmap_n,
                             &cmap_cap, &inserted);
            if (st != COREPDF_OK) goto fail;
        }
        if (!inserted &&
            cmap_subtable(data, len, cmap_off, cmap_len, 0, &sub_off, &sub_len)) {
            st = parse_cmap0(data, len, sub_off, sub_len, &cmap_entries, &cmap_n,
                             &cmap_cap, &inserted);
            if (st != COREPDF_OK) goto fail;
        }
        if (cmap_n == 0) {
            st = COREPDF_ERR_PARSE;
            goto fail;
        }
    }

    /* Sort + dedup cmap (Blood Map overwrites duplicates; first wins
     * after sorting by key,value -- valid cmap12/4 groups are disjoint). */
    qsort(cmap_entries, cmap_n, sizeof(*cmap_entries), cmp_map_entry);
    {
        size_t wpos = 1;
        for (size_t rpos = 1; rpos < cmap_n; rpos++) {
            if (cmap_entries[rpos].key != cmap_entries[wpos - 1].key) {
                cmap_entries[wpos] = cmap_entries[rpos];
                wpos++;
            }
        }
        cmap_n = cmap_n == 0 ? 0 : wpos;
    }
    face.cmap = cmap_entries;
    face.n_cmap = cmap_n;
    cmap_entries = NULL;

    {
        int64_t cap_height = (ascent * 7) / 10;
        uint64_t flags = 0;
        size_t os2_off = 0, os2_len = 0;
        if (find_table(data, len, "OS/2", &os2_off, &os2_len) && os2_len >= 86) {
            flags |= 4;
            uint32_t fssel = rd16_at(data, len, os2_off + 62);
            if ((fssel & 1u) != 0) flags |= 1;
            if ((fssel & 8u) != 0) flags |= 2;
            if ((fssel & 32u) != 0) flags |= 32;
            uint32_t ver = rd16_at(data, len, os2_off);
            if (ver >= 2 && os2_len >= 90) {
                int64_t capv = rdi16_at(data, len, os2_off + 88);
                if (capv > 0) cap_height = capv;
            }
        }
        int64_t italic_angle = 0;
        size_t post_off = 0, post_len = 0;
        if (find_table(data, len, "post", &post_off, &post_len) && post_len >= 8) {
            italic_angle = rdi16_at(data, len, post_off + 4);
        }
        face.units_per_em = units_per_em;
        face.ascent = ascent;
        face.descent = descent;
        face.bbox_xmin = bbox_xmin;
        face.bbox_ymin = bbox_ymin;
        face.bbox_xmax = bbox_xmax;
        face.bbox_ymax = bbox_ymax;
        face.italic_angle = italic_angle;
        face.cap_height = cap_height;
        face.stem_v = stem_v_for(name, 0);
        face.flags = flags;
        face.num_glyphs = num_glyphs;
    }

    *out = face;
    return COREPDF_OK;

fail:
    free(cmap_entries);
    corepdf_font_face_free(&face);
    return st;
}

corepdf_status_t corepdf_font_from_path(corepdf_font_face_t *out, const char *name,
                                        const char *path) {
    if (out == NULL || name == NULL || path == NULL) return COREPDF_ERR_INVALID;
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) return COREPDF_ERR_IO;
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    unsigned char chunk[8192];
    corepdf_status_t st = COREPDF_OK;
    for (;;) {
        size_t n = fread(chunk, 1, sizeof(chunk), fp);
        if (n > 0) {
            st = corepdf_buf_push_bytes(&buf, chunk, n);
            if (st != COREPDF_OK) break;
        }
        if (n < sizeof(chunk)) {
            if (ferror(fp)) st = COREPDF_ERR_IO;
            break;
        }
    }
    if (fclose(fp) != 0 && st == COREPDF_OK) st = COREPDF_ERR_IO;
    if (st == COREPDF_OK) {
        const unsigned char *bytes =
            buf.len > 0 ? buf.data : (const unsigned char *)"";
        st = corepdf_font_from_bytes(out, name, bytes, buf.len);
    }
    corepdf_buf_free(&buf);
    return st;
}

corepdf_status_t corepdf_liberation_path(corepdf_buf_t *out, const char *logical) {
    if (out == NULL || logical == NULL) return COREPDF_ERR_INVALID;
    char lib_name[LIB_NAME_CAP];
    corepdf_status_t st = liberation_name_into(lib_name, sizeof(lib_name), logical);
    if (st != COREPDF_OK) return st;
    char file_name[FILE_NAME_CAP];
    int fn = snprintf(file_name, sizeof(file_name), "%s.ttf", lib_name);
    if (fn < 0 || (size_t)fn >= sizeof(file_name)) return COREPDF_ERR_RANGE;

    /* System font dir search: canonical Liberation dir first (Blood/Go),
     * then other standard roots. If nothing exists, still return the
     * canonical path so callers get the Blood mapping and a clean
     * COREPDF_ERR_IO from the subsequent open. */
    static const char *const kDirs[] = {
        "/usr/share/fonts/truetype/liberation/",
        "/usr/share/fonts/truetype/",
        "/usr/share/fonts/liberation/",
        "/usr/share/fonts/",
        "/usr/local/share/fonts/truetype/liberation/",
        "/usr/local/share/fonts/truetype/",
        "/usr/local/share/fonts/",
    };
    char candidate[PATH_CAP];
    for (size_t i = 0; i < sizeof(kDirs) / sizeof(kDirs[0]); i++) {
        int n = snprintf(candidate, sizeof(candidate), "%s%s", kDirs[i], file_name);
        if (n < 0 || (size_t)n >= sizeof(candidate)) continue;
        if (file_exists(candidate)) return corepdf_buf_push_str(out, candidate);
    }
    int n = snprintf(candidate, sizeof(candidate), "%s%s", kDirs[0], file_name);
    if (n < 0 || (size_t)n >= sizeof(candidate)) return COREPDF_ERR_RANGE;
    return corepdf_buf_push_str(out, candidate);
}

/* ---------- registry ---------- */

void corepdf_font_registry_init(corepdf_font_registry_t *reg) {
    if (reg == NULL) return;
    memset(reg, 0, sizeof(*reg));
}

void corepdf_font_registry_free(corepdf_font_registry_t *reg) {
    if (reg == NULL) return;
    for (size_t i = 0; i < reg->n_faces; i++) {
        corepdf_font_face_free(&reg->faces[i]);
        free(reg->res_names != NULL ? reg->res_names[i] : NULL);
        free(reg->used != NULL ? reg->used[i] : NULL);
        if (reg->used_sets != NULL) {
            free(reg->used_sets[i].keys);
            free(reg->used_sets[i].occupied);
        }
        free(reg->compressed != NULL ? reg->compressed[i] : NULL);
        free(reg->cidmaps != NULL ? reg->cidmaps[i] : NULL);
    }
    free(reg->faces);
    free(reg->res_names);
    free(reg->used);
    free(reg->used_len);
    free(reg->used_cap);
    free(reg->used_sets);
    free(reg->compressed);
    free(reg->compressed_len);
    free(reg->cidmaps);
    free(reg->cidmaps_len);
    memset(reg, 0, sizeof(*reg));
}

size_t corepdf_font_face_count(const corepdf_font_registry_t *reg) {
    return reg != NULL ? reg->n_faces : 0;
}

static corepdf_status_t ensure_registry_cap(corepdf_font_registry_t *reg, size_t need) {
    if (need <= reg->cap_faces) return COREPDF_OK;
    size_t new_cap = reg->cap_faces != 0 ? reg->cap_faces : 8;
    while (new_cap < need) {
        if (new_cap > SIZE_MAX / 2) {
            new_cap = need;
            break;
        }
        new_cap *= 2;
    }
    if (new_cap > SIZE_MAX / sizeof(corepdf_font_face_t) ||
        new_cap > SIZE_MAX / sizeof(char *)) {
        return COREPDF_ERR_RANGE;
    }
    corepdf_font_face_t *faces =
        (corepdf_font_face_t *)realloc(reg->faces, new_cap * sizeof(*faces));
    if (faces == NULL) return COREPDF_ERR_NOMEM;
    reg->faces = faces;
    char **res_names = (char **)realloc(reg->res_names, new_cap * sizeof(*res_names));
    if (res_names == NULL) return COREPDF_ERR_NOMEM;
    reg->res_names = res_names;
    uint32_t **used = (uint32_t **)realloc(reg->used, new_cap * sizeof(*used));
    if (used == NULL) return COREPDF_ERR_NOMEM;
    reg->used = used;
    size_t *used_len = (size_t *)realloc(reg->used_len, new_cap * sizeof(*used_len));
    if (used_len == NULL) return COREPDF_ERR_NOMEM;
    reg->used_len = used_len;
    size_t *used_cap = (size_t *)realloc(reg->used_cap, new_cap * sizeof(*used_cap));
    if (used_cap == NULL) return COREPDF_ERR_NOMEM;
    reg->used_cap = used_cap;
    corepdf_font_used_set_t *used_sets =
        (corepdf_font_used_set_t *)realloc(reg->used_sets,
                                           new_cap * sizeof(*used_sets));
    if (used_sets == NULL) return COREPDF_ERR_NOMEM;
    reg->used_sets = used_sets;
    unsigned char **compressed =
        (unsigned char **)realloc(reg->compressed, new_cap * sizeof(*compressed));
    if (compressed == NULL) return COREPDF_ERR_NOMEM;
    reg->compressed = compressed;
    size_t *compressed_len =
        (size_t *)realloc(reg->compressed_len, new_cap * sizeof(*compressed_len));
    if (compressed_len == NULL) return COREPDF_ERR_NOMEM;
    reg->compressed_len = compressed_len;
    unsigned char **cidmaps =
        (unsigned char **)realloc(reg->cidmaps, new_cap * sizeof(*cidmaps));
    if (cidmaps == NULL) return COREPDF_ERR_NOMEM;
    reg->cidmaps = cidmaps;
    size_t *cidmaps_len =
        (size_t *)realloc(reg->cidmaps_len, new_cap * sizeof(*cidmaps_len));
    if (cidmaps_len == NULL) return COREPDF_ERR_NOMEM;
    reg->cidmaps_len = cidmaps_len;
    reg->cap_faces = new_cap;
    return COREPDF_OK;
}

/* Takes ownership of *face ONLY on success (see file header). */
corepdf_status_t corepdf_font_register_face(corepdf_font_registry_t *reg,
                                            corepdf_font_face_t *face,
                                            uint64_t *out_index) {
    if (reg == NULL || face == NULL) return COREPDF_ERR_INVALID;
    if (reg->counter == UINT64_MAX) return COREPDF_ERR_RANGE;
    if (reg->n_faces == SIZE_MAX) return COREPDF_ERR_RANGE;
    corepdf_status_t st = ensure_registry_cap(reg, reg->n_faces + 1);
    if (st != COREPDF_OK) return st;
    char res_buf[32];
    int n = snprintf(res_buf, sizeof(res_buf), "F%llu",
                     (unsigned long long)(reg->counter + 1));
    if (n < 0 || (size_t)n >= sizeof(res_buf)) return COREPDF_ERR_RANGE;
    char *res_dup = dup_cstr(res_buf);
    if (res_dup == NULL) return COREPDF_ERR_NOMEM;

    size_t idx = reg->n_faces;
    reg->faces[idx] = *face;
    reg->res_names[idx] = res_dup;
    reg->used[idx] = NULL;
    reg->used_len[idx] = 0;
    reg->used_cap[idx] = 0;
    if (reg->used_sets != NULL) memset(&reg->used_sets[idx], 0, sizeof(reg->used_sets[idx]));
    reg->compressed[idx] = NULL;
    reg->compressed_len[idx] = 0;
    reg->cidmaps[idx] = NULL;
    reg->cidmaps_len[idx] = 0;
    reg->n_faces++;
    reg->counter++;
    if (out_index != NULL) *out_index = (uint64_t)idx;
    memset(face, 0, sizeof(*face));
    return COREPDF_OK;
}

corepdf_status_t corepdf_font_register_standard(corepdf_font_registry_t *reg,
                                                const char *logical,
                                                uint64_t *out_index) {
    if (reg == NULL || logical == NULL) return COREPDF_ERR_INVALID;
    char lib_name[LIB_NAME_CAP];
    corepdf_status_t st =
        liberation_name_into(lib_name, sizeof(lib_name), logical);
    if (st != COREPDF_OK) return st;
    /* B1 reuse guard (Blood/Go RegisterStandardFont): if the resolved
     * Liberation face is already registered, return its index without
     * re-reading/re-parsing the TTF from disk. */
    if (reg->faces != NULL) {
        for (size_t i = 0; i < reg->n_faces; i++) {
            const char *fname = reg->faces[i].name;
            if (fname != NULL && strcmp(fname, lib_name) == 0) {
                if (out_index != NULL) *out_index = (uint64_t)i;
                return COREPDF_OK;
            }
        }
    }
    corepdf_buf_t path;
    corepdf_buf_init(&path);
    st = corepdf_liberation_path(&path, logical);
    if (st == COREPDF_OK) st = corepdf_buf_push_byte(&path, 0);
    corepdf_font_face_t face;
    memset(&face, 0, sizeof(face));
    if (st == COREPDF_OK) {
        st = corepdf_font_from_path(&face, lib_name, (const char *)path.data);
    }
    corepdf_buf_free(&path);
    if (st != COREPDF_OK) return st;
    st = corepdf_font_register_face(reg, &face, out_index);
    if (st != COREPDF_OK) corepdf_font_face_free(&face);
    return st;
}

static corepdf_status_t find_face(const corepdf_font_registry_t *reg, const char *font,
                                  size_t *out_idx, bool *found) {
    *found = false;
    *out_idx = 0;
    if (reg == NULL || font == NULL) return COREPDF_ERR_INVALID;
    bool standard = is_standard_logical(font);
    for (size_t i = 0; i < reg->n_faces; i++) {
        const char *fname = reg->faces != NULL ? reg->faces[i].name : NULL;
        const char *rname =
            reg->res_names != NULL ? reg->res_names[i] : NULL;
        if (fname != NULL && strcmp(fname, font) == 0) {
            *out_idx = i;
            *found = true;
            return COREPDF_OK;
        }
        if (rname != NULL && strcmp(rname, font) == 0) {
            *out_idx = i;
            *found = true;
            return COREPDF_OK;
        }
        if (standard) {
            char lib_name[LIB_NAME_CAP];
            corepdf_status_t st =
                liberation_name_into(lib_name, sizeof(lib_name), font);
            if (st != COREPDF_OK) return st;
            if (fname != NULL && strcmp(lib_name, fname) == 0) {
                *out_idx = i;
                *found = true;
                return COREPDF_OK;
            }
            char base[LIB_NAME_CAP];
            st = standard_basefont_into(base, sizeof(base), fname != NULL ? fname : "");
            if (st != COREPDF_OK) return st;
            if (strcmp(base, font) == 0) {
                *out_idx = i;
                *found = true;
                return COREPDF_OK;
            }
        }
    }
    return COREPDF_OK;
}

/* B5: per-face open-addressing membership set mirroring the
 * insertion-ordered used[] array. A sorted auxiliary array would need
 * binary search plus O(n) insertion shuffles and would reorder used[];
 * open addressing gives ~O(1) membership per character (track_text runs
 * per character of every cell) while used[] keeps its exact order.
 * Load is kept <= 1/2 by used_set_reserve; cap is a power of two. */
static uint32_t used_set_hash(uint32_t cp) {
    uint32_t x = cp + 0x9E3779B9u;
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

static bool used_set_contains(const corepdf_font_used_set_t *set, uint32_t cp) {
    if (set->cap == 0) return false;
    size_t mask = set->cap - 1;
    size_t pos = (size_t)used_set_hash(cp) & mask;
    for (size_t probe = 0; probe < set->cap; probe++) {
        if (set->occupied[pos] == 0) return false;
        if (set->keys[pos] == cp) return true;
        pos = (pos + 1) & mask;
    }
    return false;
}

/* Precondition: cp absent and the set has a free slot. */
static void used_set_insert(corepdf_font_used_set_t *set, uint32_t cp) {
    size_t mask = set->cap - 1;
    size_t pos = (size_t)used_set_hash(cp) & mask;
    while (set->occupied[pos] != 0) {
        pos = (pos + 1) & mask;
    }
    set->keys[pos] = cp;
    set->occupied[pos] = 1;
}

/* Ensure capacity for n_members members plus one more insert, rebuilding
 * from the authoritative used[] list when (re)allocating. A no-op when
 * the current set is already large enough (and therefore in sync). */
static corepdf_status_t used_set_reserve(corepdf_font_used_set_t *set,
                                         const uint32_t *members, size_t n_members) {
    if (n_members >= SIZE_MAX / 2) return COREPDF_ERR_RANGE;
    size_t need_slots = (n_members + 1) * 2;
    if (set->cap != 0 && need_slots <= set->cap) return COREPDF_OK;
    size_t new_cap = set->cap != 0 ? set->cap : 64;
    while (new_cap < need_slots) {
        if (new_cap > SIZE_MAX / 2) return COREPDF_ERR_RANGE;
        new_cap *= 2;
    }
    if (new_cap > SIZE_MAX / sizeof(uint32_t)) return COREPDF_ERR_RANGE;
    uint32_t *keys = (uint32_t *)calloc(new_cap, sizeof(*keys));
    if (keys == NULL) return COREPDF_ERR_NOMEM;
    unsigned char *occupied = (unsigned char *)calloc(new_cap, sizeof(*occupied));
    if (occupied == NULL) {
        free(keys);
        return COREPDF_ERR_NOMEM;
    }
    corepdf_font_used_set_t fresh;
    memset(&fresh, 0, sizeof(fresh));
    fresh.keys = keys;
    fresh.occupied = occupied;
    fresh.cap = new_cap;
    for (size_t i = 0; i < n_members; i++) {
        used_set_insert(&fresh, members[i]);
    }
    free(set->keys);
    free(set->occupied);
    *set = fresh;
    return COREPDF_OK;
}

static corepdf_status_t used_add(corepdf_font_registry_t *reg, size_t idx, uint32_t cp) {
    if (reg->used == NULL || reg->used_len == NULL || reg->used_cap == NULL) {
        return COREPDF_ERR_INVALID;
    }
    corepdf_font_used_set_t *set = reg->used_sets != NULL ? &reg->used_sets[idx] : NULL;
    if (set != NULL) {
        if (set->cap != 0 && used_set_contains(set, cp)) return COREPDF_OK;
        corepdf_status_t st =
            used_set_reserve(set, reg->used[idx], reg->used_len[idx]);
        if (st != COREPDF_OK) return st;
        if (used_set_contains(set, cp)) return COREPDF_OK;
        if (reg->used_len[idx] == reg->used_cap[idx]) {
            size_t ncap = reg->used_cap[idx] != 0 ? reg->used_cap[idx] * 2 : 16;
            if (ncap < reg->used_cap[idx]) return COREPDF_ERR_RANGE;
            if (ncap > SIZE_MAX / sizeof(uint32_t)) return COREPDF_ERR_RANGE;
            uint32_t *next = (uint32_t *)realloc(reg->used[idx], ncap * sizeof(*next));
            if (next == NULL) return COREPDF_ERR_NOMEM;
            reg->used[idx] = next;
            reg->used_cap[idx] = ncap;
        }
        /* Set first, then append: both steps are now infallible, so the
         * set and used[] can never disagree. */
        used_set_insert(set, cp);
        reg->used[idx][reg->used_len[idx]] = cp;
        reg->used_len[idx]++;
        return COREPDF_OK;
    }
    /* Fallback for hand-built registries without used_sets: linear scan. */
    for (size_t i = 0; i < reg->used_len[idx]; i++) {
        if (reg->used[idx][i] == cp) return COREPDF_OK;
    }
    if (reg->used_len[idx] == reg->used_cap[idx]) {
        size_t ncap = reg->used_cap[idx] != 0 ? reg->used_cap[idx] * 2 : 16;
        if (ncap < reg->used_cap[idx]) return COREPDF_ERR_RANGE;
        if (ncap > SIZE_MAX / sizeof(uint32_t)) return COREPDF_ERR_RANGE;
        uint32_t *next = (uint32_t *)realloc(reg->used[idx], ncap * sizeof(*next));
        if (next == NULL) return COREPDF_ERR_NOMEM;
        reg->used[idx] = next;
        reg->used_cap[idx] = ncap;
    }
    reg->used[idx][reg->used_len[idx]] = cp;
    reg->used_len[idx]++;
    return COREPDF_OK;
}

/* Decode one UTF-8 scalar at p (NUL-terminated). Invalid bytes yield the
 * byte value as the codepoint with advance 1 -- never reads past the NUL. */
static uint32_t utf8_decode_one(const unsigned char *p, size_t *adv) {
    unsigned char c = p[0];
    *adv = 1;
    if (c < 0x80) return c;
    if (c >= 0xC2 && c <= 0xDF) {
        if ((p[1] & 0xC0) == 0x80) {
            *adv = 2;
            return ((uint32_t)(c & 0x1F) << 6) | (uint32_t)(p[1] & 0x3F);
        }
        return c;
    }
    if (c >= 0xE0 && c <= 0xEF) {
        if ((p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
            uint32_t cp = ((uint32_t)(c & 0x0F) << 12) |
                          ((uint32_t)(p[1] & 0x3F) << 6) | (uint32_t)(p[2] & 0x3F);
            if (cp >= 0x800 && !(cp >= 0xD800 && cp <= 0xDFFF)) {
                *adv = 3;
                return cp;
            }
        }
        return c;
    }
    if (c >= 0xF0 && c <= 0xF4) {
        if ((p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 &&
            (p[3] & 0xC0) == 0x80) {
            uint32_t cp = ((uint32_t)(c & 0x07) << 18) |
                          ((uint32_t)(p[1] & 0x3F) << 12) |
                          ((uint32_t)(p[2] & 0x3F) << 6) | (uint32_t)(p[3] & 0x3F);
            if (cp >= 0x10000 && cp <= 0x10FFFF) {
                *adv = 4;
                return cp;
            }
        }
        return c;
    }
    return c;
}

/* Blood silently no-ops when the font is unknown; mirror that (OK). */
corepdf_status_t corepdf_font_track_text(corepdf_font_registry_t *reg,
                                         const char *font_name, const char *text) {
    if (reg == NULL || font_name == NULL || text == NULL) return COREPDF_ERR_INVALID;
    size_t idx = 0;
    bool found = false;
    corepdf_status_t st = find_face(reg, font_name, &idx, &found);
    if (st != COREPDF_OK || !found) return st;
    const unsigned char *p = (const unsigned char *)text;
    while (*p != 0) {
        size_t adv = 1;
        uint32_t cp = utf8_decode_one(p, &adv);
        st = used_add(reg, idx, cp);
        if (st != COREPDF_OK) return st;
        p += adv;
    }
    return COREPDF_OK;
}

corepdf_status_t corepdf_font_ensure_ascii(corepdf_font_registry_t *reg,
                                           const char *font_name) {
    if (reg == NULL || font_name == NULL) return COREPDF_ERR_INVALID;
    size_t idx = 0;
    bool found = false;
    corepdf_status_t st = find_face(reg, font_name, &idx, &found);
    if (st != COREPDF_OK || !found) return st;
    for (uint32_t cp = 32; cp <= 126; cp++) {
        st = used_add(reg, idx, cp);
        if (st != COREPDF_OK) return st;
    }
    return COREPDF_OK;
}

/* Resets usage ONLY: parsed faces, per-face allocations (including the
 * membership-set tables) and the compressed/cidmap caches all persist
 * for the next document; only used_len and set occupancy are cleared. */
corepdf_status_t corepdf_font_clear_used(corepdf_font_registry_t *reg) {
    if (reg == NULL) return COREPDF_ERR_INVALID;
    if (reg->used_len != NULL) {
        for (size_t i = 0; i < reg->n_faces; i++) reg->used_len[i] = 0;
    }
    if (reg->used_sets != NULL) {
        for (size_t i = 0; i < reg->n_faces; i++) {
            corepdf_font_used_set_t *set = &reg->used_sets[i];
            if (set->occupied != NULL && set->cap != 0) {
                memset(set->occupied, 0, set->cap);
            }
        }
    }
    return COREPDF_OK;
}

/* Appends the resource name; appends nothing (OK) when unknown, mirroring
 * Blood's "" return. */
corepdf_status_t corepdf_font_resource_name(corepdf_buf_t *out,
                                            const corepdf_font_registry_t *reg,
                                            const char *font_name) {
    if (out == NULL || reg == NULL || font_name == NULL) return COREPDF_ERR_INVALID;
    size_t idx = 0;
    bool found = false;
    corepdf_status_t st = find_face(reg, font_name, &idx, &found);
    if (st != COREPDF_OK || !found) return st;
    if (reg->res_names != NULL && reg->res_names[idx] != NULL) {
        return corepdf_buf_push_str(out, reg->res_names[idx]);
    }
    return corepdf_buf_push_fmt(out, "F%zu", idx + 1);
}

/* ---------- emit helpers ---------- */

static corepdf_status_t sorted_used_copy(const uint32_t *used, size_t n,
                                         uint32_t **out, size_t *out_n) {
    *out = NULL;
    *out_n = 0;
    if (n == 0) return COREPDF_OK;
    if (used == NULL) return COREPDF_ERR_INVALID;
    if (n > SIZE_MAX / sizeof(uint32_t)) return COREPDF_ERR_RANGE;
    uint32_t *copy = (uint32_t *)malloc(n * sizeof(*copy));
    if (copy == NULL) return COREPDF_ERR_NOMEM;
    memcpy(copy, used, n * sizeof(*copy));
    qsort(copy, n, sizeof(*copy), cmp_u32);
    size_t wpos = 1;
    for (size_t rpos = 1; rpos < n; rpos++) {
        if (copy[rpos] != copy[wpos - 1]) {
            copy[wpos] = copy[rpos];
            wpos++;
        }
    }
    *out = copy;
    *out_n = wpos;
    return COREPDF_OK;
}

static void hex4_push(corepdf_buf_t *buf, uint32_t v) {
    static const char kHex[] = "0123456789ABCDEF";
    char tmp[4];
    tmp[0] = kHex[(v >> 12) & 0xFu];
    tmp[1] = kHex[(v >> 8) & 0xFu];
    tmp[2] = kHex[(v >> 4) & 0xFu];
    tmp[3] = kHex[v & 0xFu];
    (void)corepdf_buf_push_bytes(buf, tmp, 4);
}

static corepdf_status_t build_tounicode(corepdf_buf_t *out, const uint32_t *entries,
                                        size_t n) {
    corepdf_status_t st = corepdf_buf_push_str(out, "/CIDInit /ProcSet findresource begin\n");
    if (st != COREPDF_OK) return st;
    st = corepdf_buf_push_str(out, "12 dict begin\nbegincmap\n");
    if (st != COREPDF_OK) return st;
    st = corepdf_buf_push_str(
        out, "/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def\n");
    if (st != COREPDF_OK) return st;
    st = corepdf_buf_push_str(out, "/CMapName /Adobe-Identity-UCS def\n/CMapType 2 def\n");
    if (st != COREPDF_OK) return st;
    st = corepdf_buf_push_str(
        out, "1 begincodespacerange\n<0000> <FFFF>\nendcodespacerange\n");
    if (st != COREPDF_OK) return st;
    size_t count = 0;
    for (size_t i = 0; i < n; i++) {
        if (entries[i] <= 65535u) count++;
    }
    if (count > 0) {
        st = corepdf_buf_push_fmt(out, "%zu beginbfchar\n", count);
        if (st != COREPDF_OK) return st;
        for (size_t i = 0; i < n; i++) {
            uint32_t cp = entries[i];
            if (cp > 65535u) continue;
            st = corepdf_buf_push_str(out, "<");
            if (st != COREPDF_OK) return st;
            hex4_push(out, cp);
            st = corepdf_buf_push_str(out, "> <");
            if (st != COREPDF_OK) return st;
            hex4_push(out, cp);
            st = corepdf_buf_push_str(out, ">\n");
            if (st != COREPDF_OK) return st;
        }
        st = corepdf_buf_push_str(out, "endbfchar\n");
        if (st != COREPDF_OK) return st;
    }
    return corepdf_buf_push_str(
        out, "endcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n");
}

/* Blood /W entry: contiguous groups, one width per used CID <= 65535. */
static corepdf_status_t build_widths_entry(corepdf_buf_t *out,
                                           const corepdf_font_face_t *face,
                                           const uint32_t *entries, size_t n) {
    corepdf_buf_t groups;
    corepdf_buf_t group_widths;
    corepdf_buf_init(&groups);
    corepdf_buf_init(&group_widths);
    corepdf_status_t st = COREPDF_OK;
    uint64_t group_start = 0;
    uint64_t next_cp = 0;
    bool has_group = false;
    for (size_t i = 0; i < n && st == COREPDF_OK; i++) {
        uint32_t cp = entries[i];
        if (cp > 65535u) continue;
        uint64_t w = width_for_cp(face, (uint64_t)cp);
        if (!has_group || (uint64_t)cp != next_cp) {
            if (has_group) {
                st = corepdf_buf_push_fmt(&groups, " %llu [", (unsigned long long)group_start);
                if (st == COREPDF_OK) {
                    st = corepdf_buf_push_bytes(&groups, group_widths.data,
                                                group_widths.len);
                }
                if (st == COREPDF_OK) st = corepdf_buf_push_str(&groups, "]");
                if (st != COREPDF_OK) break;
            }
            corepdf_buf_reset(&group_widths);
            st = corepdf_buf_push_fmt(&group_widths, "%llu", (unsigned long long)w);
            if (st != COREPDF_OK) break;
            group_start = (uint64_t)cp;
            has_group = true;
        } else {
            st = corepdf_buf_push_fmt(&group_widths, " %llu", (unsigned long long)w);
            if (st != COREPDF_OK) break;
        }
        next_cp = (uint64_t)cp + 1;
    }
    if (st == COREPDF_OK && has_group) {
        st = corepdf_buf_push_fmt(&groups, " %llu [", (unsigned long long)group_start);
        if (st == COREPDF_OK) {
            st = corepdf_buf_push_bytes(&groups, group_widths.data, group_widths.len);
        }
        if (st == COREPDF_OK) st = corepdf_buf_push_str(&groups, "]");
    }
    if (st == COREPDF_OK && groups.len > 0) {
        st = corepdf_buf_push_str(out, "/W [");
        if (st == COREPDF_OK) st = corepdf_buf_push_bytes(out, groups.data, groups.len);
        if (st == COREPDF_OK) st = corepdf_buf_push_str(out, " ]");
    }
    corepdf_buf_free(&groups);
    corepdf_buf_free(&group_widths);
    return st;
}

/* Cached zlib of the full raw font (Blood font_cached_zlib). On a cache
 * miss the buffer is stored into the registry cache when the cache
 * arrays exist (ownership moves, *local_out stays NULL); otherwise the
 * caller owns *local_out and must free it. */
static corepdf_status_t get_fontfile_bytes(corepdf_font_registry_t *reg, size_t idx,
                                           const corepdf_font_face_t *face,
                                           const unsigned char **out_data,
                                           size_t *out_len, unsigned char **local_out) {
    *local_out = NULL;
    *out_data = NULL;
    *out_len = 0;
    bool cacheable = reg->compressed != NULL && reg->compressed_len != NULL;
    if (cacheable && reg->compressed[idx] != NULL && reg->compressed_len[idx] > 0) {
        *out_data = reg->compressed[idx];
        *out_len = reg->compressed_len[idx];
        return COREPDF_OK;
    }
    if (face->raw == NULL && face->raw_len != 0) return COREPDF_ERR_INVALID;
    if (face->raw_len > (size_t)ULONG_MAX) return COREPDF_ERR_RANGE;
    uLong bound = compressBound((uLong)face->raw_len);
    if (bound == 0) bound = 1;
    if ((uint64_t)bound > (uint64_t)SIZE_MAX) return COREPDF_ERR_RANGE;
    unsigned char *buf = (unsigned char *)malloc((size_t)bound);
    if (buf == NULL) return COREPDF_ERR_NOMEM;
    static const unsigned char kDummy = 0;
    const unsigned char *src = face->raw != NULL ? face->raw : &kDummy;
    uLongf clen = bound;
    int rc = compress2(buf, &clen, src, (uLong)face->raw_len, 1);
    if (rc != Z_OK) {
        free(buf);
        return COREPDF_ERR_IO;
    }
    if (cacheable) {
        free(reg->compressed[idx]);
        reg->compressed[idx] = buf;
        reg->compressed_len[idx] = (size_t)clen;
        *out_data = buf;
        *out_len = (size_t)clen;
        return COREPDF_OK;
    }
    *local_out = buf;
    *out_data = buf;
    *out_len = (size_t)clen;
    return COREPDF_OK;
}

/* Cached CIDToGIDMap: 2 bytes per CID, 0..max(127, max used cp)
 * (Blood font_cached_cidmap / cidtogidmap_bytes). Filled from the cmap
 * array in O(max + cmap) instead of a lookup per CID. */
static corepdf_status_t get_cidmap_bytes(corepdf_font_registry_t *reg, size_t idx,
                                         const corepdf_font_face_t *face,
                                         const uint32_t *used, size_t used_len,
                                         const unsigned char **out_data,
                                         size_t *out_len, unsigned char **local_out) {
    *local_out = NULL;
    *out_data = NULL;
    *out_len = 0;
    uint64_t need = 127;
    if (used != NULL) {
        for (size_t i = 0; i < used_len; i++) {
            if ((uint64_t)used[i] > need) need = (uint64_t)used[i];
        }
    }
    bool cacheable = reg->cidmaps != NULL && reg->cidmaps_len != NULL;
    if (cacheable && reg->cidmaps[idx] != NULL &&
        (uint64_t)reg->cidmaps_len[idx] > need * 2ull) {
        *out_data = reg->cidmaps[idx];
        *out_len = reg->cidmaps_len[idx];
        return COREPDF_OK;
    }
    uint64_t total64 = (need + 1ull) * 2ull;
    if (total64 > (uint64_t)SIZE_MAX) return COREPDF_ERR_RANGE;
    size_t total = (size_t)total64;
    unsigned char *buf = (unsigned char *)calloc(1, total != 0 ? total : 1);
    if (buf == NULL) return COREPDF_ERR_NOMEM;
    if (face->cmap != NULL) {
        for (size_t i = 0; i < face->n_cmap; i++) {
            uint32_t cp = face->cmap[i].key;
            uint32_t gid = face->cmap[i].value;
            if ((uint64_t)cp > need) continue;
            size_t at = (size_t)cp * 2;
            buf[at] = (unsigned char)((gid >> 8) & 0xFFu);
            buf[at + 1] = (unsigned char)(gid & 0xFFu);
        }
    }
    if (cacheable) {
        free(reg->cidmaps[idx]);
        reg->cidmaps[idx] = buf;
        reg->cidmaps_len[idx] = total;
        *out_data = buf;
        *out_len = total;
        return COREPDF_OK;
    }
    *local_out = buf;
    *out_data = buf;
    *out_len = total;
    return COREPDF_OK;
}

static int64_t cap_from_ascent(int64_t ascent) {
    int64_t clamped = ascent;
    int64_t limit = INT64_MAX / 7;
    if (clamped > limit) clamped = limit;
    if (clamped < -limit) clamped = -limit;
    return (clamped * 7) / 10;
}

static void rollback_added(corepdf_doc_t *doc, const uint64_t *ids, size_t n_ids) {
    for (size_t k = 0; k < n_ids; k++) {
        uint64_t want = ids[k];
        for (size_t i = 0; i < doc->n_objects; i++) {
            if (doc->objects[i].id == want) {
                free(doc->objects[i].dict);
                free(doc->objects[i].stream);
                if (i + 1 < doc->n_objects) {
                    memmove(doc->objects + i, doc->objects + i + 1,
                            (doc->n_objects - i - 1) * sizeof(corepdf_obj_t));
                }
                doc->n_objects--;
                break;
            }
        }
    }
}

corepdf_status_t corepdf_emit_fonts(corepdf_doc_t *doc, corepdf_font_registry_t *reg,
                                    uint32_t mode, corepdf_font_res_t **out,
                                    size_t *out_n) {
    if (doc == NULL || reg == NULL || out == NULL || out_n == NULL) {
        return COREPDF_ERR_INVALID;
    }
    *out = NULL;
    *out_n = 0;
    if (reg->n_faces > 0 && reg->faces == NULL) return COREPDF_ERR_INVALID;

    bool embed = (mode & COREPDF_MODE_EMBED_FONTS) != 0;
    size_t expected = reg->n_faces != 0 ? reg->n_faces : 1;
    if (expected > SIZE_MAX / sizeof(corepdf_font_res_t) ||
        expected > SIZE_MAX / (6 * sizeof(uint64_t))) {
        return COREPDF_ERR_RANGE;
    }
    corepdf_font_res_t *res =
        (corepdf_font_res_t *)calloc(expected, sizeof(corepdf_font_res_t));
    if (res == NULL) return COREPDF_ERR_NOMEM;
    uint64_t *added_ids = (uint64_t *)malloc(expected * 6 * sizeof(uint64_t));
    if (added_ids == NULL) {
        free(res);
        return COREPDF_ERR_NOMEM;
    }
    size_t n_added = 0;
    corepdf_status_t st = COREPDF_OK;

    /* Empty registry: Blood fallback Type1 Helvetica named F1. */
    if (reg->n_faces == 0) {
        res[0].name = dup_cstr("F1");
        if (res[0].name == NULL) {
            st = COREPDF_ERR_NOMEM;
            goto emit_fail;
        }
        uint64_t fid = 0;
        st = corepdf_doc_add_obj(doc, "/Type /Font /Subtype /Type1 /BaseFont /Helvetica",
                                 &fid);
        if (st != COREPDF_OK) goto emit_fail;
        added_ids[n_added++] = fid;
        res[0].obj = fid;
        *out = res;
        *out_n = 1;
        free(added_ids);
        return COREPDF_OK;
    }

    for (size_t i = 0; i < reg->n_faces; i++) {
        const corepdf_font_face_t *face = &reg->faces[i];
        corepdf_buf_t tu_buf;
        corepdf_buf_t widths_buf;
        corepdf_buf_t dict_buf;
        corepdf_buf_t cid_buf;
        corepdf_buf_t type0_buf;
        corepdf_buf_init(&tu_buf);
        corepdf_buf_init(&widths_buf);
        corepdf_buf_init(&dict_buf);
        corepdf_buf_init(&cid_buf);
        corepdf_buf_init(&type0_buf);
        char *safe_name = NULL;
        char *res_dup = NULL;
        unsigned char *ff_local = NULL;
        unsigned char *map_local = NULL;
        const unsigned char *ff_bytes = NULL;
        const unsigned char *map_bytes = NULL;
        size_t ff_len = 0;
        size_t map_len = 0;
        uint32_t *sorted = NULL;
        size_t sorted_n = 0;
        st = COREPDF_OK;

        /* Resource name (registry res_names, else F{idx+1} as in Blood). */
        {
            const char *rname =
                reg->res_names != NULL ? reg->res_names[i] : NULL;
            if (rname != NULL) {
                res_dup = dup_cstr(rname);
            } else {
                char tmp[32];
                int tn = snprintf(tmp, sizeof(tmp), "F%zu", i + 1);
                if (tn < 0 || (size_t)tn >= sizeof(tmp)) {
                    st = COREPDF_ERR_RANGE;
                } else {
                    res_dup = dup_cstr(tmp);
                }
            }
            if (st == COREPDF_OK && res_dup == NULL) st = COREPDF_ERR_NOMEM;
            if (st == COREPDF_OK) {
                res[i].name = res_dup;
                res_dup = NULL;
            }
        }

        if (st == COREPDF_OK && embed) {
            const uint32_t *used_ptr = NULL;
            size_t used_len = 0;
            if (reg->used != NULL && reg->used_len != NULL) {
                used_ptr = reg->used[i];
                used_len = reg->used_len[i];
            }
            st = sorted_used_copy(used_ptr, used_len, &sorted, &sorted_n);
            if (st == COREPDF_OK) safe_name = pdf_name_alloc(face->name);
            if (st == COREPDF_OK && safe_name == NULL) st = COREPDF_ERR_NOMEM;
            if (st == COREPDF_OK) {
                st = get_fontfile_bytes(reg, i, face, &ff_bytes, &ff_len, &ff_local);
            }
            if (st == COREPDF_OK) {
                st = get_cidmap_bytes(reg, i, face, used_ptr, used_len, &map_bytes,
                                      &map_len, &map_local);
            }
            if (st == COREPDF_OK) st = build_tounicode(&tu_buf, sorted, sorted_n);
            if (st == COREPDF_OK) {
                st = build_widths_entry(&widths_buf, face, sorted, sorted_n);
            }

            uint64_t type0_id = 0, cidfont_id = 0, desc_id = 0;
            uint64_t fontfile_id = 0, tu_id = 0, map_id = 0;
            if (st == COREPDF_OK) {
                uint64_t *id_slots[6] = {&type0_id, &cidfont_id, &desc_id,
                                         &fontfile_id, &tu_id, &map_id};
                for (size_t k = 0; k < 6 && st == COREPDF_OK; k++) {
                    st = corepdf_doc_alloc_id(doc, id_slots[k]);
                    if (st == COREPDF_OK) added_ids[n_added++] = *id_slots[k];
                }
            }
            if (st == COREPDF_OK) {
                uint64_t flags_v = face->flags != 0 ? face->flags : 32;
                uint64_t stem_v = stem_v_for(face->name, face->stem_v);
                int64_t cap_raw = face->cap_height != 0
                                      ? face->cap_height
                                      : cap_from_ascent(face->ascent);
                st = corepdf_buf_push_fmt(
                    &dict_buf,
                    "/Type /Font /Subtype /FontDescriptor /FontName /%s /Flags %llu "
                    "/FontBBox [%lld %lld %lld %lld] /ItalicAngle %lld /Ascent %lld "
                    "/Descent %lld /CapHeight %lld /StemV %llu /FontFile2 %llu 0 R",
                    safe_name, (unsigned long long)flags_v,
                    (long long)scale1000(face->bbox_xmin, face->units_per_em),
                    (long long)scale1000(face->bbox_ymin, face->units_per_em),
                    (long long)scale1000(face->bbox_xmax, face->units_per_em),
                    (long long)scale1000(face->bbox_ymax, face->units_per_em),
                    (long long)face->italic_angle,
                    (long long)scale1000(face->ascent, face->units_per_em),
                    (long long)scale1000(face->descent, face->units_per_em),
                    (long long)scale1000(cap_raw, face->units_per_em),
                    (unsigned long long)stem_v,
                    (unsigned long long)fontfile_id);
            }
            if (st == COREPDF_OK) {
                st = corepdf_buf_push_fmt(
                    &cid_buf,
                    "/Type /Font /Subtype /CIDFontType2 /BaseFont /%s "
                    "/CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) "
                    "/Supplement 0 >> /CIDToGIDMap %llu 0 R /DW %llu",
                    safe_name, (unsigned long long)map_id,
                    (unsigned long long)default_width_of(face));
            }
            if (st == COREPDF_OK && widths_buf.len > 0) {
                st = corepdf_buf_push_str(&cid_buf, " ");
                if (st == COREPDF_OK) {
                    st = corepdf_buf_push_bytes(&cid_buf, widths_buf.data,
                                                widths_buf.len);
                }
            }
            if (st == COREPDF_OK) {
                st = corepdf_buf_push_fmt(&cid_buf, " /FontDescriptor %llu 0 R",
                                          (unsigned long long)desc_id);
            }
            if (st == COREPDF_OK) {
                st = corepdf_buf_push_fmt(
                    &type0_buf,
                    "/Type /Font /Subtype /Type0 /BaseFont /%s /Encoding /Identity-H "
                    "/DescendantFonts [%llu 0 R] /ToUnicode %llu 0 R",
                    safe_name, (unsigned long long)cidfont_id,
                    (unsigned long long)tu_id);
            }
            {
                corepdf_buf_t ff_dict;
                corepdf_buf_init(&ff_dict);
                if (st == COREPDF_OK) {
                    st = corepdf_buf_push_fmt(&ff_dict,
                                              "/Length1 %zu /Filter /FlateDecode",
                                              face->raw_len);
                }
                if (st == COREPDF_OK) st = corepdf_buf_push_byte(&ff_dict, 0);
                if (st == COREPDF_OK) st = corepdf_buf_push_byte(&dict_buf, 0);
                if (st == COREPDF_OK) st = corepdf_buf_push_byte(&cid_buf, 0);
                if (st == COREPDF_OK) st = corepdf_buf_push_byte(&type0_buf, 0);
                if (st == COREPDF_OK) {
                    st = corepdf_doc_add_stream_obj_at(
                        doc, fontfile_id, (const char *)ff_dict.data, ff_bytes, ff_len,
                        false);
                }
                if (st == COREPDF_OK) {
                    st = corepdf_doc_add_stream_obj_at(doc, tu_id, "", tu_buf.data,
                                                       tu_buf.len, false);
                }
                if (st == COREPDF_OK) {
                    st = corepdf_doc_add_stream_obj_at(doc, map_id, "", map_bytes,
                                                       map_len, true);
                }
                if (st == COREPDF_OK) {
                    st = corepdf_doc_add_obj_at(doc, desc_id, (const char *)dict_buf.data);
                }
                if (st == COREPDF_OK) {
                    st = corepdf_doc_add_obj_at(doc, cidfont_id, (const char *)cid_buf.data);
                }
                if (st == COREPDF_OK) {
                    st = corepdf_doc_add_obj_at(doc, type0_id,
                                                (const char *)type0_buf.data);
                }
                corepdf_buf_free(&ff_dict);
                if (st == COREPDF_OK) res[i].obj = type0_id;
            }
        } else if (st == COREPDF_OK) {
            /* Non-embed: simple Type1 standard font (Blood). */
            char base[LIB_NAME_CAP];
            st = standard_basefont_into(base, sizeof(base),
                                        face->name != NULL ? face->name : "");
            uint64_t fid = 0;
            if (st == COREPDF_OK) {
                st = corepdf_buf_push_fmt(&dict_buf,
                                          "/Type /Font /Subtype /Type1 /BaseFont /%s",
                                          base);
            }
            if (st == COREPDF_OK) st = corepdf_doc_alloc_id(doc, &fid);
            if (st == COREPDF_OK) added_ids[n_added++] = fid;
            if (st == COREPDF_OK) st = corepdf_buf_push_byte(&dict_buf, 0);
            if (st == COREPDF_OK) {
                st = corepdf_doc_add_obj_at(doc, fid, (const char *)dict_buf.data);
            }
            if (st == COREPDF_OK) res[i].obj = fid;
        }

        free(safe_name);
        free(res_dup);
        free(ff_local);
        free(map_local);
        free(sorted);
        corepdf_buf_free(&tu_buf);
        corepdf_buf_free(&widths_buf);
        corepdf_buf_free(&dict_buf);
        corepdf_buf_free(&cid_buf);
        corepdf_buf_free(&type0_buf);
        if (st != COREPDF_OK) goto emit_fail;
    }

    *out = res;
    *out_n = reg->n_faces;
    free(added_ids);
    return COREPDF_OK;

emit_fail:
    rollback_added(doc, added_ids, n_added);
    free(added_ids);
    corepdf_font_res_free_vec(res, expected);
    *out = NULL;
    *out_n = 0;
    return st;
}
