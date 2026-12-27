#include "model.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Zerodha domain JSON model (port of blood/model.blood).
 *
 * JSON parsing: a small self-contained parser builds a temporary owned
 * value tree over the len-bounded input, then fields are extracted into
 * a zero-initialised note. The tree is freed on every path. Depth is
 * capped at JSON_MAX_DEPTH so recursion (parse and free) is bounded.
 * On any error the caller's out-note is left untouched. */

#define JSON_MAX_DEPTH 64u

/* ------------------------------------------------------------------ */
/* Temporary JSON value tree                                           */
/* ------------------------------------------------------------------ */

typedef enum {
    J_NULL,
    J_BOOL,
    J_NUM,
    J_STR,
    J_ARR,
    J_OBJ
} jtype_t;

typedef struct jval {
    jtype_t type;
    bool boolean;          /* J_BOOL */
    double number;         /* J_NUM */
    bool is_plain_int;     /* J_NUM: token had no fraction/exponent */
    bool u64_valid;        /* J_NUM plain int fitting (non-negative) u64 */
    uint64_t u64_value;    /* J_NUM when u64_valid */
    char *str;             /* J_STR: owned, NUL-terminated (may embed NUL) */
    size_t str_len;        /* J_STR: byte length excluding terminator */
    struct jval **items;   /* J_ARR elements / J_OBJ values (owned) */
    char **keys;           /* J_OBJ only: owned key strings */
    size_t *key_lens;      /* J_OBJ only */
    size_t len;
    size_t cap;
} jval_t;

static jval_t *jval_new(jtype_t type) {
    jval_t *v = (jval_t *)calloc(1, sizeof(*v));
    if (v != NULL) v->type = type;
    return v;
}

static void jval_free(jval_t *v) {
    if (v == NULL) return;
    free(v->str);
    for (size_t i = 0; i < v->len; i++) {
        jval_free(v->items[i]);
        if (v->keys != NULL) free(v->keys[i]);
    }
    free(v->items);
    free(v->keys);
    free(v->key_lens);
    free(v);
}

/* ------------------------------------------------------------------ */
/* Parser                                                              */
/* ------------------------------------------------------------------ */

typedef struct {
    const unsigned char *s;
    size_t len;
    size_t pos;
} jparser_t;

static void skip_ws(jparser_t *p) {
    while (p->pos < p->len) {
        unsigned char c = p->s[p->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            p->pos++;
        } else {
            break;
        }
    }
}

static corepdf_status_t parse_value(jparser_t *p, unsigned depth, jval_t **out);

static int hex_digit(unsigned char c) {
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'a' && c <= 'f') return (int)(c - 'a') + 10;
    if (c >= 'A' && c <= 'F') return (int)(c - 'A') + 10;
    return -1;
}

static corepdf_status_t parse_hex4(jparser_t *p, uint32_t *out) {
    if (p->len - p->pos < 4u) return COREPDF_ERR_PARSE;
    uint32_t v = 0;
    for (size_t i = 0; i < 4u; i++) {
        int d = hex_digit(p->s[p->pos]);
        if (d < 0) return COREPDF_ERR_PARSE;
        v = (v << 4) | (uint32_t)d;
        p->pos++;
    }
    *out = v;
    return COREPDF_OK;
}

