#ifndef COREPDF_MODEL_H
#define COREPDF_MODEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "buf.h"
#include "status.h"

/* Zerodha domain JSON model (Blood model.blood, phase 8). All char*
 * fields and arrays are owned by the note; release with note_free. */
typedef struct corepdf_compliance { char *pdf_standard, *accessibility, *icc_profile; } corepdf_compliance_t;
typedef struct corepdf_metadata {
    char *title, *author, *subject;
    char **keywords; size_t n_keywords; /* owned */
} corepdf_metadata_t;
typedef struct corepdf_features { bool bookmarks, internal_links; char *watermark; } corepdf_features_t;
typedef struct corepdf_client { char *name, *code, *pan; } corepdf_client_t;
typedef struct corepdf_footer { char *font, *text, *link; } corepdf_footer_t;
typedef struct corepdf_digital_sig { bool enable; char *reason, *location, *contact_info; } corepdf_digital_sig_t;
typedef struct corepdf_trade {
    uint64_t id; char *time, *symbol, *isin, *action;
    uint64_t qty; double price, total; char *currency;
} corepdf_trade_t;
typedef struct corepdf_financials { double net_obligation, stt_tax; } corepdf_financials_t;
typedef struct corepdf_summary { double total_turnover, brokerage, regulatory_charges; } corepdf_summary_t;
typedef struct corepdf_audit { char *timestamp; bool auditor_signature_placeholder; } corepdf_audit_t;

typedef struct corepdf_contract_note {
    char *document_type;
    corepdf_compliance_t compliance;
    corepdf_metadata_t metadata;
    corepdf_features_t features;
    corepdf_client_t client;
    corepdf_footer_t footer;
    corepdf_digital_sig_t digital_signature;
    corepdf_trade_t *trades; size_t n_trades; /* owned */
    corepdf_financials_t financials;
    corepdf_summary_t summary;
    corepdf_audit_t compliance_audit;
} corepdf_contract_note_t;

corepdf_status_t corepdf_note_from_json(corepdf_contract_note_t *out, const char *text, size_t len);
corepdf_status_t corepdf_load_note(corepdf_contract_note_t *out, const char *path);
void corepdf_note_free(corepdf_contract_note_t *note);
corepdf_status_t corepdf_expand_trades(corepdf_contract_note_t *note, uint64_t count, int64_t seed);
corepdf_status_t corepdf_clone_note(corepdf_contract_note_t *dst, const corepdf_contract_note_t *src);
corepdf_status_t corepdf_push_money(corepdf_buf_t *buf, double value); /* "1,234.50" style, "-" for 0-ish handled inside */
corepdf_status_t corepdf_note_kind(corepdf_buf_t *out, const corepdf_contract_note_t *note);

#endif /* COREPDF_MODEL_H */
