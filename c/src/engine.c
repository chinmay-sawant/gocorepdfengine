#include "engine.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "color.h"
#include "content.h"
#include "doc.h"
#include "meta.h"
#include "page.h"
#include "pdfa.h"
#include "structure.h"

const char *corepdf_usage_text(void) {
    return "usage: corepdf [minimal [out.pdf] | minimal-a4 [out.pdf] | table [out.pdf] | "
           "pdf <tier> <out.pdf|-> [nocomply] | "
           "bench <tier|all> <iters> [cache|nocache] [comply|nocomply]]\n";
}

/* NUL-terminate a buf in place without changing its len, so the bytes can
 * be passed where a C string is expected (doc_add_* and the push_*_dict
 * helpers copy again, so this avoids a separate malloc+memcpy duplicate
 * of every dict built here). reserve(1) guarantees cap > len. */
static corepdf_status_t buf_terminate_cstr(corepdf_buf_t *buf) {
    if (buf == NULL) return COREPDF_ERR_INVALID;
    corepdf_status_t st = corepdf_buf_reserve(buf, 1);
    if (st != COREPDF_OK) return st;
    buf->data[buf->len] = '\0';
    return COREPDF_OK;
}

/* Add a buf's dict bytes at a reserved id, terminating it in place first.
 * doc_add_obj_at copies the dict, so the buf storage stays caller-owned
 * and reusable (reset) across pages within one finish_pdf call. */
static corepdf_status_t add_obj_at_from_buf(corepdf_doc_t *doc, uint64_t id, corepdf_buf_t *buf) {
    corepdf_status_t st = buf_terminate_cstr(buf);
    if (st != COREPDF_OK) return st;
    return corepdf_doc_add_obj_at(doc, id, (const char *)buf->data);
}

/* Grow doc->objects once to hold n_objects + extra entries, so the
 * insert_obj doubling in doc.c does not realloc repeatedly while
 * finish_pdf adds its known object count. Existing objects are
 * preserved by realloc; on failure the doc is unchanged and freeable.
 * This touches only the public struct fields doc.c itself manages. */
static corepdf_status_t reserve_doc_objects(corepdf_doc_t *doc, size_t extra_objects) {
    if (doc == NULL) return COREPDF_ERR_INVALID;
    if (doc->n_objects != 0 && doc->objects == NULL) return COREPDF_ERR_INVALID;
    if (extra_objects > SIZE_MAX - doc->n_objects) return COREPDF_ERR_RANGE;
    size_t need = doc->n_objects + extra_objects;
    if (need <= doc->cap_objects) return COREPDF_OK;
    if (need > SIZE_MAX / sizeof(corepdf_obj_t)) return COREPDF_ERR_RANGE;
    corepdf_obj_t *next = (corepdf_obj_t *)realloc(doc->objects, need * sizeof(*next));
    if (next == NULL) return COREPDF_ERR_NOMEM;
    doc->objects = next;
    doc->cap_objects = need;
    return COREPDF_OK;
}

static corepdf_status_t dup_cstr(const char *text, char **out) {
    if (out == NULL) return COREPDF_ERR_INVALID;
    *out = NULL;
    const char *src = text != NULL ? text : "";
    size_t n = strlen(src);
    if (n == SIZE_MAX) return COREPDF_ERR_RANGE;
    char *copy = (char *)malloc(n + 1);
    if (copy == NULL) return COREPDF_ERR_NOMEM;
    memcpy(copy, src, n + 1);
    *out = copy;
    return COREPDF_OK;
}

/* Port of Blood engine.blood finish_pdf (lines 40-70).
 *
 * Structure objects: Blood's finish_pdf does NOT build or insert any
 * structure objects and takes no manager. Callers (generate_minimal_pdf,
 * render) build them via build_structure_objects and push them into the
 * doc BEFORE calling finish_pdf, and pass the UA catalog entries
 * (StructTreeRoot etc.) inside catalog_extra. Here finish_pdf only
 * appends the optional /Info reference to a copy of catalog_extra.
 *
 * Ownership: caller owns doc and pages; neither is freed here. On error
 * the doc is left freeable by the caller (any objects already added stay
 * in the doc) and out is reset. */
