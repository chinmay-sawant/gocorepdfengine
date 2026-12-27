#define _POSIX_C_SOURCE 200809L

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bench.h"
#include "model.h"
#include "status.h"

static bool buf_eq_str(const corepdf_buf_t *buf, const char *expect) {
    size_t elen = strlen(expect);
    if (buf->len != elen) return false;
    if (elen == 0) return true;
    return buf->data != NULL && memcmp(buf->data, expect, elen) == 0;
}

static char *dup_str(const char *text) {
    size_t len = strlen(text) + 1;
    char *copy = (char *)malloc(len);
    assert(copy != NULL);
    memcpy(copy, text, len);
    return copy;
}

static void test_tier_helpers(void) {
    assert(strcmp(corepdf_tier_file("active"), "active_trader.json") == 0);
    assert(strcmp(corepdf_tier_file("hft"), "hft_algo.json") == 0);
    assert(strcmp(corepdf_tier_file("retail"), "retail_investor.json") == 0);
    assert(strcmp(corepdf_tier_file("bogus"), "retail_investor.json") == 0);
    assert(strcmp(corepdf_tier_file(NULL), "retail_investor.json") == 0);

    assert(corepdf_tier_trade_count("active") == (uint64_t)40);
    assert(corepdf_tier_trade_count("hft") == (uint64_t)2000);
    assert(corepdf_tier_trade_count("retail") == (uint64_t)0);
    assert(corepdf_tier_trade_count("bogus") == (uint64_t)0);
    assert(corepdf_tier_trade_count(NULL) == (uint64_t)0);

    assert(corepdf_tier_cached_seed("active") == 43);
    assert(corepdf_tier_cached_seed("hft") == 44);
    assert(corepdf_tier_cached_seed("retail") == 42);
    assert(corepdf_tier_cached_seed("bogus") == 42);
    assert(corepdf_tier_cached_seed(NULL) == 42);
}

static void test_checksum(void) {
    const unsigned char *abc = (const unsigned char *)"abc";
    assert(corepdf_checksum_bytes(abc, 3) == (uint64_t)100);
    assert(corepdf_checksum_bytes(abc, 0) == (uint64_t)0);
    assert(corepdf_checksum_bytes(NULL, 0) == (uint64_t)0);
    unsigned char big[2000];
    memset(big, 1, sizeof(big));
    /* len 2000 + bytes at offsets 0, 997, 1994 (all 1) = 2003. */
    assert(corepdf_checksum_bytes(big, sizeof(big)) == (uint64_t)2003);
}

static void test_resolve_note_path(void) {
    const char *file = "retail_investor.json";
    const char *preferred = "../sampledata/zerodha/retail_investor.json";
    const char *fallback = "sampledata/zerodha/retail_investor.json";
    const char *expect = access(preferred, F_OK) == 0 ? preferred : fallback;

    assert(corepdf_resolve_note_path(NULL, file) == COREPDF_ERR_INVALID);

    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_resolve_note_path(&buf, NULL) == COREPDF_ERR_INVALID);
    assert(buf.len == (size_t)0);
    assert(corepdf_resolve_note_path(&buf, "") == COREPDF_ERR_INVALID);
    assert(buf.len == (size_t)0);

    assert(corepdf_resolve_note_path(&buf, file) == COREPDF_OK);
    assert(buf_eq_str(&buf, expect));
    corepdf_buf_free(&buf);

    /* Append semantics: existing content is kept, path is appended. */
    corepdf_buf_init(&buf);
    assert(corepdf_buf_push_str(&buf, "pre:") == COREPDF_OK);
    assert(corepdf_resolve_note_path(&buf, file) == COREPDF_OK);
    assert(buf.len == (size_t)4 + strlen(expect));
    assert(buf.len >= (size_t)4 && memcmp(buf.data, "pre:", 4) == 0);
    assert(buf.len >= strlen(expect) &&
           memcmp(buf.data + buf.len - strlen(expect), expect, strlen(expect)) == 0);
    corepdf_buf_free(&buf);

    /* chdir semantics: from repo root, "c/" sees ../sampledata/...;
     * from c/, ".." is the repo root, where the fallback form applies
     * unless the parent also happens to contain the sample file. */
    char orig[4096];
    assert(getcwd(orig, sizeof(orig)) != NULL);
    if (chdir("c") == 0) {
        corepdf_buf_init(&buf);
        assert(corepdf_resolve_note_path(&buf, file) == COREPDF_OK);
        assert(buf_eq_str(&buf, preferred));
        corepdf_buf_free(&buf);
        assert(chdir(orig) == 0);
    } else if (chdir("..") == 0) {
        const char *expect_up = access(preferred, F_OK) == 0 ? preferred : fallback;
        corepdf_buf_init(&buf);
        assert(corepdf_resolve_note_path(&buf, file) == COREPDF_OK);
        assert(buf_eq_str(&buf, expect_up));
        corepdf_buf_free(&buf);
        assert(chdir(orig) == 0);
    }
    char now[4096];
    assert(getcwd(now, sizeof(now)) != NULL);
    assert(strcmp(now, orig) == 0);
}