static corepdf_status_t append_utf8(corepdf_buf_t *buf, uint32_t cp) {
    corepdf_status_t st;
    if (cp < 0x80u) {
        st = corepdf_buf_push_byte(buf, (unsigned char)cp);
    } else if (cp < 0x800u) {
        st = corepdf_buf_push_byte(buf, (unsigned char)(0xC0u | (cp >> 6)));
        if (st == COREPDF_OK) st = corepdf_buf_push_byte(buf, (unsigned char)(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0x10000u) {
        st = corepdf_buf_push_byte(buf, (unsigned char)(0xE0u | (cp >> 12)));
        if (st == COREPDF_OK) st = corepdf_buf_push_byte(buf, (unsigned char)(0x80u | ((cp >> 6) & 0x3Fu)));
        if (st == COREPDF_OK) st = corepdf_buf_push_byte(buf, (unsigned char)(0x80u | (cp & 0x3Fu)));
    } else {
        st = corepdf_buf_push_byte(buf, (unsigned char)(0xF0u | (cp >> 18)));
        if (st == COREPDF_OK) st = corepdf_buf_push_byte(buf, (unsigned char)(0x80u | ((cp >> 12) & 0x3Fu)));
        if (st == COREPDF_OK) st = corepdf_buf_push_byte(buf, (unsigned char)(0x80u | ((cp >> 6) & 0x3Fu)));
        if (st == COREPDF_OK) st = corepdf_buf_push_byte(buf, (unsigned char)(0x80u | (cp & 0x3Fu)));
    }
    return st;
}

/* Parse a string starting at the opening quote. On success *out owns a
 * NUL-terminated decoded buffer of *out_len bytes (excluding terminator,
 * embedded NULs from \u0000 preserved in the buffer). */
static corepdf_status_t parse_string_raw(jparser_t *p, char **out, size_t *out_len) {
    *out = NULL;
    *out_len = 0;
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    p->pos++; /* opening quote (caller checked) */
    for (;;) {
        if (p->pos >= p->len) {
            corepdf_buf_free(&buf);
            return COREPDF_ERR_PARSE;
        }
        unsigned char c = p->s[p->pos++];
        corepdf_status_t st = COREPDF_OK;
        if (c == '"') {
            st = corepdf_buf_push_byte(&buf, 0);
            if (st != COREPDF_OK) {
                corepdf_buf_free(&buf);
                return st;
            }
            *out_len = buf.len - 1;
            *out = (char *)buf.data;
            buf.data = NULL;
            corepdf_buf_free(&buf);
            return COREPDF_OK;
        }
        if (c == '\\') {
            if (p->pos >= p->len) {
                corepdf_buf_free(&buf);
                return COREPDF_ERR_PARSE;
            }
            unsigned char e = p->s[p->pos++];
            switch (e) {
                case '"': st = corepdf_buf_push_byte(&buf, (unsigned char)'"'); break;
                case '\\': st = corepdf_buf_push_byte(&buf, (unsigned char)'\\'); break;
                case '/': st = corepdf_buf_push_byte(&buf, (unsigned char)'/'); break;
                case 'b': st = corepdf_buf_push_byte(&buf, (unsigned char)0x08u); break;
                case 'f': st = corepdf_buf_push_byte(&buf, (unsigned char)0x0Cu); break;
                case 'n': st = corepdf_buf_push_byte(&buf, (unsigned char)'\n'); break;
                case 'r': st = corepdf_buf_push_byte(&buf, (unsigned char)'\r'); break;
                case 't': st = corepdf_buf_push_byte(&buf, (unsigned char)'\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    st = parse_hex4(p, &cp);
                    if (st != COREPDF_OK) break;
                    if (cp >= 0xD800u && cp <= 0xDBFFu) {
                        /* High surrogate: a \uXXXX low surrogate must follow. */
                        if (p->len - p->pos < 6u || p->s[p->pos] != '\\' || p->s[p->pos + 1] != 'u') {
                            st = COREPDF_ERR_PARSE;
                            break;
                        }
                        p->pos += 2;
                        uint32_t lo = 0;
                        st = parse_hex4(p, &lo);
                        if (st != COREPDF_OK) break;
                        if (lo < 0xDC00u || lo > 0xDFFFu) {
                            st = COREPDF_ERR_PARSE;
                            break;
                        }
                        cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                    } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                        st = COREPDF_ERR_PARSE; /* lone low surrogate */
                        break;
                    }
                    st = append_utf8(&buf, cp);
                    break;
                }
                default:
                    st = COREPDF_ERR_PARSE;
                    break;
            }
            if (st != COREPDF_OK) {
                corepdf_buf_free(&buf);
                return st;
            }
            continue;
        }
        if (c < 0x20u) {
            corepdf_buf_free(&buf);
            return COREPDF_ERR_PARSE;
        }
        st = corepdf_buf_push_byte(&buf, c);
        if (st != COREPDF_OK) {
            corepdf_buf_free(&buf);
            return st;
        }
    }
}

static corepdf_status_t parse_number(jparser_t *p, jval_t **out) {
    size_t start = p->pos;
    bool plain = true;
    if (p->pos < p->len && p->s[p->pos] == '-') p->pos++;
    if (p->pos >= p->len) return COREPDF_ERR_PARSE;
    if (p->s[p->pos] == '0') {
        p->pos++;
    } else if (p->s[p->pos] >= '1' && p->s[p->pos] <= '9') {
        while (p->pos < p->len && p->s[p->pos] >= '0' && p->s[p->pos] <= '9') p->pos++;
    } else {
        return COREPDF_ERR_PARSE;
    }
    if (p->pos < p->len && p->s[p->pos] == '.') {
        plain = false;
        p->pos++;
        if (p->pos >= p->len || p->s[p->pos] < '0' || p->s[p->pos] > '9') return COREPDF_ERR_PARSE;
        while (p->pos < p->len && p->s[p->pos] >= '0' && p->s[p->pos] <= '9') p->pos++;
    }
    if (p->pos < p->len && (p->s[p->pos] == 'e' || p->s[p->pos] == 'E')) {
        plain = false;
        p->pos++;
        if (p->pos < p->len && (p->s[p->pos] == '+' || p->s[p->pos] == '-')) p->pos++;
        if (p->pos >= p->len || p->s[p->pos] < '0' || p->s[p->pos] > '9') return COREPDF_ERR_PARSE;
        while (p->pos < p->len && p->s[p->pos] >= '0' && p->s[p->pos] <= '9') p->pos++;
    }
    size_t token_len = p->pos - start;
    if (token_len >= SIZE_MAX) return COREPDF_ERR_RANGE;
    char *tmp = (char *)malloc(token_len + 1);
    if (tmp == NULL) return COREPDF_ERR_NOMEM;
    memcpy(tmp, p->s + start, token_len);
    tmp[token_len] = '\0';
    errno = 0;
    char *endp = NULL;
    double value = strtod(tmp, &endp);
    bool consumed = endp != NULL && (size_t)(endp - tmp) == token_len && *endp == '\0';
    free(tmp);
    if (!consumed) return COREPDF_ERR_PARSE;
    if (!isfinite(value)) return COREPDF_ERR_RANGE;

    jval_t *node = jval_new(J_NUM);
    if (node == NULL) return COREPDF_ERR_NOMEM;
    node->number = value;
    node->is_plain_int = plain;
    if (plain) {
        size_t i = start;
        bool neg = false;
        if (p->s[i] == '-') {
            neg = true;
            i++;
        }
        uint64_t mag = 0;
        bool ovf = false;
        for (; i < start + token_len; i++) {
            uint64_t d = (uint64_t)(p->s[i] - '0');
            if (!ovf) {
                if (mag > (UINT64_MAX - d) / 10u) {
                    ovf = true;
                } else {
                    mag = mag * 10u + d;
                }
            }
        }
        if (!ovf && !(neg && mag != 0)) {
            node->u64_valid = true;
            node->u64_value = mag;
        }
    }
    *out = node;
    return COREPDF_OK;
}

static corepdf_status_t parse_literal(jparser_t *p, const char *word, jtype_t type, bool bval, jval_t **out) {
    size_t wlen = strlen(word);
    if (p->len - p->pos < wlen || memcmp(p->s + p->pos, word, wlen) != 0) return COREPDF_ERR_PARSE;
    p->pos += wlen;
    jval_t *node = jval_new(type);
    if (node == NULL) return COREPDF_ERR_NOMEM;
    node->boolean = bval;
    *out = node;
    return COREPDF_OK;
}

/* Grow items (and, for objects, keys/key_lens) so one more entry fits.
 * On failure the node stays valid with its old len/cap bookkeeping. */
static corepdf_status_t jval_reserve(jval_t *v, bool object) {
    if (v->len < v->cap) return COREPDF_OK;
    size_t new_cap;
    if (v->cap == 0) {
        new_cap = 8;
    } else {
        if (v->cap > SIZE_MAX / 2u) return COREPDF_ERR_RANGE;
        new_cap = v->cap * 2u;
    }
    if (new_cap > SIZE_MAX / sizeof(jval_t *)) return COREPDF_ERR_RANGE;
    jval_t **items = (jval_t **)realloc(v->items, new_cap * sizeof(jval_t *));
    if (items == NULL) return COREPDF_ERR_NOMEM;
    v->items = items;
    if (object) {
        char **keys = (char **)realloc(v->keys, new_cap * sizeof(char *));
        if (keys == NULL) return COREPDF_ERR_NOMEM;
        v->keys = keys;
        size_t *key_lens = (size_t *)realloc(v->key_lens, new_cap * sizeof(size_t));
        if (key_lens == NULL) return COREPDF_ERR_NOMEM;
        v->key_lens = key_lens;
    }
    v->cap = new_cap;
    return COREPDF_OK;
}

static corepdf_status_t parse_array(jparser_t *p, unsigned depth, jval_t **out) {
    jval_t *node = jval_new(J_ARR);
    if (node == NULL) return COREPDF_ERR_NOMEM;
    p->pos++; /* '[' */
    skip_ws(p);
    if (p->pos < p->len && p->s[p->pos] == ']') {
        p->pos++;
        *out = node;
        return COREPDF_OK;
    }
    for (;;) {
        jval_t *elem = NULL;
        corepdf_status_t st = parse_value(p, depth + 1u, &elem);
        if (st != COREPDF_OK) {
            jval_free(node);
            return st;
        }
        st = jval_reserve(node, false);
        if (st != COREPDF_OK) {
            jval_free(elem);
            jval_free(node);
            return st;
        }
        node->items[node->len++] = elem;
        skip_ws(p);
        if (p->pos >= p->len) {
            jval_free(node);
            return COREPDF_ERR_PARSE;
        }
        if (p->s[p->pos] == ',') {
            p->pos++;
            continue;
        }
        if (p->s[p->pos] == ']') {
            p->pos++;
            break;
        }
        jval_free(node);
        return COREPDF_ERR_PARSE;
    }
    *out = node;
    return COREPDF_OK;
}

static corepdf_status_t parse_object(jparser_t *p, unsigned depth, jval_t **out) {
    jval_t *node = jval_new(J_OBJ);
    if (node == NULL) return COREPDF_ERR_NOMEM;
    p->pos++; /* '{' */
    skip_ws(p);
    if (p->pos < p->len && p->s[p->pos] == '}') {
        p->pos++;
        *out = node;
        return COREPDF_OK;
    }
    for (;;) {
        skip_ws(p);
        if (p->pos >= p->len || p->s[p->pos] != '"') {
            jval_free(node);
            return COREPDF_ERR_PARSE;
        }
        char *key = NULL;
        size_t key_len = 0;
        corepdf_status_t st = parse_string_raw(p, &key, &key_len);
        if (st != COREPDF_OK) {
            jval_free(node);
            return st;
        }
        skip_ws(p);
        if (p->pos >= p->len || p->s[p->pos] != ':') {
            free(key);
            jval_free(node);
            return COREPDF_ERR_PARSE;
        }
        p->pos++;
        jval_t *val = NULL;
        st = parse_value(p, depth + 1u, &val);
        if (st != COREPDF_OK) {
            free(key);
            jval_free(node);
            return st;
        }
        st = jval_reserve(node, true);
        if (st != COREPDF_OK) {
            free(key);
            jval_free(val);
            jval_free(node);
            return st;
        }
        node->keys[node->len] = key;
        node->key_lens[node->len] = key_len;
        node->items[node->len] = val;
        node->len++;
        skip_ws(p);
        if (p->pos >= p->len) {
            jval_free(node);
            return COREPDF_ERR_PARSE;
        }
        if (p->s[p->pos] == ',') {
            p->pos++;
            continue;
        }
        if (p->s[p->pos] == '}') {
            p->pos++;
            break;
        }
        jval_free(node);
        return COREPDF_ERR_PARSE;
    }
    *out = node;
    return COREPDF_OK;
}

static corepdf_status_t parse_value(jparser_t *p, unsigned depth, jval_t **out) {
    *out = NULL;
    if (depth > JSON_MAX_DEPTH) return COREPDF_ERR_PARSE;
    skip_ws(p);
    if (p->pos >= p->len) return COREPDF_ERR_PARSE;
    unsigned char c = p->s[p->pos];
    if (c == '{') return parse_object(p, depth, out);
    if (c == '[') return parse_array(p, depth, out);
    if (c == '"') {
        char *str = NULL;
        size_t slen = 0;
        corepdf_status_t st = parse_string_raw(p, &str, &slen);
        if (st != COREPDF_OK) return st;
        jval_t *node = jval_new(J_STR);
        if (node == NULL) {
            free(str);
            return COREPDF_ERR_NOMEM;
        }
        node->str = str;
        node->str_len = slen;
        *out = node;
        return COREPDF_OK;
    }
    if (c == 't') return parse_literal(p, "true", J_BOOL, true, out);
    if (c == 'f') return parse_literal(p, "false", J_BOOL, false, out);
    if (c == 'n') return parse_literal(p, "null", J_NULL, false, out);
    if (c == '-' || (c >= '0' && c <= '9')) return parse_number(p, out);
    return COREPDF_ERR_PARSE;
}

static corepdf_status_t parse_document(const char *text, size_t len, jval_t **out) {
    jparser_t p;
    p.s = (const unsigned char *)text;
    p.len = len;
    p.pos = 0;
    jval_t *root = NULL;
    corepdf_status_t st = parse_value(&p, 0, &root);
    if (st != COREPDF_OK) return st;
    skip_ws(&p);
    if (p.pos != p.len) {
        jval_free(root);
        return COREPDF_ERR_PARSE;
    }
    *out = root;
    return COREPDF_OK;
}

/* ------------------------------------------------------------------ */
/* String helpers / note ownership                                     */
/* ------------------------------------------------------------------ */

static char *dup_len(const char *s, size_t len) {
    if (len > SIZE_MAX - 1u) return NULL;
    char *copy = (char *)malloc(len + 1u);
    if (copy == NULL) return NULL;
    if (len != 0) memcpy(copy, s, len);
    copy[len] = '\0';
    return copy;
}

static char *dup_or_empty(const char *s) {
    if (s == NULL) return dup_len("", 0);
    return dup_len(s, strlen(s));
}

static corepdf_status_t dup_assign(const char *src, char **dst) {
    *dst = dup_or_empty(src);
    return *dst != NULL ? COREPDF_OK : COREPDF_ERR_NOMEM;
}

/* Trade string ownership: JSON, clone and hand-built notes own one
 * allocation per field. expand_trades instead shares one allocation per
 * distinct symbol/action/"" value across the trades it creates (times
 * stay unique, one allocation each), so freeing must release each
 * distinct pointer exactly once. Per field, a small seen-cache covers
 * the shared case (at most 20 distinct symbols, 2 actions, 1 empty);
 * fields with more distinct pointers (unique times, hand-built notes)
 * fall back to collect+sort+dedup for that field only, and to a
 * pairwise scan if that scratch list cannot be allocated. Sharing
 * across different fields of one trade never occurs in notes this
 * module creates. Mutating a shared expanded string in place would
 * affect every trade sharing it; clone_note (per-field deep copy)
 * first if mutation is needed. */
static char *trade_str_at(const corepdf_trade_t *t, size_t field) {
    switch (field) {
        case 0: return t->time;
        case 1: return t->symbol;
        case 2: return t->isin;
        case 3: return t->action;
        default: return t->currency;
    }
}

static int cmp_char_ptr(const void *a, const void *b) {
    uintptr_t pa = (uintptr_t)(*(char *const *)a);
    uintptr_t pb = (uintptr_t)(*(char *const *)b);
    if (pa < pb) return -1;
    if (pa > pb) return 1;
    return 0;
}

static void free_str_field(corepdf_trade_t *arr, size_t n, size_t field) {
    char *seen[64];
    size_t nseen = 0;
    bool overflow = false;
    for (size_t i = 0; i < n && !overflow; i++) {
        char *p = trade_str_at(&arr[i], field);
        if (p == NULL) continue;
        bool found = false;
        for (size_t k = 0; k < nseen; k++) {
            if (seen[k] == p) found = true;
        }
        if (found) continue;
        if (nseen == sizeof(seen) / sizeof(seen[0])) {
            overflow = true;
            break;
        }
        seen[nseen++] = p;
    }
    if (!overflow) {
        for (size_t k = 0; k < nseen; k++) free(seen[k]);
        return;
    }
    if (n <= SIZE_MAX / sizeof(char *)) {
        char **ptrs = (char **)malloc(n * sizeof(char *));
        if (ptrs != NULL) {
            for (size_t i = 0; i < n; i++) ptrs[i] = trade_str_at(&arr[i], field);
            qsort(ptrs, n, sizeof(char *), cmp_char_ptr);
            for (size_t k = 0; k < n; k++) {
                if (ptrs[k] != NULL && (k == 0 || ptrs[k] != ptrs[k - 1])) free(ptrs[k]);
            }
            free(ptrs);
            return;
        }
    }
    for (size_t i = 0; i < n; i++) {
        char *p = trade_str_at(&arr[i], field);
        if (p == NULL) continue;
        bool seen_before = false;
        for (size_t j = 0; j < i && !seen_before; j++) {
            if (trade_str_at(&arr[j], field) == p) seen_before = true;
        }
        if (!seen_before) free(p);
    }
}

static void free_trades_array(corepdf_trade_t *arr, size_t n) {
    if (arr == NULL) return;
    for (size_t f = 0; f < 5u; f++) free_str_field(arr, n, f);
    free(arr);
}

void corepdf_note_free(corepdf_contract_note_t *note) {
    if (note == NULL) return;
    free(note->document_type);
    free(note->compliance.pdf_standard);
    free(note->compliance.accessibility);
    free(note->compliance.icc_profile);
    free(note->metadata.title);
    free(note->metadata.author);
    free(note->metadata.subject);
    if (note->metadata.keywords != NULL) {
        for (size_t i = 0; i < note->metadata.n_keywords; i++) free(note->metadata.keywords[i]);
    }
    free(note->metadata.keywords);
    free(note->features.watermark);
    free(note->client.name);
    free(note->client.code);
    free(note->client.pan);
    free(note->footer.font);
    free(note->footer.text);
    free(note->footer.link);
    free(note->digital_signature.reason);
    free(note->digital_signature.location);
    free(note->digital_signature.contact_info);
    free_trades_array(note->trades, note->n_trades);
    free(note->compliance_audit.timestamp);
    memset(note, 0, sizeof(*note));
}

/* ------------------------------------------------------------------ */
/* Extraction (Blood cur_str/cur_bool/cur_u64/cur_f64 + opt blocks)    */
/* A NULL parent means "missing block": every field takes its default. */
/* Present-but-wrong-typed values are COREPDF_ERR_PARSE (RANGE for     */
/* out-of-range numbers), mirroring Blood's std.json.Bad failures.     */
/* ------------------------------------------------------------------ */

static const jval_t *obj_find(const jval_t *obj, const char *key) {
    if (obj == NULL || obj->type != J_OBJ) return NULL;
    size_t klen = strlen(key);
    for (size_t i = 0; i < obj->len; i++) {
        if (obj->key_lens[i] == klen && (klen == 0 || memcmp(obj->keys[i], key, klen) == 0)) {
            return obj->items[i];
        }
    }
    return NULL;
}

static corepdf_status_t field_block(const jval_t *parent, const char *key, const jval_t **out) {
    *out = NULL;
    if (parent == NULL) return COREPDF_OK;
    if (parent->type != J_OBJ) return COREPDF_ERR_PARSE;
    const jval_t *v = obj_find(parent, key);
    if (v == NULL) return COREPDF_OK;
    if (v->type != J_OBJ) return COREPDF_ERR_PARSE;
    *out = v;
    return COREPDF_OK;
}

static corepdf_status_t field_str(const jval_t *parent, const char *key, char **out) {
    *out = NULL;
    if (parent == NULL) {
        *out = dup_len("", 0);
        return *out != NULL ? COREPDF_OK : COREPDF_ERR_NOMEM;
    }
    if (parent->type != J_OBJ) return COREPDF_ERR_PARSE;
    const jval_t *v = obj_find(parent, key);
    if (v == NULL) {
        *out = dup_len("", 0);
        return *out != NULL ? COREPDF_OK : COREPDF_ERR_NOMEM;
    }
    if (v->type != J_STR) return COREPDF_ERR_PARSE;
    *out = dup_len(v->str, v->str_len);
    return *out != NULL ? COREPDF_OK : COREPDF_ERR_NOMEM;
}

static corepdf_status_t field_bool(const jval_t *parent, const char *key, bool *out) {
    *out = false;
    if (parent == NULL) return COREPDF_OK;
    if (parent->type != J_OBJ) return COREPDF_ERR_PARSE;
    const jval_t *v = obj_find(parent, key);
    if (v == NULL) return COREPDF_OK;
    if (v->type != J_BOOL) return COREPDF_ERR_PARSE;
    *out = v->boolean;
    return COREPDF_OK;
}

static corepdf_status_t field_f64(const jval_t *parent, const char *key, double *out) {
    *out = 0.0;
    if (parent == NULL) return COREPDF_OK;
    if (parent->type != J_OBJ) return COREPDF_ERR_PARSE;
    const jval_t *v = obj_find(parent, key);
    if (v == NULL) return COREPDF_OK;
    if (v->type != J_NUM) return COREPDF_ERR_PARSE;
    *out = v->number;
    return COREPDF_OK;
}

static corepdf_status_t field_u64(const jval_t *parent, const char *key, uint64_t *out) {
    *out = 0;
    if (parent == NULL) return COREPDF_OK;
    if (parent->type != J_OBJ) return COREPDF_ERR_PARSE;
    const jval_t *v = obj_find(parent, key);
    if (v == NULL) return COREPDF_OK;
    if (v->type != J_NUM) return COREPDF_ERR_PARSE;
    if (v->is_plain_int) {
        if (!v->u64_valid) return COREPDF_ERR_RANGE;
        *out = v->u64_value;
        return COREPDF_OK;
    }
    double d = v->number;
    if (!isfinite(d) || d < 0.0 || d >= 18446744073709551616.0 || trunc(d) != d) {
        return COREPDF_ERR_RANGE;
    }
    *out = (uint64_t)d;
    return COREPDF_OK;
}

static corepdf_status_t fill_keywords(const jval_t *meta_block, corepdf_metadata_t *meta) {
    if (meta_block == NULL) return COREPDF_OK;
    const jval_t *v = obj_find(meta_block, "keywords");
    if (v == NULL) return COREPDF_OK;
    if (v->type != J_ARR) return COREPDF_ERR_PARSE;
    if (v->len == 0) return COREPDF_OK;
    if (v->len > SIZE_MAX / sizeof(char *)) return COREPDF_ERR_RANGE;
    char **arr = (char **)calloc(v->len, sizeof(char *));
    if (arr == NULL) return COREPDF_ERR_NOMEM;
    meta->keywords = arr;
    meta->n_keywords = v->len;
    for (size_t i = 0; i < v->len; i++) {
        const jval_t *el = v->items[i];
        if (el == NULL || el->type != J_STR) return COREPDF_ERR_PARSE;
        arr[i] = dup_len(el->str, el->str_len);
        if (arr[i] == NULL) return COREPDF_ERR_NOMEM;
    }
    return COREPDF_OK;
}

corepdf_status_t corepdf_note_from_json(corepdf_contract_note_t *out, const char *text, size_t len) {
    if (out == NULL || text == NULL) return COREPDF_ERR_INVALID;
    if (len == 0) return COREPDF_ERR_PARSE;
    jval_t *root = NULL;
    corepdf_status_t st = parse_document(text, len, &root);
    if (st != COREPDF_OK) return st;
    if (root->type != J_OBJ) {
        jval_free(root);
        return COREPDF_ERR_PARSE;
    }

    corepdf_contract_note_t tmp;
    memset(&tmp, 0, sizeof(tmp));
    const jval_t *block = NULL;

    st = field_str(root, "document_type", &tmp.document_type);
    if (st != COREPDF_OK) goto fail;

    st = field_block(root, "compliance", &block);
    if (st == COREPDF_OK) st = field_str(block, "pdf_standard", &tmp.compliance.pdf_standard);
    if (st == COREPDF_OK) st = field_str(block, "accessibility", &tmp.compliance.accessibility);
    if (st == COREPDF_OK) st = field_str(block, "icc_profile", &tmp.compliance.icc_profile);
    if (st != COREPDF_OK) goto fail;

    st = field_block(root, "metadata", &block);
    if (st == COREPDF_OK) st = field_str(block, "title", &tmp.metadata.title);
    if (st == COREPDF_OK) st = field_str(block, "author", &tmp.metadata.author);
    if (st == COREPDF_OK) st = field_str(block, "subject", &tmp.metadata.subject);
    if (st == COREPDF_OK) st = fill_keywords(block, &tmp.metadata);
    if (st != COREPDF_OK) goto fail;

    st = field_block(root, "features", &block);
    if (st == COREPDF_OK) st = field_bool(block, "bookmarks", &tmp.features.bookmarks);
    if (st == COREPDF_OK) st = field_bool(block, "internal_links", &tmp.features.internal_links);
    if (st == COREPDF_OK) st = field_str(block, "watermark", &tmp.features.watermark);
    if (st != COREPDF_OK) goto fail;

    st = field_block(root, "client", &block);
    if (st == COREPDF_OK) st = field_str(block, "name", &tmp.client.name);
    if (st == COREPDF_OK) st = field_str(block, "code", &tmp.client.code);
    if (st == COREPDF_OK) st = field_str(block, "pan", &tmp.client.pan);
    if (st != COREPDF_OK) goto fail;

    st = field_block(root, "footer", &block);
    if (st == COREPDF_OK) st = field_str(block, "font", &tmp.footer.font);
    if (st == COREPDF_OK) st = field_str(block, "text", &tmp.footer.text);
    if (st == COREPDF_OK) st = field_str(block, "link", &tmp.footer.link);
    if (st != COREPDF_OK) goto fail;

    st = field_block(root, "digital_signature", &block);
    if (st == COREPDF_OK) st = field_bool(block, "enable", &tmp.digital_signature.enable);
    if (st == COREPDF_OK) st = field_str(block, "reason", &tmp.digital_signature.reason);
    if (st == COREPDF_OK) st = field_str(block, "location", &tmp.digital_signature.location);
    if (st == COREPDF_OK) st = field_str(block, "contact_info", &tmp.digital_signature.contact_info);
    if (st != COREPDF_OK) goto fail;

    {
        const jval_t *trades_v = obj_find(root, "trades");
        if (trades_v != NULL) {
            if (trades_v->type != J_ARR) {
                st = COREPDF_ERR_PARSE;
                goto fail;
            }
            if (trades_v->len != 0) {
                if (trades_v->len > SIZE_MAX / sizeof(corepdf_trade_t)) {
                    st = COREPDF_ERR_RANGE;
                    goto fail;
                }
                tmp.trades = (corepdf_trade_t *)calloc(trades_v->len, sizeof(corepdf_trade_t));
                if (tmp.trades == NULL) {
                    st = COREPDF_ERR_NOMEM;
                    goto fail;
                }
                tmp.n_trades = trades_v->len;
                for (size_t i = 0; i < trades_v->len; i++) {
                    const jval_t *el = trades_v->items[i];
                    if (el == NULL || el->type != J_OBJ) {
                        st = COREPDF_ERR_PARSE;
                        goto fail;
                    }
                    corepdf_trade_t *t = &tmp.trades[i];
                    st = field_u64(el, "id", &t->id);
                    if (st == COREPDF_OK) st = field_str(el, "time", &t->time);
                    if (st == COREPDF_OK) st = field_str(el, "symbol", &t->symbol);
                    if (st == COREPDF_OK) st = field_str(el, "isin", &t->isin);
                    if (st == COREPDF_OK) st = field_str(el, "action", &t->action);
                    if (st == COREPDF_OK) st = field_u64(el, "qty", &t->qty);
                    if (st == COREPDF_OK) st = field_f64(el, "price", &t->price);
                    if (st == COREPDF_OK) st = field_f64(el, "total", &t->total);
                    if (st == COREPDF_OK) st = field_str(el, "currency", &t->currency);
                    if (st != COREPDF_OK) goto fail;
                }
            }
        }
    }

    st = field_block(root, "financials", &block);
    if (st == COREPDF_OK) st = field_f64(block, "net_obligation", &tmp.financials.net_obligation);
    if (st == COREPDF_OK) st = field_f64(block, "stt_tax", &tmp.financials.stt_tax);
    if (st != COREPDF_OK) goto fail;

    st = field_block(root, "summary", &block);
    if (st == COREPDF_OK) st = field_f64(block, "total_turnover", &tmp.summary.total_turnover);
    if (st == COREPDF_OK) st = field_f64(block, "brokerage", &tmp.summary.brokerage);
    if (st == COREPDF_OK) st = field_f64(block, "regulatory_charges", &tmp.summary.regulatory_charges);
    if (st != COREPDF_OK) goto fail;

    st = field_block(root, "compliance_audit", &block);
    if (st == COREPDF_OK) st = field_str(block, "timestamp", &tmp.compliance_audit.timestamp);
    if (st == COREPDF_OK) st = field_bool(block, "auditor_signature_placeholder", &tmp.compliance_audit.auditor_signature_placeholder);
    if (st != COREPDF_OK) goto fail;

    jval_free(root);
    *out = tmp;
    return COREPDF_OK;

fail:
    corepdf_note_free(&tmp);
    jval_free(root);
    return st;
}

corepdf_status_t corepdf_load_note(corepdf_contract_note_t *out, const char *path) {
    if (out == NULL || path == NULL) return COREPDF_ERR_INVALID;
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) return COREPDF_ERR_IO;
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    unsigned char chunk[8192];
    for (;;) {
        size_t got = fread(chunk, 1, sizeof(chunk), fp);
        if (got != 0) {
            corepdf_status_t st = corepdf_buf_push_bytes(&buf, chunk, got);
            if (st != COREPDF_OK) {
                corepdf_buf_free(&buf);
                fclose(fp);
                return st;
            }
        }
        if (got < sizeof(chunk)) {
            if (ferror(fp)) {
                corepdf_buf_free(&buf);
                fclose(fp);
                return COREPDF_ERR_IO;
            }
            break;
        }
    }
    if (fclose(fp) != 0) {
        corepdf_buf_free(&buf);
        return COREPDF_ERR_IO;
    }
    corepdf_status_t st = corepdf_buf_push_byte(&buf, 0);
    if (st != COREPDF_OK) {
        corepdf_buf_free(&buf);
        return st;
    }
    size_t text_len = buf.len - 1;
    st = corepdf_note_from_json(out, (const char *)buf.data, text_len);
    corepdf_buf_free(&buf);
    return st;
}

