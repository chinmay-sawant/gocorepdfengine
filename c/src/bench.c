#include "bench.h"
#include "color.h"
#include "content.h"
#include "doc.h"
#include "engine.h"
#include "font.h"
#include "meta.h"
#include "pdfa.h"
#include "render.h"
#include "structure.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Benchmark driver, ported from blood/bench.blood. Tier names: "retail",
 * "active", "hft"; unknown tiers fall back to retail (Blood tier_file).
 * Ownership: prepare_note's dst is a caller-owned note to release with
 * corepdf_note_free; bench_generation frees every note/pdf/registry it
 * creates on success and on error, and writes *out_checksum only on
 * success (iterations == 0 yields checksum 0 without touching disk). */

const char *corepdf_tier_file(const char *tier) {
    if (tier != NULL && strcmp(tier, "active") == 0) return "active_trader.json";
    if (tier != NULL && strcmp(tier, "hft") == 0) return "hft_algo.json";
    return "retail_investor.json";
}

uint64_t corepdf_tier_trade_count(const char *tier) {
    if (tier != NULL && strcmp(tier, "active") == 0) return 40;
    if (tier != NULL && strcmp(tier, "hft") == 0) return 2000;
    return 0;
}

int64_t corepdf_tier_cached_seed(const char *tier) {
    if (tier != NULL && strcmp(tier, "active") == 0) return 43;
    if (tier != NULL && strcmp(tier, "hft") == 0) return 44;
    return 42;
}

uint64_t corepdf_checksum_bytes(const unsigned char *data, size_t len) {
    uint64_t acc = (uint64_t)len;
    if (data == NULL) return acc;
    for (size_t i = 0; i < len; i += 997) acc += (uint64_t)data[i];
    return acc;
}

static bool path_exists(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) return false;
    if (fclose(fp) != 0) return false;
    return true;
}

static corepdf_status_t build_candidate(char **out, const char *prefix, const char *file) {
    size_t plen = strlen(prefix);
    size_t flen = strlen(file);
    if (flen > SIZE_MAX - plen - 1) return COREPDF_ERR_RANGE;
    size_t total = plen + flen + 1;
    char *candidate = (char *)malloc(total);
    if (candidate == NULL) return COREPDF_ERR_NOMEM;
    memcpy(candidate, prefix, plen);
    memcpy(candidate + plen, file, flen);
    candidate[plen + flen] = '\0';
    *out = candidate;
    return COREPDF_OK;
}

corepdf_status_t corepdf_resolve_note_path(corepdf_buf_t *out, const char *file) {
    if (out == NULL || file == NULL || file[0] == '\0') return COREPDF_ERR_INVALID;
    char *preferred = NULL;
    char *fallback = NULL;
    corepdf_status_t st = build_candidate(&preferred, "../sampledata/zerodha/", file);
    if (st == COREPDF_OK) st = build_candidate(&fallback, "sampledata/zerodha/", file);
    if (st == COREPDF_OK) {
        const char *chosen = path_exists(preferred) ? preferred : fallback;
        st = corepdf_buf_push_str(out, chosen);
    }
    free(preferred);
    free(fallback);
    return st;
}

corepdf_status_t corepdf_prepare_note(corepdf_contract_note_t *dst, const corepdf_contract_note_t *base, const char *tier, int64_t seed) {
    if (dst == NULL || base == NULL || tier == NULL) return COREPDF_ERR_INVALID;
    if (dst == base) return COREPDF_ERR_INVALID;
    memset(dst, 0, sizeof(*dst));
    corepdf_status_t st = corepdf_clone_note(dst, base);
    if (st != COREPDF_OK) {
        corepdf_note_free(dst);
        return st;
    }
    uint64_t count = corepdf_tier_trade_count(tier);
    if (count > 0) {
        st = corepdf_expand_trades(dst, count, seed);
        if (st != COREPDF_OK) {
            corepdf_note_free(dst);
            return st;
        }
    }
    return COREPDF_OK;
}