corepdf_status_t corepdf_finish_pdf(corepdf_doc_t *doc, const corepdf_finish_opts_t *opts,
                                    const corepdf_page_spec_t *pages, size_t n_pages,
                                    const char *catalog_extra, corepdf_buf_t *out) {
    corepdf_status_t st = COREPDF_OK;
    /* One allocation split in two halves: content ids, then page ids.
     * Every entry is overwritten by the alloc loops below before use. */
    uint64_t *ids = NULL;
    uint64_t *content_ids = NULL;
    uint64_t *page_ids = NULL;
    corepdf_buf_t tmp;
    corepdf_buf_t extra;
    corepdf_buf_init(&tmp);
    corepdf_buf_init(&extra);

    if (doc == NULL || opts == NULL || pages == NULL || out == NULL || n_pages == 0) {
        st = COREPDF_ERR_INVALID;
        goto fail;
    }
    if (n_pages > SIZE_MAX / (2 * sizeof(uint64_t))) {
        st = COREPDF_ERR_RANGE;
        goto fail;
    }
    /* finish_pdf adds exactly this many objects: one content stream and
     * one page dict per page, the Pages object, the Catalog object, and
     * the Info object unless PDFA4 omits it. Reserve once, up front. */
    size_t finish_objects = 2 * n_pages + 2;
    if ((opts->mode & COREPDF_MODE_PDFA4) == 0) finish_objects++;
    st = reserve_doc_objects(doc, finish_objects);
    if (st != COREPDF_OK) goto fail;
    ids = (uint64_t *)malloc(2 * n_pages * sizeof(*ids));
    if (ids == NULL) {
        st = COREPDF_ERR_NOMEM;
        goto fail;
    }
    content_ids = ids;
    page_ids = ids + n_pages;

    if ((opts->mode & COREPDF_MODE_PDFA4) != 0) {
        doc->mode |= COREPDF_MODE_EMBED_FONTS;
    }

    /* catalog_id then pages_id FIRST, stored on the doc. */
    uint64_t catalog_id = 0;
    uint64_t pages_id = 0;
    st = corepdf_doc_alloc_id(doc, &catalog_id);
    if (st != COREPDF_OK) goto fail;
    st = corepdf_doc_alloc_id(doc, &pages_id);
    if (st != COREPDF_OK) goto fail;
    doc->catalog_id = catalog_id;
    doc->pages_id = pages_id;

    /* Reserve content ids for all pages, then page ids. */
    for (size_t i = 0; i < n_pages; i++) {
        st = corepdf_doc_alloc_id(doc, &content_ids[i]);
        if (st != COREPDF_OK) goto fail;
    }
    for (size_t i = 0; i < n_pages; i++) {
        st = corepdf_doc_alloc_id(doc, &page_ids[i]);
        if (st != COREPDF_OK) goto fail;
    }

    /* Stream objects (compress=true) holding spec.content. */
    for (size_t i = 0; i < n_pages; i++) {
        st = corepdf_doc_add_stream_obj_at(doc, content_ids[i], "",
                                           pages[i].content.data, pages[i].content.len, true);
        if (st != COREPDF_OK) goto fail;
    }

    /* Page objects at the reserved ids. tmp is NUL-terminated in place
     * and doc_add_obj_at copies it, so no per-page duplicate is made. */
    for (size_t i = 0; i < n_pages; i++) {
        corepdf_buf_reset(&tmp);
        st = corepdf_push_page_dict(&tmp, &pages[i], pages_id, content_ids[i]);
        if (st != COREPDF_OK) goto fail;
        st = add_obj_at_from_buf(doc, page_ids[i], &tmp);
        if (st != COREPDF_OK) goto fail;
    }

    /* Pages object (kids + count). */
    corepdf_buf_reset(&tmp);
    st = corepdf_push_pages_dict(&tmp, page_ids, n_pages);
    if (st != COREPDF_OK) goto fail;
    st = add_obj_at_from_buf(doc, pages_id, &tmp);
    if (st != COREPDF_OK) goto fail;

    /* Build the catalog extra in place: append /Info only when not
     * PDFA4 (under A-4 the Info object is omitted entirely; the
     * assembler trailer has no /Info). */
    st = corepdf_buf_push_str(&extra, catalog_extra != NULL ? catalog_extra : "");
    if (st != COREPDF_OK) goto fail;
    if ((opts->mode & COREPDF_MODE_PDFA4) == 0) {
        corepdf_buf_reset(&tmp);
        st = corepdf_push_info_dict(&tmp, opts->title != NULL ? opts->title : "",
                                    opts->author != NULL ? opts->author : "");
        if (st != COREPDF_OK) goto fail;
        st = buf_terminate_cstr(&tmp);
        if (st != COREPDF_OK) goto fail;
        uint64_t info_id = 0;
        st = corepdf_doc_add_obj(doc, (const char *)tmp.data, &info_id);
        if (st != COREPDF_OK) goto fail;
        st = corepdf_buf_push_fmt(&extra, "/Info %llu 0 R ", (unsigned long long)info_id);
        if (st != COREPDF_OK) goto fail;
    }

    /* Catalog object at the reserved id. extra is passed to
     * push_catalog_dict in place (push_catalog_dict copies it into
     * tmp), and the finished dict is copied by doc_add_obj_at. */
    st = buf_terminate_cstr(&extra);
    if (st != COREPDF_OK) goto fail;
    corepdf_buf_reset(&tmp);
    st = corepdf_push_catalog_dict(&tmp, pages_id, (const char *)extra.data);
    if (st != COREPDF_OK) goto fail;
    st = add_obj_at_from_buf(doc, catalog_id, &tmp);
    if (st != COREPDF_OK) goto fail;

    st = corepdf_doc_build_pdf(doc, out);
    if (st != COREPDF_OK) goto fail;

    free(ids);
    corepdf_buf_free(&tmp);
    corepdf_buf_free(&extra);
    return COREPDF_OK;

fail:
    free(ids);
    corepdf_buf_free(&tmp);
    corepdf_buf_free(&extra);
    if (out != NULL) corepdf_buf_reset(out);
    return st;
}

