#include "pdfa.h"

#include "doc.h"

/* PDF/A-4 OutputIntent + colorspace helpers (port of blood/pdfa.blood). */

corepdf_status_t corepdf_add_output_intent_obj(corepdf_doc_t *doc, uint64_t icc_id, uint64_t *out_id) {
    if (doc == NULL || out_id == NULL) return COREPDF_ERR_INVALID;
    corepdf_buf_t dict;
    corepdf_buf_init(&dict);
    corepdf_status_t st = corepdf_buf_push_fmt(
        &dict,
        "/Type /OutputIntent /S /GTS_PDFA1 "
        "/OutputConditionIdentifier (sRGB IEC61966-2.1) "
        "/RegistryName (http://www.color.org) "
        "/Info (sRGB IEC61966-2.1) "
        "/DestOutputProfile %llu 0 R",
        (unsigned long long)icc_id);
    if (st == COREPDF_OK) st = corepdf_buf_push_byte(&dict, 0);
    if (st == COREPDF_OK) {
        st = corepdf_doc_add_obj(doc, (const char *)dict.data, out_id);
    }
    corepdf_buf_free(&dict);
    return st;
}

corepdf_status_t corepdf_push_output_intents_entry(corepdf_buf_t *buf, uint64_t oi_id) {
    if (buf == NULL) return COREPDF_ERR_INVALID;
    return corepdf_buf_push_fmt(buf, "/OutputIntents [%llu 0 R] ", (unsigned long long)oi_id);
}

corepdf_status_t corepdf_push_page_colorspace_extra(corepdf_buf_t *buf, uint64_t srgb_id, uint64_t gray_id) {
    if (buf == NULL) return COREPDF_ERR_INVALID;
    return corepdf_buf_push_fmt(
        buf,
        "/ColorSpace << /DefaultRGB [/ICCBased %llu 0 R] "
        "/DefaultGray [/ICCBased %llu 0 R] >>",
        (unsigned long long)srgb_id, (unsigned long long)gray_id);
}