corepdf_status_t corepdf_bench_generation(const char *tier, uint64_t iterations, bool cache, bool compliant, uint64_t *out_checksum) {
    if (tier == NULL || out_checksum == NULL) return COREPDF_ERR_INVALID;
    if (iterations == 0) {
        *out_checksum = 0;
        return COREPDF_OK;
    }

    corepdf_buf_t path_buf;
    corepdf_buf_init(&path_buf);
    corepdf_status_t st = corepdf_resolve_note_path(&path_buf, corepdf_tier_file(tier));
    if (st != COREPDF_OK) {
        corepdf_buf_free(&path_buf);
        return st;
    }
    if (path_buf.len > SIZE_MAX - 1) {
        corepdf_buf_free(&path_buf);
        return COREPDF_ERR_RANGE;
    }
    char *path_str = (char *)malloc(path_buf.len + 1);
    if (path_str == NULL) {
        corepdf_buf_free(&path_buf);
        return COREPDF_ERR_NOMEM;
    }
    if (path_buf.len != 0) memcpy(path_str, path_buf.data, path_buf.len);
    path_str[path_buf.len] = '\0';
    corepdf_buf_free(&path_buf);

    corepdf_contract_note_t base;
    memset(&base, 0, sizeof(base));
    st = corepdf_load_note(&base, path_str);
    free(path_str);
    if (st != COREPDF_OK) {
        corepdf_note_free(&base);
        return st;
    }

    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    uint64_t idx = 0;
    (void)corepdf_font_register_standard(&reg, "Helvetica", &idx);
    (void)corepdf_font_register_standard(&reg, "Helvetica-Bold", &idx);

    corepdf_render_opts_t opts;
    opts.compliant = compliant;
    opts.watermark = "";

    corepdf_buf_t pdf;
    corepdf_buf_init(&pdf);
    uint64_t checksum = 0;

    if (cache) {
        corepdf_contract_note_t prepared;
        memset(&prepared, 0, sizeof(prepared));
        st = corepdf_prepare_note(&prepared, &base, tier, corepdf_tier_cached_seed(tier));
        if (st == COREPDF_OK) {
            for (uint64_t i = 0; i < iterations && st == COREPDF_OK; i++) {
                st = corepdf_font_clear_used(&reg);
                if (st == COREPDF_OK) {
                    corepdf_buf_reset(&pdf);
                    st = corepdf_render_note_reg(&prepared, &opts, &reg, &pdf);
                }
                if (st == COREPDF_OK) checksum += corepdf_checksum_bytes(pdf.data, pdf.len);
            }
        }
        corepdf_note_free(&prepared);
    } else {
        int64_t seed = 42;
        for (uint64_t i = 0; i < iterations; i++) {
            corepdf_contract_note_t note;
            memset(&note, 0, sizeof(note));
            st = corepdf_prepare_note(&note, &base, tier, seed);
            if (st == COREPDF_OK) {
                st = corepdf_font_clear_used(&reg);
                if (st == COREPDF_OK) {
                    corepdf_buf_reset(&pdf);
                    st = corepdf_render_note_reg(&note, &opts, &reg, &pdf);
                }
                if (st == COREPDF_OK) checksum += corepdf_checksum_bytes(pdf.data, pdf.len);
            }
            corepdf_note_free(&note);
            if (st != COREPDF_OK) break;
            seed++;
        }
    }

    corepdf_buf_free(&pdf);
    corepdf_font_registry_free(&reg);
    corepdf_note_free(&base);
    if (st == COREPDF_OK) *out_checksum = checksum;
    return st;
}

/* ---- Page-count scaling benchmark (benchpages) ----
 * Generates PDFs with exactly `pages` pages of identical content in
 * every engine: header band, "Page i of N" title, 12 deterministic
 * rows. Compliant mode mirrors render_note_reg assembly (embedded
 * fonts, one P StructElem per page with MCID 0, XMP pdfa+pdfua,
 * OutputIntent + ICC colorspaces); nocomply is plain PDF 2.0. */

static char *bench_buf_to_cstr(const corepdf_buf_t *buf) {
    char *s = (char *)malloc(buf->len + 1);
    if (s == NULL) return NULL;
    if (buf->len != 0) memcpy(s, buf->data, buf->len);
    s[buf->len] = '\0';
    return s;
}