/* Port of Blood engine.blood generate_minimal_pdf (lines 72-168).
 *
 * Font emit follows Blood's emit_fonts exactly in observable output:
 * with no registry faces emit_fonts returns the placeholder Type1
 * Helvetica dict (Blood font.blood line 822), so the plain PDF20 /
 * empty-registry path uses that same placeholder dict directly without
 * a registry emit call. Populated registries, and the PDFA4/PDFUA2
 * paths, go through corepdf_emit_fonts as Blood does. */
corepdf_status_t corepdf_generate_minimal_pdf(corepdf_buf_t *out, const char *text, corepdf_mode_t mode,
                                              double font_size, corepdf_font_registry_t *reg) {
    corepdf_status_t st = COREPDF_OK;
    corepdf_doc_t doc;
    corepdf_content_t content;
    corepdf_page_spec_t spec;
    corepdf_struct_manager_t mgr;
    corepdf_font_res_t *fonts = NULL;
    size_t n_fonts = 0;
    bool doc_inited = false;
    bool content_inited = false;
    bool spec_started = false;
    bool spec_inited = false;
    corepdf_buf_t date_buf;
    corepdf_buf_t docid_buf;
    corepdf_buf_t inst_buf;
    corepdf_buf_t cs_buf;
    corepdf_buf_t extra_buf;
    uint64_t meta_id = 0;
    uint64_t srgb_id = 0;
    uint64_t gray_id = 0;
    uint64_t oi_id = 0;

    memset(&doc, 0, sizeof(doc));
    memset(&content, 0, sizeof(content));
    memset(&spec, 0, sizeof(spec));
    memset(&mgr, 0, sizeof(mgr));
    corepdf_buf_init(&date_buf);
    corepdf_buf_init(&docid_buf);
    corepdf_buf_init(&inst_buf);
    corepdf_buf_init(&cs_buf);
    corepdf_buf_init(&extra_buf);

    if (out == NULL) return COREPDF_ERR_INVALID;
    if (text == NULL || reg == NULL) {
        st = COREPDF_ERR_INVALID;
        goto done;
    }

    corepdf_doc_init(&doc, mode);
    doc_inited = true;
    if ((doc.mode & COREPDF_MODE_PDFA4) != 0) {
        doc.mode |= COREPDF_MODE_EMBED_FONTS;
    }
    const bool is_a4 = (doc.mode & COREPDF_MODE_PDFA4) != 0;
    const bool is_ua = (doc.mode & COREPDF_MODE_PDFUA2) != 0;
    const bool embed = (doc.mode & COREPDF_MODE_EMBED_FONTS) != 0;

    const char *face_name = "";
    const char *res_name = "F1";
    if (reg->n_faces > 0 && reg->faces != NULL) {
        if (reg->faces[0].name != NULL) face_name = reg->faces[0].name;
        if (reg->res_names != NULL && reg->res_names[0] != NULL) res_name = reg->res_names[0];
    }
    if (embed && reg->n_faces > 0) {
        st = corepdf_font_track_text(reg, face_name, text);
        if (st != COREPDF_OK) goto done;
        st = corepdf_font_ensure_ascii(reg, face_name);
        if (st != COREPDF_OK) goto done;
    }

    st = corepdf_content_init(&content);
    if (st != COREPDF_OK) goto done;
    content_inited = true;
    if (is_ua) {
        st = corepdf_c_bdc(&content, "P", 0);
        if (st != COREPDF_OK) goto done;
    }
    st = corepdf_c_bt(&content);
    if (st != COREPDF_OK) goto done;
    st = corepdf_c_tf(&content, res_name, font_size);
    if (st != COREPDF_OK) goto done;
    st = corepdf_c_td(&content, 72.0, 691.89);
    if (st != COREPDF_OK) goto done;
    if (embed && reg->n_faces > 0) {
        st = corepdf_c_tj_cid(&content, text);
    } else {
        st = corepdf_c_tj(&content, text);
    }
    if (st != COREPDF_OK) goto done;
    st = corepdf_c_et(&content);
    if (st != COREPDF_OK) goto done;
    if (is_ua) {
        st = corepdf_c_emc(&content);
        if (st != COREPDF_OK) goto done;
    }

    /* Fonts: registry emit when Blood would emit from the registry
     * (populated registry, or the PDFA4/PDFUA2 paths); otherwise the
     * placeholder standard font dict (Blood emit_fonts empty fallback). */
    const bool use_emit = is_a4 || is_ua || reg->n_faces > 0;
    if (use_emit) {
        st = corepdf_emit_fonts(&doc, reg, doc.mode, &fonts, &n_fonts);
        if (st != COREPDF_OK) goto done;
    } else {
        uint64_t font_id = 0;
        st = corepdf_doc_add_obj(&doc, "/Type /Font /Subtype /Type1 /BaseFont /Helvetica", &font_id);
        if (st != COREPDF_OK) goto done;
        fonts = (corepdf_font_res_t *)calloc(1, sizeof(*fonts));
        if (fonts == NULL) {
            st = COREPDF_ERR_NOMEM;
            goto done;
        }
        n_fonts = 1;
        st = dup_cstr(res_name, &fonts[0].name);
        if (st != COREPDF_OK) goto done;
        fonts[0].obj = font_id;
    }

    if (is_a4) {
        st = corepdf_now_iso8601(&date_buf);
        if (st != COREPDF_OK) goto done;
        st = corepdf_uuid_from(&docid_buf, 1);
        if (st != COREPDF_OK) goto done;
        st = corepdf_uuid_from(&inst_buf, 2);
        if (st != COREPDF_OK) goto done;
        /* cfg strings are borrowed for the add_xmp_obj call only (it
         * copies them into the XMP bytes), so terminate the bufs in
         * place instead of duplicating each one as a malloc'd string. */
        st = buf_terminate_cstr(&date_buf);
        if (st != COREPDF_OK) goto done;
        st = buf_terminate_cstr(&docid_buf);
        if (st != COREPDF_OK) goto done;
        st = buf_terminate_cstr(&inst_buf);
        if (st != COREPDF_OK) goto done;

        corepdf_xmp_cfg_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.title = "Blood minimal";
        cfg.author = "";
        cfg.subject = "";
        cfg.keywords = "";
        cfg.creator = "gocorepdfengine (blood)";
        cfg.producer = "gocorepdfengine (blood)";
        cfg.pdfa = true;
        cfg.pdfua = is_ua;
        cfg.date = (const char *)date_buf.data;
        cfg.document_id = (const char *)docid_buf.data;
        cfg.instance_id = (const char *)inst_buf.data;

        st = corepdf_add_xmp_obj(&doc, &cfg, &meta_id);
        if (st != COREPDF_OK) goto done;
        st = corepdf_add_srgb_obj(&doc, &srgb_id);
        if (st != COREPDF_OK) goto done;
        st = corepdf_add_gray_obj(&doc, &gray_id);
        if (st != COREPDF_OK) goto done;
        st = corepdf_add_output_intent_obj(&doc, srgb_id, &oi_id);
        if (st != COREPDF_OK) goto done;
    }

    if (is_ua) {
        st = corepdf_struct_manager_init(&mgr, true, &doc);
        if (st != COREPDF_OK) goto done;

        /* P element owning MCID 0 on page 0. add_element takes
         * ownership of the elem only on success; on error the caller
         * still owns it and must free it (structure.c contract). */
        corepdf_struct_elem_t p_elem;
        memset(&p_elem, 0, sizeof(p_elem));
        st = corepdf_struct_new_elem(&p_elem, "P", mgr.doc_id);
        if (st != COREPDF_OK) goto done;
        p_elem.mcids = (uint64_t *)calloc(1, sizeof(*p_elem.mcids));
        if (p_elem.mcids == NULL) {
            corepdf_struct_elem_free(&p_elem);
            st = COREPDF_ERR_NOMEM;
            goto done;
        }
        p_elem.mcids[0] = 0;
        p_elem.n_mcids = 1;
        p_elem.page_index = 0;
        st = corepdf_struct_add_element(&mgr, &doc, &p_elem);
        if (st != COREPDF_OK) {
            corepdf_struct_elem_free(&p_elem);
            goto done;
        }
        if (mgr.n_elems == 0 || mgr.elem_ids == NULL) {
            st = COREPDF_ERR_INVALID;
            goto done;
        }
        const uint64_t p_id = mgr.elem_ids[mgr.n_elems - 1];
        if (p_id == 0) {
            st = COREPDF_ERR_INVALID;
            goto done;
        }

        corepdf_struct_elem_t doc_elem;
        memset(&doc_elem, 0, sizeof(doc_elem));
        st = corepdf_struct_new_elem(&doc_elem, "Document", mgr.root_id);
        if (st != COREPDF_OK) goto done;
        doc_elem.kid_refs = (uint64_t *)calloc(1, sizeof(*doc_elem.kid_refs));
        if (doc_elem.kid_refs == NULL) {
            corepdf_struct_elem_free(&doc_elem);
            st = COREPDF_ERR_NOMEM;
            goto done;
        }
        doc_elem.kid_refs[0] = p_id;
        doc_elem.n_kid_refs = 1;
        st = corepdf_struct_add_element(&mgr, &doc, &doc_elem);
        if (st != COREPDF_OK) {
            corepdf_struct_elem_free(&doc_elem);
            goto done;
        }

        /* Build structure objects and insert copies into the doc
         * (Blood pushes sobjs into d.objects; add_*_obj_at copies the
         * dict/stream and keeps the doc sorted by id). */
        corepdf_obj_t *sobjs = NULL;
        size_t n_sobjs = 0;
        st = corepdf_struct_build_objects(&mgr, &sobjs, &n_sobjs);
        if (st != COREPDF_OK) goto done;
        for (size_t i = 0; i < n_sobjs; i++) {
            if (sobjs[i].is_stream) {
                st = corepdf_doc_add_stream_obj_at(&doc, sobjs[i].id, sobjs[i].dict,
                                                   sobjs[i].stream, sobjs[i].stream_len,
                                                   sobjs[i].compress);
            } else {
                st = corepdf_doc_add_obj_at(&doc, sobjs[i].id, sobjs[i].dict);
            }
            if (st != COREPDF_OK) break;
        }
        corepdf_struct_free_objects(sobjs, n_sobjs);
        if (st != COREPDF_OK) goto done;
    }

    spec_started = true;
    st = corepdf_page_spec_init(&spec, 595.28, 841.89);
    if (st != COREPDF_OK) goto done;
    spec_inited = true;

    st = corepdf_buf_push_bytes(&spec.content, content.buf.data, content.buf.len);
    if (st != COREPDF_OK) goto done;
    spec.fonts = fonts;
    spec.n_fonts = n_fonts;
    fonts = NULL;
    n_fonts = 0;

    if (is_a4) {
        st = corepdf_push_page_colorspace_extra(&cs_buf, srgb_id, gray_id);
        if (st != COREPDF_OK) goto done;
        st = buf_terminate_cstr(&cs_buf);
        if (st != COREPDF_OK) goto done;
        /* Transfer cs_buf storage to the spec (page_spec_free frees
         * colorspace_extra) and leave cs_buf empty so its buf_free in
         * cleanup is a no-op. No duplicate string is made. */
        free(spec.colorspace_extra);
        spec.colorspace_extra = (char *)cs_buf.data;
        cs_buf.data = NULL;
        cs_buf.len = 0;
        cs_buf.cap = 0;
    }
    if (is_ua) {
        spec.struct_parents = 0;
    }

    /* catalog_extra_for_minimal (Blood lines 158-168). */
    if (is_a4) {
        st = corepdf_push_output_intents_entry(&extra_buf, oi_id);
        if (st != COREPDF_OK) goto done;
        st = corepdf_buf_push_fmt(&extra_buf, "/Metadata %llu 0 R ",
                                  (unsigned long long)meta_id);
        if (st != COREPDF_OK) goto done;
    }
    if (is_ua) {
        st = corepdf_struct_catalog_extra(&extra_buf, &mgr);
        if (st != COREPDF_OK) goto done;
    }
    /* finish_pdf copies catalog_extra into its own buf, so pass
     * extra_buf in place (terminated) with no duplicate string. */
    st = buf_terminate_cstr(&extra_buf);
    if (st != COREPDF_OK) goto done;

    corepdf_finish_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.mode = doc.mode;
    opts.title = "Blood minimal";
    opts.author = "";
    opts.lang = "en-US";
    st = corepdf_finish_pdf(&doc, &opts, &spec, 1, (const char *)extra_buf.data, out);

done:
    corepdf_font_res_free_vec(fonts, n_fonts);
    corepdf_buf_free(&date_buf);
    corepdf_buf_free(&docid_buf);
    corepdf_buf_free(&inst_buf);
    corepdf_buf_free(&cs_buf);
    corepdf_buf_free(&extra_buf);
    if (spec_inited) {
        corepdf_page_spec_free(&spec);
    } else if (spec_started) {
        /* page_spec_init failed partway; arrays are NULL/empty per
         * types.c, so freeing the spec is still safe. */
        corepdf_page_spec_free(&spec);
    }
    if (content_inited) corepdf_content_free(&content);
    corepdf_struct_manager_free(&mgr);
    if (doc_inited) corepdf_doc_free(&doc);
    if (st != COREPDF_OK) corepdf_buf_reset(out);
    return st;
}
