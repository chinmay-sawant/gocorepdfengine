#ifndef COREPDF_BENCH_H
#define COREPDF_BENCH_H

#include <stddef.h>
#include <stdint.h>
#include "buf.h"
#include "model.h"
#include "status.h"

/* Benchmark driver (Blood bench.blood). Tier names: "retail", "active",
 * "hft". Output contract for the Python harnesses: main prints one line
 * per tier "bench tier=<t> iters=<n> total_ms=<ms> ops_per_sec=<r>
 * checksum=<c> cache|nocache comply|nocomply" (same as Blood). */
const char *corepdf_tier_file(const char *tier);
uint64_t corepdf_tier_trade_count(const char *tier);
int64_t corepdf_tier_cached_seed(const char *tier);
corepdf_status_t corepdf_resolve_note_path(corepdf_buf_t *out, const char *file);
corepdf_status_t corepdf_prepare_note(corepdf_contract_note_t *dst, const corepdf_contract_note_t *base,
                                      const char *tier, int64_t seed);
uint64_t corepdf_checksum_bytes(const unsigned char *data, size_t len);
corepdf_status_t corepdf_bench_generation(const char *tier, uint64_t iterations, bool cache, bool compliant,
                                          uint64_t *out_checksum);

/* Page-count scaling benchmark: generate PDFs with exactly `pages` pages
 * (identical per-page content in every engine) and time the loop like
 * bench_generation. Set COREPDF_DEFLATE_THREADS=1 in the environment for
 * strict single-threaded comparison (default: up to 4 deflate threads). */
corepdf_status_t corepdf_bench_pages_generation(uint64_t pages, uint64_t iterations, bool compliant,
                                                uint64_t *out_checksum);
corepdf_status_t corepdf_generate_pages_pdf(uint64_t pages, bool compliant, corepdf_buf_t *out);

#endif /* COREPDF_BENCH_H */