static corepdf_status_t draw_bench_line(corepdf_content_t *cb, corepdf_font_registry_t *reg,
                                        const char *font_res, bool embed, const char *text,
                                        double size, double x, double y, double r, double g, double b) {
    corepdf_status_t st = COREPDF_OK;
    if (embed) (void)corepdf_font_track_text(reg, "Helvetica", text);
    if (st == COREPDF_OK) st = corepdf_c_rg(cb, r, g, b);
    if (st == COREPDF_OK) st = corepdf_c_bt(cb);
    if (st == COREPDF_OK) st = corepdf_c_tf(cb, font_res, size);
    if (st == COREPDF_OK) st = corepdf_c_td(cb, x, y);
    if (st == COREPDF_OK) st = embed ? corepdf_c_tj_cid(cb, text) : corepdf_c_tj(cb, text);
    if (st == COREPDF_OK) st = corepdf_c_et(cb);
    return st;
}

static corepdf_status_t build_bench_page(corepdf_content_t *cb, corepdf_font_registry_t *reg,
                                         uint64_t page_no, uint64_t n_pages, bool embed,
                                         const char *font_res) {
    char line[96];
    corepdf_status_t st = corepdf_c_q(cb);
    if (st == COREPDF_OK) st = corepdf_c_rg(cb, 33.0 / 255.0, 97.0 / 255.0, 140.0 / 255.0);
    if (st == COREPDF_OK) st = corepdf_c_re(cb, 36.0, 770.0, 523.0, 36.0);
    if (st == COREPDF_OK) st = corepdf_c_f(cb);
    int n = snprintf(line, sizeof(line), "Page %llu of %llu", (unsigned long long)page_no,
                     (unsigned long long)n_pages);
    if (n < 0 || (size_t)n >= sizeof(line)) return COREPDF_ERR_RANGE;
    if (st == COREPDF_OK)
        st = draw_bench_line(cb, reg, font_res, embed, line, 14.0, 48.0, 782.0, 1.0, 1.0, 1.0);
    for (uint64_t row = 0; st == COREPDF_OK && row < 12; row++) {
        n = snprintf(line, sizeof(line), "Row %llu RELIANCE 10 2500.00",
                     (unsigned long long)(row + 1));
        if (n < 0 || (size_t)n >= sizeof(line)) return COREPDF_ERR_RANGE;
        double y = 720.0 - (double)row * 24.0;
        if (row % 2 == 0) {
            st = draw_bench_line(cb, reg, font_res, embed, line, 10.0, 48.0, y,
                                 39.0 / 255.0, 174.0 / 255.0, 96.0 / 255.0);
        } else {
            st = draw_bench_line(cb, reg, font_res, embed, line, 10.0, 48.0, y,
                                 231.0 / 255.0, 76.0 / 255.0, 60.0 / 255.0);
        }
    }
    if (st == COREPDF_OK) st = corepdf_c_Q(cb);
    return st;
}

