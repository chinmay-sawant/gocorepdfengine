#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "bench.h"
#include "color.h"
#include "doc.h"
#include "engine.h"
#include "layout.h"
#include "model.h"
#include "render.h"
#include "status.h"
#include "types.h"

/* CLI dispatch mirroring blood/main.blood. Real generation lands per-module;
 * commands whose backing module is still a scaffold stub fail cleanly with
 * COREPDF_ERR_NOT_IMPLEMENTED instead of producing a wrong PDF. */

static int fail_status(corepdf_status_t st) {
    fprintf(stderr, "error: %s\n", corepdf_status_str(st));
    return st == COREPDF_ERR_INVALID ? 2 : 1;
}

static corepdf_status_t write_pdf_file(const char *path, const corepdf_buf_t *pdf, bool announce) {
    if (strcmp(path, "-") == 0) {
        if (pdf->len != 0 && fwrite(pdf->data, 1, pdf->len, stdout) != pdf->len) return COREPDF_ERR_IO;
        return COREPDF_OK;
    }
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) return COREPDF_ERR_IO;
    if (pdf->len != 0 && fwrite(pdf->data, 1, pdf->len, fp) != pdf->len) { fclose(fp); return COREPDF_ERR_IO; }
    if (fclose(fp) != 0) return COREPDF_ERR_IO;
    if (announce) printf("saved %s (%zu bytes)\n", path, pdf->len);
    return COREPDF_OK;
}

static int run_minimal(const char *out, bool a4) {
    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    corepdf_mode_t mode = COREPDF_MODE_PDF20;
    if (a4) {
        mode |= COREPDF_MODE_PDFA4 | COREPDF_MODE_PDFUA2 | COREPDF_MODE_EMBED_FONTS;
        uint64_t idx = 0;
        (void)corepdf_font_register_standard(&reg, "Helvetica", &idx); /* best effort, as in Blood */
    }
    corepdf_buf_t pdf;
    corepdf_buf_init(&pdf);
    corepdf_status_t st = corepdf_generate_minimal_pdf(&pdf, "Hello from C corepdf", mode, 24.0, &reg);
    if (st == COREPDF_OK) st = write_pdf_file(out, &pdf, true);
    corepdf_buf_free(&pdf);
    corepdf_font_registry_free(&reg);
    return st == COREPDF_OK ? 0 : fail_status(st);
}

/* Port of blood/main.blood run_table: flow a small styled table, emit
 * fonts (empty-registry placeholder path at MODE_PDF20), finish, write. */