/* ------------------------------------------------------------------ */
/* note_kind (Blood note_kind)                                         */
/* ------------------------------------------------------------------ */

typedef enum {
    NOTE_KIND_RETAIL,
    NOTE_KIND_ACTIVE,
    NOTE_KIND_HFT
} note_kind_internal_t;

static note_kind_internal_t kind_of(const corepdf_contract_note_t *note) {
    if (note->document_type != NULL && strcmp(note->document_type, "contract_note_active") == 0) {
        return NOTE_KIND_ACTIVE;
    }
    if (note->document_type != NULL && strcmp(note->document_type, "contract_note_hft") == 0) {
        return NOTE_KIND_HFT;
    }
    return NOTE_KIND_RETAIL;
}

corepdf_status_t corepdf_note_kind(corepdf_buf_t *out, const corepdf_contract_note_t *note) {
    if (out == NULL || note == NULL) return COREPDF_ERR_INVALID;
    switch (kind_of(note)) {
        case NOTE_KIND_ACTIVE: return corepdf_buf_push_str(out, "active");
        case NOTE_KIND_HFT: return corepdf_buf_push_str(out, "hft");
        case NOTE_KIND_RETAIL: return corepdf_buf_push_str(out, "retail");
    }
    return corepdf_buf_push_str(out, "retail");
}