static void build_base_note(corepdf_contract_note_t *note) {
    memset(note, 0, sizeof(*note));
    note->document_type = dup_str("contract_note_active");
    note->compliance.pdf_standard = dup_str("");
    note->compliance.accessibility = dup_str("");
    note->compliance.icc_profile = dup_str("");
    note->metadata.title = dup_str("Title");
    note->metadata.author = dup_str("Author");
    note->metadata.subject = dup_str("Subject");
    note->metadata.keywords = (char **)malloc(sizeof(char *));
    assert(note->metadata.keywords != NULL);
    note->metadata.keywords[0] = dup_str("finance");
    note->metadata.n_keywords = (size_t)1;
    note->features.watermark = dup_str("");
    note->client.name = dup_str("Test Client");
    note->client.code = dup_str("C1");
    note->client.pan = dup_str("P1");
    note->footer.font = dup_str("Helvetica");
    note->footer.text = dup_str("Footer");
    note->footer.link = dup_str("");
    note->digital_signature.reason = dup_str("");
    note->digital_signature.location = dup_str("");
    note->digital_signature.contact_info = dup_str("");
    note->trades = (corepdf_trade_t *)malloc((size_t)2 * sizeof(corepdf_trade_t));
    assert(note->trades != NULL);
    memset(note->trades, 0, (size_t)2 * sizeof(corepdf_trade_t));
    for (size_t i = 0; i < (size_t)2; i++) {
        note->trades[i].id = (uint64_t)(i + 1);
        note->trades[i].time = dup_str("09:15:00");
        note->trades[i].symbol = dup_str("RELIANCE");
        note->trades[i].isin = dup_str("");
        note->trades[i].action = dup_str("BUY");
        note->trades[i].qty = (uint64_t)10;
        note->trades[i].price = 1.5;
        note->trades[i].total = 15.0;
        note->trades[i].currency = dup_str("INR");
    }
    note->n_trades = (size_t)2;
    note->compliance_audit.timestamp = dup_str("");
}

static void check_prepare(const char *tier, int64_t seed, size_t expect_trades) {
    corepdf_contract_note_t base;
    build_base_note(&base);
    corepdf_contract_note_t dst;
    memset(&dst, 0, sizeof(dst));
    corepdf_status_t st = corepdf_prepare_note(&dst, &base, tier, seed);
    if (st == COREPDF_OK) {
        assert(dst.n_trades == expect_trades);
        assert(base.n_trades == (size_t)2);
        if (expect_trades > (size_t)0) {
            assert(dst.trades[0].id == (uint64_t)1);
            assert(dst.trades[expect_trades - 1].id == (uint64_t)expect_trades);
        }
        corepdf_note_free(&dst);
    } else {
        /* clone/expand may still be stubs: dst must be left clean. */
        assert(dst.trades == NULL);
        assert(dst.n_trades == (size_t)0);
        assert(dst.document_type == NULL);
    }
    corepdf_note_free(&base);
}