static int run_table(const char *out) {
    corepdf_rgb_t white = corepdf_rgb_white();
    corepdf_rgb_t black = corepdf_rgb_black();
    corepdf_rgb_t dark = {0.08, 0.38, 0.55};
    static const char *const headers[3] = {"Item", "Qty", "Amount"};
    static const char *const rows_text[2][3] = {
        {"RELIANCE", "10", "2500.00"},
        {"TCS", "5", "17500.00"},
    };
    corepdf_table_layout_t tbl;
    memset(&tbl, 0, sizeof(tbl));
    tbl.rows = (corepdf_row_t *)calloc(3, sizeof(corepdf_row_t));
    if (tbl.rows == NULL) return fail_status(COREPDF_ERR_NOMEM);
    tbl.n_rows = 3;
    corepdf_status_t st = COREPDF_OK;
    for (size_t r = 0; r < 3 && st == COREPDF_OK; r++) {
        tbl.rows[r].cells = (corepdf_cell_t *)calloc(3, sizeof(corepdf_cell_t));
        if (tbl.rows[r].cells == NULL) { st = COREPDF_ERR_NOMEM; break; }
        tbl.rows[r].n_cells = 3;
        for (size_t cix = 0; cix < 3 && st == COREPDF_OK; cix++) {
            const char *text = r == 0 ? headers[cix] : rows_text[r - 1][cix];
            corepdf_rgb_t fg = r == 0 ? white : black;
            corepdf_rgb_t bg = r == 0 ? dark : white;
            st = corepdf_styled_cell(&tbl.rows[r].cells[cix], text, "Helvetica", 10.0,
                                     fg, bg, r == 0, 170.0, 0.0);
        }
    }

    corepdf_font_registry_t reg;
    corepdf_font_registry_init(&reg);
    corepdf_flow_state_t fl;
    memset(&fl, 0, sizeof(fl));
    corepdf_buf_t *pages = NULL;
    size_t n_pages = 0;
    corepdf_font_res_t *fonts = NULL;
    size_t n_fonts = 0;
    corepdf_page_spec_t *specs = NULL;
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    corepdf_buf_t pdf;
    corepdf_buf_init(&pdf);

    if (st == COREPDF_OK) st = corepdf_flow_init(&fl, 595.28, 841.89, 36.0, 559.28, 805.89, 36.0);
    if (st == COREPDF_OK) st = corepdf_flow_table(&fl, &reg, &tbl, false);
    if (st == COREPDF_OK) st = corepdf_finish_flow_pages(&fl, &reg, "", false, &pages, &n_pages);
    if (st == COREPDF_OK) st = corepdf_emit_fonts(&doc, &reg, COREPDF_MODE_PDF20, &fonts, &n_fonts);
    if (st == COREPDF_OK) {
        if (n_pages == 0) {
            specs = (corepdf_page_spec_t *)calloc(1, sizeof(corepdf_page_spec_t));
            if (specs == NULL) {
                st = COREPDF_ERR_NOMEM;
            } else {
                st = corepdf_page_spec_init(&specs[0], 595.28, 841.89);
                n_pages = 1;
            }
        } else {
            specs = (corepdf_page_spec_t *)calloc(n_pages, sizeof(corepdf_page_spec_t));
            if (specs == NULL) {
                st = COREPDF_ERR_NOMEM;
            } else {
                for (size_t i = 0; i < n_pages && st == COREPDF_OK; i++) {
                    st = corepdf_page_spec_init(&specs[i], 595.28, 841.89);
                    if (st == COREPDF_OK) {
                        specs[i].content = pages[i]; /* transfer ownership */
                        corepdf_buf_init(&pages[i]);
                        st = corepdf_font_res_clone_vec(fonts, n_fonts, &specs[i].fonts);
                        if (st == COREPDF_OK) specs[i].n_fonts = n_fonts;
                    }
                }
            }
        }
    }
    if (st == COREPDF_OK) {
        corepdf_finish_opts_t opts;
        opts.mode = COREPDF_MODE_PDF20;
        opts.title = "C table";
        opts.author = "";
        opts.lang = "en-US";
        st = corepdf_finish_pdf(&doc, &opts, specs, n_pages, "", &pdf);
    }
    if (st == COREPDF_OK) st = write_pdf_file(out, &pdf, true);

    if (specs != NULL) {
        for (size_t i = 0; i < n_pages; i++) corepdf_page_spec_free(&specs[i]);
        free(specs);
    }
    if (pages != NULL) {
        for (size_t i = 0; i < n_pages; i++) corepdf_buf_free(&pages[i]);
        free(pages);
    }
    corepdf_font_res_free_vec(fonts, n_fonts);
    corepdf_buf_free(&pdf);
    corepdf_doc_free(&doc);
    corepdf_flow_free(&fl);
    corepdf_font_registry_free(&reg);
    corepdf_table_layout_free(&tbl);
    return st == COREPDF_OK ? 0 : fail_status(st);
}