static corepdf_status_t generate_pages_pdf_reg(uint64_t pages, bool compliant,
                                               corepdf_font_registry_t *reg, corepdf_buf_t *out) {
    const double page_w = 595.28;
    const double page_h = 841.89;
    corepdf_mode_t mode = COREPDF_MODE_PDF20;
    if (compliant) mode |= COREPDF_MODE_PDFA4 | COREPDF_MODE_PDFUA2 | COREPDF_MODE_EMBED_FONTS;
    bool embed = (mode & COREPDF_MODE_EMBED_FONTS) != 0;

    corepdf_status_t st = COREPDF_OK;
    corepdf_doc_t doc;
    memset(&doc, 0, sizeof(doc));
    corepdf_doc_init(&doc, mode);
    corepdf_font_res_t *fonts = NULL;
    size_t n_fonts = 0;
    corepdf_page_spec_t *specs = NULL;
    corepdf_struct_manager_t mgr;
    memset(&mgr, 0, sizeof(mgr));
    bool mgr_started = false;
    uint64_t *p_ids = NULL;
    corepdf_obj_t *sobjs = NULL;
    size_t n_sobjs = 0;
    char *date_str = NULL;
    char *doc_id_str = NULL;
    char *inst_id_str = NULL;
    char *catalog_str = NULL;
    corepdf_buf_t catalog_extra;
    memset(&catalog_extra, 0, sizeof(catalog_extra));
    corepdf_buf_t temp_out;
    memset(&temp_out, 0, sizeof(temp_out));

    if (pages > SIZE_MAX / sizeof(corepdf_page_spec_t)) return COREPDF_ERR_RANGE;
    specs = (corepdf_page_spec_t *)calloc((size_t)pages, sizeof(corepdf_page_spec_t));
    if (specs == NULL) return COREPDF_ERR_NOMEM;

    /* Font resource name for content building (F1 fallback like layout). */
    char font_res_buf[32];
    const char *font_res = "F1";
    {
        corepdf_buf_t res_buf;
        memset(&res_buf, 0, sizeof(res_buf));
        if (corepdf_font_resource_name(&res_buf, reg, "Helvetica") == COREPDF_OK && res_buf.len != 0 &&
            res_buf.len < sizeof(font_res_buf)) {
            memcpy(font_res_buf, res_buf.data, res_buf.len);
            font_res_buf[res_buf.len] = '\0';
            font_res = font_res_buf;
        }
        corepdf_buf_free(&res_buf);
    }

    for (uint64_t i = 0; st == COREPDF_OK && i < pages; i++) {
        st = corepdf_page_spec_init(&specs[i], page_w, page_h);
        if (st == COREPDF_OK && compliant)
            st = corepdf_buf_push_str(&specs[i].content, "/P << /MCID 0 >> BDC\n");
        if (st == COREPDF_OK) {
            corepdf_content_t cb;
            memset(&cb, 0, sizeof(cb));
            st = corepdf_content_init(&cb);
            if (st == COREPDF_OK) st = build_bench_page(&cb, reg, i + 1, pages, embed, font_res);
            if (st == COREPDF_OK)
                st = corepdf_buf_push_bytes(&specs[i].content, cb.buf.data, cb.buf.len);
            corepdf_content_free(&cb);
        }
        if (st == COREPDF_OK && compliant) st = corepdf_buf_push_str(&specs[i].content, "EMC\n");
        specs[i].tabs_s = compliant;
    }

    if (st == COREPDF_OK && embed) {
        (void)corepdf_font_ensure_ascii(reg, "Helvetica");
        (void)corepdf_font_ensure_ascii(reg, "Helvetica-Bold");
    }
    if (st == COREPDF_OK) st = corepdf_emit_fonts(&doc, reg, mode, &fonts, &n_fonts);

    uint64_t meta_id = 0;
    uint64_t srgb_id = 0;
    uint64_t gray_id = 0;
    uint64_t oi_id = 0;
    if (st == COREPDF_OK && compliant) {
        st = corepdf_struct_manager_init(&mgr, true, &doc);
        mgr_started = (st == COREPDF_OK);
    }
    if (st == COREPDF_OK && compliant) {
        if (pages > SIZE_MAX / sizeof(uint64_t)) {
            st = COREPDF_ERR_RANGE;
        } else if (pages != 0) {
            p_ids = (uint64_t *)malloc((size_t)pages * sizeof(uint64_t));
            if (p_ids == NULL) st = COREPDF_ERR_NOMEM;
        }
    }
    for (uint64_t i = 0; st == COREPDF_OK && compliant && i < pages; i++) {
        corepdf_struct_elem_t elem;
        memset(&elem, 0, sizeof(elem));
        st = corepdf_struct_new_elem(&elem, "P", mgr.doc_id);
        if (st == COREPDF_OK) {
            elem.mcids = (uint64_t *)malloc(sizeof(uint64_t));
            if (elem.mcids == NULL) {
                corepdf_struct_elem_free(&elem);
                st = COREPDF_ERR_NOMEM;
            } else {
                elem.mcids[0] = 0;
                elem.n_mcids = 1;
                elem.page_index = (int64_t)i;
            }
        }
        if (st == COREPDF_OK) {
            st = corepdf_struct_add_element(&mgr, &doc, &elem);
            if (st != COREPDF_OK) corepdf_struct_elem_free(&elem);
        }
        if (st == COREPDF_OK) {
            if (mgr.n_elems == 0 || mgr.elem_ids == NULL) {
                st = COREPDF_ERR_INVALID;
            } else {
                p_ids[i] = mgr.elem_ids[mgr.n_elems - 1];
            }
        }
    }
    if (st == COREPDF_OK && compliant) {
        corepdf_struct_elem_t elem;
        memset(&elem, 0, sizeof(elem));
        st = corepdf_struct_new_elem(&elem, "Document", mgr.root_id);
        if (st == COREPDF_OK) {
            elem.kid_refs = p_ids;
            elem.n_kid_refs = (size_t)pages;
            p_ids = NULL;
            st = corepdf_struct_add_element(&mgr, &doc, &elem);
            if (st != COREPDF_OK) corepdf_struct_elem_free(&elem);
        }
    }
    if (st == COREPDF_OK && compliant) {
        corepdf_buf_t date_buf;
        corepdf_buf_t doc_buf;
        corepdf_buf_t inst_buf;
        memset(&date_buf, 0, sizeof(date_buf));
        memset(&doc_buf, 0, sizeof(doc_buf));
        memset(&inst_buf, 0, sizeof(inst_buf));
        st = corepdf_now_iso8601(&date_buf);
        if (st == COREPDF_OK) st = corepdf_uuid_from(&doc_buf, 1);
        if (st == COREPDF_OK) st = corepdf_uuid_from(&inst_buf, 2);
        if (st == COREPDF_OK) {
            date_str = bench_buf_to_cstr(&date_buf);
            doc_id_str = bench_buf_to_cstr(&doc_buf);
            inst_id_str = bench_buf_to_cstr(&inst_buf);
            if (date_str == NULL || doc_id_str == NULL || inst_id_str == NULL) st = COREPDF_ERR_NOMEM;
        }
        corepdf_buf_free(&date_buf);
        corepdf_buf_free(&doc_buf);
        corepdf_buf_free(&inst_buf);
    }
    if (st == COREPDF_OK && compliant) {
        corepdf_xmp_cfg_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.title = "Page Benchmark";
        cfg.author = "";
        cfg.subject = "";
        cfg.keywords = "";
        cfg.creator = "gocorepdfengine (blood)";
        cfg.producer = "gocorepdfengine (blood)";
        cfg.pdfa = true;
        cfg.pdfua = true;
        cfg.date = date_str;
        cfg.document_id = doc_id_str;
        cfg.instance_id = inst_id_str;
        st = corepdf_add_xmp_obj(&doc, &cfg, &meta_id);
        if (st == COREPDF_OK) st = corepdf_add_srgb_obj(&doc, &srgb_id);
        if (st == COREPDF_OK) st = corepdf_add_gray_obj(&doc, &gray_id);
        if (st == COREPDF_OK) st = corepdf_add_output_intent_obj(&doc, srgb_id, &oi_id);
    }
    if (st == COREPDF_OK && compliant) {
        st = corepdf_struct_build_objects(&mgr, &sobjs, &n_sobjs);
        for (size_t i = 0; st == COREPDF_OK && i < n_sobjs; i++) {
            if (sobjs[i].is_stream) {
                st = corepdf_doc_add_stream_obj_at(&doc, sobjs[i].id, sobjs[i].dict,
                                                    sobjs[i].stream, sobjs[i].stream_len,
                                                    sobjs[i].compress);
            } else {
                st = corepdf_doc_add_obj_at(&doc, sobjs[i].id, sobjs[i].dict);
            }
        }
    }
    if (st == COREPDF_OK && compliant) {
        st = corepdf_push_output_intents_entry(&catalog_extra, oi_id);
        if (st == COREPDF_OK) st = corepdf_struct_catalog_extra(&catalog_extra, &mgr);
        if (st == COREPDF_OK)
            st = corepdf_buf_push_fmt(&catalog_extra, "/Metadata %llu 0 R ",
                                      (unsigned long long)meta_id);
    }
    if (st == COREPDF_OK) {
        catalog_str = bench_buf_to_cstr(&catalog_extra);
        if (catalog_str == NULL) st = COREPDF_ERR_NOMEM;
    }
    for (uint64_t i = 0; st == COREPDF_OK && i < pages; i++) {
        st = corepdf_font_res_clone_vec(fonts, n_fonts, &specs[i].fonts);
        if (st == COREPDF_OK) specs[i].n_fonts = n_fonts;
        if (st == COREPDF_OK && compliant) {
            corepdf_buf_t cs_buf;
            memset(&cs_buf, 0, sizeof(cs_buf));
            st = corepdf_push_page_colorspace_extra(&cs_buf, srgb_id, gray_id);
            if (st == COREPDF_OK) {
                char *cs_str = bench_buf_to_cstr(&cs_buf);
                if (cs_str == NULL) {
                    st = COREPDF_ERR_NOMEM;
                } else {
                    free(specs[i].colorspace_extra);
                    specs[i].colorspace_extra = cs_str;
                }
            }
            corepdf_buf_free(&cs_buf);
        }
        if (st == COREPDF_OK && compliant) {
            int64_t parents = corepdf_struct_page_parents(&mgr, (int64_t)i);
            specs[i].struct_parents = parents >= 0 ? parents : (int64_t)i;
        }
    }
    if (st == COREPDF_OK) {
        corepdf_finish_opts_t fopts;
        memset(&fopts, 0, sizeof(fopts));
        fopts.mode = mode;
        fopts.title = "Page Benchmark";
        fopts.author = "";
        fopts.lang = "en-US";
        st = corepdf_finish_pdf(&doc, &fopts, specs, (size_t)pages, catalog_str, &temp_out);
    }
    if (st == COREPDF_OK) {
        corepdf_buf_reset(out);
        st = corepdf_buf_push_bytes(out, temp_out.data, temp_out.len);
    }

    corepdf_buf_free(&temp_out);
    for (uint64_t i = 0; i < pages; i++) corepdf_page_spec_free(&specs[i]);
    free(specs);
    free(catalog_str);
    corepdf_buf_free(&catalog_extra);
    free(inst_id_str);
    free(doc_id_str);
    free(date_str);
    corepdf_struct_free_objects(sobjs, n_sobjs);
    free(p_ids);
    if (mgr_started) corepdf_struct_manager_free(&mgr);
    corepdf_font_res_free_vec(fonts, n_fonts);
    corepdf_doc_free(&doc);
    return st;
}