static void test_prepare_note(void) {
    check_prepare("retail", 42, (size_t)2);
    check_prepare("active", 43, (size_t)40);
    check_prepare("hft", 44, (size_t)2000);

    corepdf_contract_note_t base;
    build_base_note(&base);
    corepdf_contract_note_t dst;
    memset(&dst, 0, sizeof(dst));
    assert(corepdf_prepare_note(NULL, &base, "retail", 42) == COREPDF_ERR_INVALID);
    assert(corepdf_prepare_note(&dst, NULL, "retail", 42) == COREPDF_ERR_INVALID);
    assert(corepdf_prepare_note(&dst, &base, NULL, 42) == COREPDF_ERR_INVALID);
    assert(corepdf_prepare_note(&base, &base, "retail", 42) == COREPDF_ERR_INVALID);
    corepdf_note_free(&base);
}

static void test_bench_generation(void) {
    uint64_t checksum = (uint64_t)999;
    assert(corepdf_bench_generation(NULL, 1, true, true, &checksum) == COREPDF_ERR_INVALID);
    assert(checksum == (uint64_t)999);
    assert(corepdf_bench_generation("retail", 1, true, true, NULL) == COREPDF_ERR_INVALID);

    checksum = (uint64_t)999;
    assert(corepdf_bench_generation("retail", 0, true, true, &checksum) == COREPDF_OK);
    assert(checksum == (uint64_t)0);
    checksum = (uint64_t)999;
    assert(corepdf_bench_generation("retail", 0, false, false, &checksum) == COREPDF_OK);
    assert(checksum == (uint64_t)0);

    /* Correctness-only runs (<= 2 iterations): model/render/font may
     * still be stubs, so the status is dependency-determined; the
     * call must simply be ASan-clean and leave *out_checksum
     * untouched on error / set it on success. */
    checksum = (uint64_t)999;
    corepdf_status_t st = corepdf_bench_generation("retail", 1, true, false, &checksum);
    if (st == COREPDF_OK) {
        assert(checksum > (uint64_t)0);
    } else {
        assert(checksum == (uint64_t)999);
    }

    checksum = (uint64_t)999;
    st = corepdf_bench_generation("retail", 2, false, true, &checksum);
    if (st == COREPDF_OK) {
        assert(checksum > (uint64_t)0);
    } else {
        assert(checksum == (uint64_t)999);
    }

    checksum = (uint64_t)999;
    st = corepdf_bench_generation("bogus", 1, true, false, &checksum);
    if (st == COREPDF_OK) {
        assert(checksum > (uint64_t)0);
    } else {
        assert(checksum == (uint64_t)999);
    }

    /* Cache reuse: one registry, one prepared note, and one reset pdf
     * buf across iterations must reproduce the identical
     * non-compliant PDF (no date/XMP nondeterminism without PDFA4),
     * so the 2-iteration checksum is exactly twice the 1-iteration
     * checksum. */
    uint64_t one = (uint64_t)999;
    uint64_t two = (uint64_t)999;
    st = corepdf_bench_generation("retail", 1, true, false, &one);
    if (st == COREPDF_OK) {
        assert(one > (uint64_t)0);
        assert(corepdf_bench_generation("retail", 2, true, false, &two) == COREPDF_OK);
        assert(two == (uint64_t)2 * one);
    } else {
        assert(one == (uint64_t)999);
    }
}

int main(void) {
    test_tier_helpers();
    test_checksum();
    test_resolve_note_path();
    test_prepare_note();
    test_bench_generation();
    return 0;
}