static int run_pdf(const char *tier, const char *out, bool compliant) {
    corepdf_contract_note_t note;
    memset(&note, 0, sizeof(note));
    corepdf_buf_t path;
    corepdf_buf_init(&path);
    corepdf_status_t st = corepdf_resolve_note_path(&path, corepdf_tier_file(tier));
    if (st == COREPDF_OK && path.len == SIZE_MAX) st = COREPDF_ERR_RANGE;
    if (st == COREPDF_OK) {
        char *path_str = (char *)malloc(path.len + 1);
        if (path_str == NULL) { corepdf_buf_free(&path); return fail_status(COREPDF_ERR_NOMEM); }
        if (path.len != 0) memcpy(path_str, path.data, path.len);
        path_str[path.len] = '\0';
        corepdf_contract_note_t base;
        memset(&base, 0, sizeof(base));
        st = corepdf_load_note(&base, path_str);
        free(path_str);
        if (st == COREPDF_OK) {
            st = corepdf_prepare_note(&note, &base, tier, corepdf_tier_cached_seed(tier));
            corepdf_note_free(&base);
        }
    }
    corepdf_buf_free(&path);
    if (st != COREPDF_OK) return fail_status(st);
    corepdf_render_opts_t opts;
    opts.compliant = compliant;
    opts.watermark = "";
    corepdf_buf_t pdf;
    corepdf_buf_init(&pdf);
    st = corepdf_render_note(&note, &opts, &pdf);
    if (st == COREPDF_OK) st = write_pdf_file(out, &pdf, true);
    corepdf_buf_free(&pdf);
    corepdf_note_free(&note);
    return st == COREPDF_OK ? 0 : fail_status(st);
}

static double elapsed_ms(const struct timespec *start, const struct timespec *end) {
    double sec = (double)(end->tv_sec - start->tv_sec);
    double nsec = (double)(end->tv_nsec - start->tv_nsec);
    return sec * 1000.0 + nsec / 1.0e6;
}

static int run_bench_one(const char *tier, uint64_t iters, bool cache, bool compliant) {
    uint64_t checksum = 0;
    /* Timing wraps the generation loop, exactly as Blood's main does with
     * std.perf.now_ns around bench_generation. Output format is parsed by
     * bench_pdf.py / bench_x10.py — do not change the field names. */
    struct timespec start;
    struct timespec end;
    clock_gettime(CLOCK_MONOTONIC, &start);
    corepdf_status_t st = corepdf_bench_generation(tier, iters, cache, compliant, &checksum);
    clock_gettime(CLOCK_MONOTONIC, &end);
    if (st != COREPDF_OK) return fail_status(st);
    double total_ms = elapsed_ms(&start, &end);
    double ops = total_ms > 0.0 ? (double)iters * 1000.0 / total_ms : 0.0;
    printf("bench tier=%s iters=%llu total_ms=%.3f ops_per_sec=%.2f checksum=%llu %s %s\n",
           tier, (unsigned long long)iters, total_ms, ops, (unsigned long long)checksum,
           cache ? "cache" : "nocache", compliant ? "comply" : "nocomply");
    return 0;
}

static int run_bench(const char *tier_arg, uint64_t iters, bool cache, bool compliant) {
    const char *tiers[3] = {"retail", "active", "hft"};
    if (strcmp(tier_arg, "all") != 0) return run_bench_one(tier_arg, iters, cache, compliant);
    for (int i = 0; i < 3; i++) {
        int rc = run_bench_one(tiers[i], iters, cache, compliant);
        if (rc != 0) return rc;
    }
    return 0;
}

static int run_bench_pages(uint64_t pages, uint64_t iters, bool compliant) {
    uint64_t checksum = 0;
    struct timespec start;
    struct timespec end;
    clock_gettime(CLOCK_MONOTONIC, &start);
    corepdf_status_t st = corepdf_bench_pages_generation(pages, iters, compliant, &checksum);
    clock_gettime(CLOCK_MONOTONIC, &end);
    if (st != COREPDF_OK) return fail_status(st);
    double total_ms = elapsed_ms(&start, &end);
    double ops = total_ms > 0.0 ? (double)iters * 1000.0 / total_ms : 0.0;
    printf("benchpages pages=%llu iters=%llu total_ms=%.3f ops_per_sec=%.2f checksum=%llu %s\n",
           (unsigned long long)pages, (unsigned long long)iters, total_ms, ops,
           (unsigned long long)checksum, compliant ? "comply" : "nocomply");
    return 0;
}