/* ------------------------------------------------------------------ */
/* expand_trades (Blood expand_trades)                                 */
/* Blood's std.rand.seeded sequence is not specified beyond            */
/* below()/unit() determinism, so a splitmix64 generator seeded from  */
/* the same seed interface provides the same seeded-expansion shape:   */
/* per trade below(20) symbol, below(2) action, below(50) qty,         */
/* unit() price, times ticking from 09:15:00.                          */
/* ------------------------------------------------------------------ */

static const char *const expand_symbols[20] = {
    "RELIANCE", "TCS", "INFY", "HDFCBANK", "TATASTEEL",
    "ICICIBANK", "SBIN", "WIPRO", "BHARTIARTL", "LT",
    "NIFTY24FEB22000CE", "NIFTY24FEB22000PE",
    "BANKNIFTY24FEB46000CE", "BANKNIFTY24FEB46000PE",
    "AXISBANK", "KOTAKBANK", "MARUTI", "TITAN", "ADANIENT", "BAJFINANCE"
};

typedef struct {
    uint64_t state;
} rng_t;

static uint64_t rng_next(rng_t *rng) {
    uint64_t z = (rng->state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

static uint64_t rng_below(rng_t *rng, uint64_t n) {
    if (n == 0) return 0;
    return rng_next(rng) % n;
}

static double rng_unit(rng_t *rng) {
    return (double)(rng_next(rng) >> 11) * (1.0 / 9007199254740992.0);
}

/* Manual "%02llu" (minimum width 2, wider when needed) and
 * "HH:MM:SS" formatting; byte-identical to the snprintf it replaces,
 * without per-call format parsing. dst must hold 27 bytes (20-digit
 * hour + separators + NUL); returns length or (size_t)-1. */
static size_t write_min2(char *dst, uint64_t v) {
    if (v < 10u) {
        dst[0] = '0';
        dst[1] = (char)('0' + (unsigned)v);
        return 2;
    }
    char rev[20];
    size_t n = 0;
    uint64_t x = v;
    while (x != 0) {
        rev[n++] = (char)('0' + (unsigned)(x % 10u));
        x /= 10u;
    }
    for (size_t i = 0; i < n; i++) dst[i] = rev[n - 1u - i];
    return n;
}

static size_t format_trade_time(char *dst, size_t cap, uint64_t hour, uint64_t min, uint64_t sec) {
    if (cap < 27u) return (size_t)-1;
    size_t p = 0;
    p += write_min2(dst + p, hour);
    dst[p++] = ':';
    p += write_min2(dst + p, min);
    dst[p++] = ':';
    p += write_min2(dst + p, sec);
    dst[p] = '\0';
    return p;
}

static void free_expand_pool(char **sym_pool, char *buy, char *sell, char *empty_isin, char *empty_currency) {
    for (size_t i = 0; i < 20u; i++) free(sym_pool[i]);
    free(buy);
    free(sell);
    free(empty_isin);
    free(empty_currency);
}

corepdf_status_t corepdf_expand_trades(corepdf_contract_note_t *note, uint64_t count, int64_t seed) {
    if (note == NULL) return COREPDF_ERR_INVALID;
    if (count == 0) return COREPDF_OK;
    note_kind_internal_t kind = kind_of(note);
    if (kind == NOTE_KIND_RETAIL && note->n_trades > 0 && count <= (uint64_t)note->n_trades) {
        return COREPDF_OK;
    }
    if (count > (uint64_t)(SIZE_MAX / sizeof(corepdf_trade_t))) return COREPDF_ERR_RANGE;
    size_t n = (size_t)count;
    bool has_summary = note->summary.total_turnover != 0.0 ||
                       note->summary.brokerage != 0.0 ||
                       note->summary.regulatory_charges != 0.0;

    corepdf_trade_t *fresh = (corepdf_trade_t *)calloc(n, sizeof(corepdf_trade_t));
    if (fresh == NULL) return COREPDF_ERR_NOMEM;

    /* Intern the repeated values once per expansion, lazily on first
     * use, instead of five allocations per trade (2000 trades:
     * ~10k -> ~2k allocations, the rest being the unique times). The
     * pool owns these strings during construction; on success
     * ownership passes to the note through the trades, which share
     * them (see free_trades_array). Every allocated pool entry is
     * referenced by the trade that triggered its allocation, so no
     * pool entry is ever unused. RNG call order/count below is
     * unchanged, so expanded values for a given seed are identical. */
    char *sym_pool[20];
    memset(sym_pool, 0, sizeof(sym_pool));
    char *buy = NULL;
    char *sell = NULL;
    char *empty_isin = NULL;
    char *empty_currency = NULL;
    corepdf_status_t st = COREPDF_OK;
    rng_t rng;
    rng.state = (uint64_t)seed;
    uint64_t hour = 9;
    uint64_t min = 15;
    uint64_t sec = 0;
    double turnover = 0.0;
    for (size_t i = 0; i < n; i++) {
        corepdf_trade_t *t = &fresh[i];
        size_t sym_idx = (size_t)rng_below(&rng, 20);
        bool is_sell = rng_below(&rng, 2) == 1;
        uint64_t qty = (rng_below(&rng, 50) + 1u) * 10u;
        double raw_price = 100.0 + rng_unit(&rng) * 3400.0;
        int64_t cents = (int64_t)trunc(raw_price * 100.0);
        double price = (double)cents / 100.0;
        double total = (double)qty * price;

        char time_buf[32];
        size_t time_len = format_trade_time(time_buf, sizeof(time_buf), hour, min, sec);
        if (time_len == (size_t)-1) {
            st = COREPDF_ERR_RANGE;
            break;
        }
        sec++;
        if (sec >= 60u) {
            sec = 0;
            min++;
        }
        if (min >= 60u) {
            min = 0;
            hour++;
        }

        if (st == COREPDF_OK && sym_pool[sym_idx] == NULL) {
            st = dup_assign(expand_symbols[sym_idx], &sym_pool[sym_idx]);
        }
        if (st == COREPDF_OK && is_sell && sell == NULL) st = dup_assign("SELL", &sell);
        if (st == COREPDF_OK && !is_sell && buy == NULL) st = dup_assign("BUY", &buy);
        if (st == COREPDF_OK && empty_isin == NULL) st = dup_assign("", &empty_isin);
        if (st == COREPDF_OK && empty_currency == NULL) st = dup_assign("", &empty_currency);
        if (st != COREPDF_OK) break;

        t->id = (uint64_t)i + 1u;
        t->qty = qty;
        t->price = price;
        t->total = total;
        t->symbol = sym_pool[sym_idx];
        t->isin = empty_isin;
        t->action = is_sell ? sell : buy;
        t->currency = empty_currency;
        t->time = dup_len(time_buf, time_len);
        if (t->time == NULL) {
            st = COREPDF_ERR_NOMEM;
            break;
        }
        turnover += total;
    }

    if (st != COREPDF_OK) {
        /* Times are unique allocations; pool strings are still owned
         * by the pool here (trades only borrow them), so free each
         * kind exactly once. */
        for (size_t j = 0; j < n; j++) free(fresh[j].time);
        free_expand_pool(sym_pool, buy, sell, empty_isin, empty_currency);
        free(fresh);
        return st;
    }

    /* Pool strings are now owned by the note via the shared trade
     * fields; note_free releases each distinct pointer once. */
    free_trades_array(note->trades, note->n_trades);
    note->trades = fresh;
    note->n_trades = n;
    if (kind == NOTE_KIND_ACTIVE || has_summary) {
        note->summary.total_turnover = turnover;
        if (note->summary.brokerage == 0.0) note->summary.brokerage = 20.0;
        if (note->summary.regulatory_charges == 0.0) note->summary.regulatory_charges = 150.0;
    }
    return COREPDF_OK;
}

/* ------------------------------------------------------------------ */
/* clone_note (Blood clone_note: deep copy, fully independent)         */
/* dst must point at an empty/zeroed note (codebase clone convention). */
/* Every field is duplicated per field even when src came from         */
/* expand_trades and shares strings between its trades, so the clone   */
/* is independent of src and of itself.                                */
/* ------------------------------------------------------------------ */

static corepdf_status_t clone_trade(corepdf_trade_t *dst, const corepdf_trade_t *src) {
    memset(dst, 0, sizeof(*dst));
    dst->id = src->id;
    dst->qty = src->qty;
    dst->price = src->price;
    dst->total = src->total;
    corepdf_status_t st = dup_assign(src->time, &dst->time);
    if (st == COREPDF_OK) st = dup_assign(src->symbol, &dst->symbol);
    if (st == COREPDF_OK) st = dup_assign(src->isin, &dst->isin);
    if (st == COREPDF_OK) st = dup_assign(src->action, &dst->action);
    if (st == COREPDF_OK) st = dup_assign(src->currency, &dst->currency);
    return st;
}

corepdf_status_t corepdf_clone_note(corepdf_contract_note_t *dst, const corepdf_contract_note_t *src) {
    if (dst == NULL || src == NULL) return COREPDF_ERR_INVALID;
    if (src->metadata.n_keywords > 0 && src->metadata.keywords == NULL) return COREPDF_ERR_INVALID;
    if (src->n_trades > 0 && src->trades == NULL) return COREPDF_ERR_INVALID;

    corepdf_contract_note_t tmp;
    memset(&tmp, 0, sizeof(tmp));
    corepdf_status_t st = dup_assign(src->document_type, &tmp.document_type);
    if (st == COREPDF_OK) st = dup_assign(src->compliance.pdf_standard, &tmp.compliance.pdf_standard);
    if (st == COREPDF_OK) st = dup_assign(src->compliance.accessibility, &tmp.compliance.accessibility);
    if (st == COREPDF_OK) st = dup_assign(src->compliance.icc_profile, &tmp.compliance.icc_profile);
    if (st == COREPDF_OK) st = dup_assign(src->metadata.title, &tmp.metadata.title);
    if (st == COREPDF_OK) st = dup_assign(src->metadata.author, &tmp.metadata.author);
    if (st == COREPDF_OK) st = dup_assign(src->metadata.subject, &tmp.metadata.subject);
    if (st == COREPDF_OK) st = dup_assign(src->features.watermark, &tmp.features.watermark);
    if (st == COREPDF_OK) st = dup_assign(src->client.name, &tmp.client.name);
    if (st == COREPDF_OK) st = dup_assign(src->client.code, &tmp.client.code);
    if (st == COREPDF_OK) st = dup_assign(src->client.pan, &tmp.client.pan);
    if (st == COREPDF_OK) st = dup_assign(src->footer.font, &tmp.footer.font);
    if (st == COREPDF_OK) st = dup_assign(src->footer.text, &tmp.footer.text);
    if (st == COREPDF_OK) st = dup_assign(src->footer.link, &tmp.footer.link);
    if (st == COREPDF_OK) st = dup_assign(src->digital_signature.reason, &tmp.digital_signature.reason);
    if (st == COREPDF_OK) st = dup_assign(src->digital_signature.location, &tmp.digital_signature.location);
    if (st == COREPDF_OK) st = dup_assign(src->digital_signature.contact_info, &tmp.digital_signature.contact_info);
    if (st == COREPDF_OK) st = dup_assign(src->compliance_audit.timestamp, &tmp.compliance_audit.timestamp);
    if (st != COREPDF_OK) goto fail;

    tmp.features.bookmarks = src->features.bookmarks;
    tmp.features.internal_links = src->features.internal_links;
    tmp.digital_signature.enable = src->digital_signature.enable;
    tmp.financials = src->financials;
    tmp.summary = src->summary;
    tmp.compliance_audit.auditor_signature_placeholder = src->compliance_audit.auditor_signature_placeholder;

    if (src->metadata.n_keywords > 0) {
        if (src->metadata.n_keywords > SIZE_MAX / sizeof(char *)) {
            st = COREPDF_ERR_RANGE;
            goto fail;
        }
        tmp.metadata.keywords = (char **)calloc(src->metadata.n_keywords, sizeof(char *));
        if (tmp.metadata.keywords == NULL) {
            st = COREPDF_ERR_NOMEM;
            goto fail;
        }
        tmp.metadata.n_keywords = src->metadata.n_keywords;
        for (size_t i = 0; i < src->metadata.n_keywords; i++) {
            st = dup_assign(src->metadata.keywords[i], &tmp.metadata.keywords[i]);
            if (st != COREPDF_OK) goto fail;
        }
    }

    if (src->n_trades > 0) {
        if (src->n_trades > SIZE_MAX / sizeof(corepdf_trade_t)) {
            st = COREPDF_ERR_RANGE;
            goto fail;
        }
        tmp.trades = (corepdf_trade_t *)calloc(src->n_trades, sizeof(corepdf_trade_t));
        if (tmp.trades == NULL) {
            st = COREPDF_ERR_NOMEM;
            goto fail;
        }
        tmp.n_trades = src->n_trades;
        for (size_t i = 0; i < src->n_trades; i++) {
            st = clone_trade(&tmp.trades[i], &src->trades[i]);
            if (st != COREPDF_OK) goto fail;
        }
    }

    *dst = tmp;
    return COREPDF_OK;

fail:
    corepdf_note_free(&tmp);
    return st;
}

/* ------------------------------------------------------------------ */
/* push_money (Blood money)                                            */
/* cents = round(v*100); "Rs." + optional "-" + whole + "." +          */
/* two-digit fraction. Zero is "Rs.0.00" (no dash, not "-"); a tiny    */
/* negative rounding to 0 cents keeps the dash ("Rs.-0.00").           */
/* ------------------------------------------------------------------ */

corepdf_status_t corepdf_push_money(corepdf_buf_t *buf, double value) {
    if (buf == NULL) return COREPDF_ERR_INVALID;
    if (!isfinite(value)) return COREPDF_ERR_RANGE;
    double scaled = round(value * 100.0);
    if (!isfinite(scaled) || scaled >= 9223372036854775808.0 || scaled < -9223372036854775808.0) {
        return COREPDF_ERR_RANGE;
    }
    int64_t cents_total = (int64_t)scaled;
    bool neg = cents_total < 0 || (value < 0.0 && cents_total == 0);
    uint64_t abs_cents = cents_total < 0
        ? (uint64_t)(-(cents_total + 1)) + 1u
        : (uint64_t)cents_total;
    uint64_t whole = abs_cents / 100u;
    uint64_t frac = abs_cents % 100u;
    /* Manual digit formatting into a stack buffer, one push_bytes:
     * byte-identical to the former "Rs.%llu.%02llu" push_fmt (which
     * ran vsnprintf twice) for every value. Max length is
     * "Rs.-" + 17 digits + "." + 2 = 24 < sizeof(tmp). */
    char rev[20];
    size_t rlen = 0;
    uint64_t w = whole;
    do {
        rev[rlen++] = (char)('0' + (unsigned)(w % 10u));
        w /= 10u;
    } while (w != 0);
    char tmp[32];
    size_t p = 0;
    tmp[p++] = 'R';
    tmp[p++] = 's';
    tmp[p++] = '.';
    if (neg) tmp[p++] = '-';
    while (rlen != 0) tmp[p++] = rev[--rlen];
    tmp[p++] = '.';
    tmp[p++] = (char)('0' + (unsigned)(frac / 10u));
    tmp[p++] = (char)('0' + (unsigned)(frac % 10u));
    return corepdf_buf_push_bytes(buf, tmp, p);
}