corepdf_status_t corepdf_generate_pages_pdf(uint64_t pages, bool compliant, corepdf_buf_t *out) {
    if (pages == 0 || out == NULL) return COREPDF_ERR_INVALID;
    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    uint64_t idx = 0;
    (void)corepdf_font_register_standard(&reg, "Helvetica", &idx);
    idx = 0;
    (void)corepdf_font_register_standard(&reg, "Helvetica-Bold", &idx);
    corepdf_status_t st = generate_pages_pdf_reg(pages, compliant, &reg, out);
    corepdf_font_registry_free(&reg);
    return st;
}

corepdf_status_t corepdf_bench_pages_generation(uint64_t pages, uint64_t iterations, bool compliant,
                                                uint64_t *out_checksum) {
    if (pages == 0 || out_checksum == NULL) return COREPDF_ERR_INVALID;
    if (iterations == 0) {
        *out_checksum = 0;
        return COREPDF_OK;
    }
    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    uint64_t idx = 0;
    (void)corepdf_font_register_standard(&reg, "Helvetica", &idx);
    idx = 0;
    (void)corepdf_font_register_standard(&reg, "Helvetica-Bold", &idx);
    corepdf_buf_t pdf;
    corepdf_buf_init(&pdf);
    uint64_t checksum = 0;
    corepdf_status_t st = COREPDF_OK;
    for (uint64_t i = 0; i < iterations && st == COREPDF_OK; i++) {
        st = corepdf_font_clear_used(&reg);
        if (st == COREPDF_OK) {
            corepdf_buf_reset(&pdf);
            st = generate_pages_pdf_reg(pages, compliant, &reg, &pdf);
        }
        if (st == COREPDF_OK) checksum += corepdf_checksum_bytes(pdf.data, pdf.len);
    }
    corepdf_buf_free(&pdf);
    corepdf_font_registry_free(&reg);
    if (st == COREPDF_OK) *out_checksum = checksum;
    return st;
}