static int run_pdf_pages(uint64_t pages, const char *out, bool compliant) {
    corepdf_buf_t pdf;
    corepdf_buf_init(&pdf);
    corepdf_status_t st = corepdf_generate_pages_pdf(pages, compliant, &pdf);
    if (st == COREPDF_OK) st = write_pdf_file(out, &pdf, true);
    corepdf_buf_free(&pdf);
    return st == COREPDF_OK ? 0 : fail_status(st);
}

static const char *arg_or(char **argv, int argc, int idx, const char *fallback) {
    return idx < argc ? argv[idx] : fallback;
}

static bool parse_u64(const char *text, uint64_t *out) {
    if (text == NULL || *text == '\0') return false;
    char *end = NULL;
    unsigned long long v = strtoull(text, &end, 10);
    if (end == NULL || *end != '\0') return false;
    *out = (uint64_t)v;
    return true;
}

int main(int argc, char **argv) {
    if (argc <= 1) return run_minimal("corepdf_minimal.pdf", false);
    const char *cmd = argv[1];
    if (strcmp(cmd, "minimal") == 0) {
        return run_minimal(arg_or(argv, argc, 2, "corepdf_minimal.pdf"), false);
    }
    if (strcmp(cmd, "minimal-a4") == 0) {
        return run_minimal(arg_or(argv, argc, 2, "corepdf_minimal_a4.pdf"), true);
    }
    if (strcmp(cmd, "table") == 0) {
        return run_table(arg_or(argv, argc, 2, "corepdf_table.pdf"));
    }
    if (strcmp(cmd, "pdf") == 0) {
        const char *tier = arg_or(argv, argc, 2, "retail");
        const char *out = arg_or(argv, argc, 3, "-");
        bool compliant = !(argc > 4 && strcmp(argv[4], "nocomply") == 0);
        return run_pdf(tier, out, compliant);
    }
    if (strcmp(cmd, "benchpages") == 0) {
        uint64_t pages = 100;
        uint64_t iters = 5;
        if (argc > 2 && !parse_u64(argv[2], &pages)) {
            fprintf(stderr, "error: bad page count\n");
            return 2;
        }
        if (argc > 3 && !parse_u64(argv[3], &iters)) {
            fprintf(stderr, "error: bad iteration count\n");
            return 2;
        }
        bool compliant = !(argc > 4 && strcmp(argv[4], "nocomply") == 0);
        return run_bench_pages(pages, iters, compliant);
    }
    if (strcmp(cmd, "pdfpages") == 0) {
        uint64_t pages = 100;
        if (argc > 2 && !parse_u64(argv[2], &pages)) {
            fprintf(stderr, "error: bad page count\n");
            return 2;
        }
        const char *out = arg_or(argv, argc, 3, "-");
        bool compliant = !(argc > 4 && strcmp(argv[4], "nocomply") == 0);
        return run_pdf_pages(pages, out, compliant);
    }
    if (strcmp(cmd, "bench") == 0) {
        const char *tier = arg_or(argv, argc, 2, "all");
        uint64_t iters = 5;
        if (argc > 3 && !parse_u64(argv[3], &iters)) {
            fprintf(stderr, "error: bad iteration count\n");
            return 2;
        }
        bool cache = !(argc > 4 && strcmp(argv[4], "nocache") == 0);
        bool compliant = !(argc > 5 && strcmp(argv[5], "nocomply") == 0);
        return run_bench(tier, iters, cache, compliant);
    }
    fputs(corepdf_usage_text(), stderr);
    return 2;
}
