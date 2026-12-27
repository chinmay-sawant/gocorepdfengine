#ifndef COREPDF_CONTENT_H
#define COREPDF_CONTENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "buf.h"
#include "status.h"

/* Content-stream operators (Blood content.blood). Append-only builder. */
typedef struct corepdf_content {
    corepdf_buf_t buf;
} corepdf_content_t;

corepdf_status_t corepdf_content_init(corepdf_content_t *content);
void corepdf_content_free(corepdf_content_t *content);
const unsigned char *corepdf_content_data(const corepdf_content_t *content);
size_t corepdf_content_len(const corepdf_content_t *content);

corepdf_status_t corepdf_c_bt(corepdf_content_t *c);
corepdf_status_t corepdf_c_et(corepdf_content_t *c);
corepdf_status_t corepdf_c_tf(corepdf_content_t *c, const char *name, double size);
corepdf_status_t corepdf_c_td(corepdf_content_t *c, double tx, double ty);
corepdf_status_t corepdf_c_tj(corepdf_content_t *c, const char *text);
corepdf_status_t corepdf_c_tj_cid(corepdf_content_t *c, const char *text);
corepdf_status_t corepdf_c_tm(corepdf_content_t *c, double a, double b, double cc, double dd, double e, double f);
corepdf_status_t corepdf_c_tl(corepdf_content_t *c, double leading);
corepdf_status_t corepdf_c_re(corepdf_content_t *c, double x, double y, double w, double h);
corepdf_status_t corepdf_c_m(corepdf_content_t *c, double x, double y);
corepdf_status_t corepdf_c_l(corepdf_content_t *c, double x, double y);
corepdf_status_t corepdf_c_h(corepdf_content_t *c);
corepdf_status_t corepdf_c_s(corepdf_content_t *c);
corepdf_status_t corepdf_c_S(corepdf_content_t *c);
corepdf_status_t corepdf_c_f(corepdf_content_t *c);
corepdf_status_t corepdf_c_w(corepdf_content_t *c, double width);
corepdf_status_t corepdf_c_rg(corepdf_content_t *c, double r, double g, double b);
corepdf_status_t corepdf_c_RG(corepdf_content_t *c, double r, double g, double b);
corepdf_status_t corepdf_c_g(corepdf_content_t *c, double gray);
corepdf_status_t corepdf_c_q(corepdf_content_t *c);
corepdf_status_t corepdf_c_Q(corepdf_content_t *c);
corepdf_status_t corepdf_c_cm(corepdf_content_t *c, double a, double b, double cc, double dd, double e, double f);
corepdf_status_t corepdf_c_do(corepdf_content_t *c, const char *name);
corepdf_status_t corepdf_c_bdc(corepdf_content_t *c, const char *tag, uint64_t mcid);
corepdf_status_t corepdf_c_bmc(corepdf_content_t *c, const char *tag);
corepdf_status_t corepdf_c_emc(corepdf_content_t *c);
corepdf_status_t corepdf_c_artifact_top(corepdf_content_t *c);

#endif /* COREPDF_CONTENT_H */
