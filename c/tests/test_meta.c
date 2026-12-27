#include <assert.h>
#include <stdbool.h>
#include <string.h>

#include "buf.h"
#include "doc.h"
#include "meta.h"
#include "types.h"

static bool buf_contains(const corepdf_buf_t *buf, const char *needle) {
    size_t nlen = strlen(needle);
    if (buf->len < nlen) return false;
    if (nlen == 0) return true;
    for (size_t i = 0; i + nlen <= buf->len; i++) {
        if (memcmp(buf->data + i, needle, nlen) == 0) return true;
    }
    return false;
}

static bool buf_ends_with(const corepdf_buf_t *buf, const char *suffix) {
    size_t slen = strlen(suffix);
    if (buf->len < slen) return false;
    return memcmp(buf->data + buf->len - slen, suffix, slen) == 0;
}

static bool is_digit_at(const corepdf_buf_t *buf, size_t i) {
    return buf->data[i] >= (unsigned char)'0' && buf->data[i] <= (unsigned char)'9';
}

/* Mirrors sample_cfg in blood/meta.blood. */
static corepdf_xmp_cfg_t sample_cfg(bool pdfa, bool pdfua) {
    corepdf_xmp_cfg_t cfg;
    cfg.title = "A & B";
    cfg.author = "Jane Doe";
    cfg.subject = "Quarterly";
    cfg.keywords = "alpha, beta";
    cfg.creator = "Creator & Co";
    cfg.producer = "Producer > X";
    cfg.pdfa = pdfa;
    cfg.pdfua = pdfua;
    cfg.date = "2026-01-02T03:04:05Z";
    cfg.document_id = "11111111-2222-4333-8444-555555555555";
    cfg.instance_id = "aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee";
    return cfg;
}

static void check_common(const corepdf_buf_t *buf) {
    static const char kPrefix[] =
        "\xEF\xBB\xBF<?xpacket begin=\"\xEF\xBB\xBF\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n";
    assert(buf->len >= 3u);
    assert(buf->data[0] == 0xEF && buf->data[1] == 0xBB && buf->data[2] == 0xBF);
    assert(buf->len >= strlen(kPrefix));
    assert(memcmp(buf->data, kPrefix, strlen(kPrefix)) == 0);
    assert(buf_contains(buf, "id=\"W5M0MpCehiHzreSzNTczkc9d\""));
    assert(buf_contains(buf, "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">"));
    assert(buf_contains(buf, "<dc:format>application/pdf</dc:format>"));
    assert(buf_ends_with(buf, "<?xpacket end=\"w\"?>"));
    /* Last padding byte (just before the end marker) is a space. */
    assert(buf->data[buf->len - strlen("<?xpacket end=\"w\"?>") - 1u] == (unsigned char)' ');
    assert(buf_contains(buf, "<xmp:CreateDate>2026-01-02T03:04:05Z</xmp:CreateDate>"));
    assert(buf_contains(buf, "<xmp:ModifyDate>2026-01-02T03:04:05Z</xmp:ModifyDate>"));
    assert(buf_contains(buf, "<xmp:MetadataDate>2026-01-02T03:04:05Z</xmp:MetadataDate>"));
    assert(buf_contains(buf, "A &amp; B"));
    assert(buf_contains(buf, "Creator &amp; Co"));
    assert(buf_contains(buf, "Producer &gt; X"));
    assert(buf_contains(buf, "<xmpMM:DocumentID>uuid:11111111-2222-4333-8444-555555555555</xmpMM:DocumentID>"));
    assert(buf_contains(buf, "<xmpMM:InstanceID>uuid:aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee</xmpMM:InstanceID>"));
}

static void test_flag_combos(void) {
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);

    corepdf_xmp_cfg_t cfg = sample_cfg(true, false);
    assert(corepdf_xmp_bytes(&buf, &cfg) == COREPDF_OK);
    assert(buf.len == (size_t)3572);
    check_common(&buf);
    assert(buf_contains(&buf, "xmlns:pdfaid=\"http://www.aiim.org/pdfa/ns/id/\""));
    assert(buf_contains(&buf, "<pdfaid:part>4</pdfaid:part>"));
    assert(buf_contains(&buf, "<pdfaid:rev>2020</pdfaid:rev>"));
    assert(!buf_contains(&buf, "pdfuaid:part"));
    assert(!buf_contains(&buf, "pdfaExtension:schemas"));
    assert(!buf_contains(&buf, "xmlns:pdfuaid"));

    cfg = sample_cfg(false, true);
    assert(corepdf_xmp_bytes(&buf, &cfg) == COREPDF_OK);
    assert(buf.len == (size_t)4881);
    check_common(&buf);
    assert(buf_contains(&buf, "xmlns:pdfuaid=\"http://www.aiim.org/pdfua/ns/id/\""));
    assert(buf_contains(&buf, "xmlns:pdfaExtension=\"http://www.aiim.org/pdfa/ns/extension/\""));
    assert(buf_contains(&buf, "<pdfuaid:part>2</pdfuaid:part>"));
    assert(buf_contains(&buf, "<pdfuaid:rev>2024</pdfuaid:rev>"));
    assert(buf_contains(&buf, "<pdfaExtension:schemas>"));
    assert(buf_contains(&buf, "<pdfaExtension:name>part</pdfaExtension:name>"));
    assert(buf_contains(&buf, "<pdfaExtension:name>rev</pdfaExtension:name>"));
    assert(!buf_contains(&buf, "<pdfaid:part>"));
    assert(!buf_contains(&buf, "xmlns:pdfaid"));

    cfg = sample_cfg(true, true);
    assert(corepdf_xmp_bytes(&buf, &cfg) == COREPDF_OK);
    assert(buf.len == (size_t)5005);
    check_common(&buf);
    assert(buf_contains(&buf, "<pdfaid:part>4</pdfaid:part>"));
    assert(buf_contains(&buf, "<pdfaid:rev>2020</pdfaid:rev>"));
    assert(buf_contains(&buf, "<pdfuaid:part>2</pdfuaid:part>"));
    assert(buf_contains(&buf, "<pdfuaid:rev>2024</pdfuaid:rev>"));
    assert(buf_contains(&buf, "<pdfaExtension:schemas>"));

    cfg = sample_cfg(false, false);
    assert(corepdf_xmp_bytes(&buf, &cfg) == COREPDF_OK);
    assert(buf.len == (size_t)3448);
    check_common(&buf);
    assert(!buf_contains(&buf, "pdfaid:part"));
    assert(!buf_contains(&buf, "pdfuaid:part"));
    assert(!buf_contains(&buf, "pdfaExtension:schemas"));
    assert(!buf_contains(&buf, "xmlns:pdfaid"));
    assert(!buf_contains(&buf, "xmlns:pdfuaid"));

    corepdf_buf_free(&buf);
}

static void test_escaping(void) {
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    corepdf_xmp_cfg_t cfg = sample_cfg(false, false);
    cfg.title = "A & <B> \"q\" 'a'";
    cfg.creator = "<C>&\"'";
    cfg.date = "2026&<";
    cfg.document_id = "x&y";
    assert(corepdf_xmp_bytes(&buf, &cfg) == COREPDF_OK);
    assert(buf_contains(&buf, "A &amp; &lt;B&gt; &quot;q&quot; &apos;a&apos;"));
    assert(!buf_contains(&buf, "<B>"));
    assert(buf_contains(&buf, "&lt;C&gt;&amp;&quot;&apos;"));
    assert(buf_contains(&buf, "<xmp:CreateDate>2026&amp;&lt;</xmp:CreateDate>"));
    assert(buf_contains(&buf, "<xmpMM:DocumentID>uuid:x&amp;y</xmpMM:DocumentID>"));
    corepdf_buf_free(&buf);
}

static void test_empty_optionals_and_uuid_prefix(void) {
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    corepdf_xmp_cfg_t cfg;
    cfg.title = "";
    cfg.author = "";
    cfg.subject = "";
    cfg.keywords = "";
    cfg.creator = "gocorepdfengine";
    cfg.producer = "gocorepdfengine";
    cfg.pdfa = false;
    cfg.pdfua = false;
    cfg.date = "2026-01-02T03:04:05Z";
    cfg.document_id = "uuid:11111111-2222-4333-8444-555555555555";
    cfg.instance_id = "uuid:aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee";
    assert(corepdf_xmp_bytes(&buf, &cfg) == COREPDF_OK);
    assert(!buf_contains(&buf, "<dc:title>"));
    assert(!buf_contains(&buf, "<dc:creator>"));
    assert(!buf_contains(&buf, "<dc:description>"));
    assert(!buf_contains(&buf, "<pdf:Keywords>"));
    assert(!buf_contains(&buf, "<pdfaid:part>"));
    /* Already-prefixed ids are not double-prefixed. */
    assert(buf_contains(&buf, "<xmpMM:DocumentID>uuid:11111111-2222-4333-8444-555555555555</xmpMM:DocumentID>"));
    assert(buf_contains(&buf, "<xmpMM:InstanceID>uuid:aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee</xmpMM:InstanceID>"));
    assert(!buf_contains(&buf, "uuid:uuid:"));
    /* CreatorTool / Producer are emitted even when other fields are empty. */
    assert(buf_contains(&buf, "<xmp:CreatorTool>gocorepdfengine</xmp:CreatorTool>"));
    assert(buf_contains(&buf, "<pdf:Producer>gocorepdfengine</pdf:Producer>"));
    corepdf_buf_free(&buf);
}

static void test_null_strings(void) {
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    corepdf_xmp_cfg_t cfg;
    cfg.title = NULL;
    cfg.author = NULL;
    cfg.subject = NULL;
    cfg.keywords = NULL;
    cfg.creator = NULL;
    cfg.producer = NULL;
    cfg.pdfa = false;
    cfg.pdfua = false;
    cfg.date = NULL;
    cfg.document_id = NULL;
    cfg.instance_id = NULL;
    assert(corepdf_xmp_bytes(&buf, &cfg) == COREPDF_OK);
    assert(buf.data[0] == 0xEF && buf.data[1] == 0xBB && buf.data[2] == 0xBF);
    assert(!buf_contains(&buf, "<dc:title>"));
    assert(!buf_contains(&buf, "<dc:creator>"));
    assert(!buf_contains(&buf, "<dc:description>"));
    assert(!buf_contains(&buf, "<pdf:Keywords>"));
    assert(buf_contains(&buf, "<xmp:CreatorTool></xmp:CreatorTool>"));
    assert(buf_contains(&buf, "<pdf:Producer></pdf:Producer>"));
    assert(buf_contains(&buf, "<xmp:CreateDate></xmp:CreateDate>"));
    assert(buf_contains(&buf, "<xmpMM:DocumentID></xmpMM:DocumentID>"));
    assert(buf_contains(&buf, "<xmpMM:InstanceID></xmpMM:InstanceID>"));
    corepdf_buf_free(&buf);
}

static void test_null_args(void) {
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    corepdf_xmp_cfg_t cfg = sample_cfg(false, false);
    assert(corepdf_buf_push_str(&buf, "keep") == COREPDF_OK);
    assert(corepdf_xmp_bytes(NULL, &cfg) == COREPDF_ERR_INVALID);
    assert(corepdf_xmp_bytes(&buf, NULL) == COREPDF_ERR_INVALID);
    /* Invalid call leaves the output buffer untouched. */
    assert(buf.len == 4u && memcmp(buf.data, "keep", 4u) == 0);
    assert(corepdf_now_iso8601(NULL) == COREPDF_ERR_INVALID);
    assert(corepdf_uuid_from(NULL, 42u) == COREPDF_ERR_INVALID);

    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDF20);
    uint64_t id = 0;
    assert(corepdf_add_xmp_obj(NULL, &cfg, &id) == COREPDF_ERR_INVALID);
    assert(corepdf_add_xmp_obj(&doc, NULL, &id) == COREPDF_ERR_INVALID);
    assert(corepdf_add_xmp_obj(&doc, &cfg, NULL) == COREPDF_ERR_INVALID);
    assert(doc.n_objects == 0u);
    corepdf_doc_free(&doc);
    corepdf_buf_free(&buf);
}

static void test_uuid_from(void) {
    corepdf_buf_t a;
    corepdf_buf_t b;
    corepdf_buf_init(&a);
    corepdf_buf_init(&b);
    assert(corepdf_uuid_from(&a, 42u) == COREPDF_OK);
    assert(a.len == 36u);
    assert(memcmp(a.data, "bdd73226-2feb-4e95-a8ef-e333b266f103", 36u) == 0);
    assert(a.data[8] == (unsigned char)'-' && a.data[13] == (unsigned char)'-');
    assert(a.data[18] == (unsigned char)'-' && a.data[23] == (unsigned char)'-');
    assert(a.data[14] == (unsigned char)'4');
    assert(a.data[19] == (unsigned char)'8' || a.data[19] == (unsigned char)'9' ||
           a.data[19] == (unsigned char)'a' || a.data[19] == (unsigned char)'b');
    for (size_t i = 0; i < a.len; i++) {
        unsigned char c = a.data[i];
        bool hyphen = (i == 8u || i == 13u || i == 18u || i == 23u);
        bool hex = (c >= (unsigned char)'0' && c <= (unsigned char)'9') ||
                   (c >= (unsigned char)'a' && c <= (unsigned char)'f');
        assert(hyphen ? c == (unsigned char)'-' : hex);
    }
    /* Deterministic, seed-sensitive, and resets on reuse. */
    assert(corepdf_uuid_from(&b, 42u) == COREPDF_OK);
    assert(b.len == a.len && memcmp(a.data, b.data, a.len) == 0);
    assert(corepdf_uuid_from(&b, 43u) == COREPDF_OK);
    assert(memcmp(a.data, b.data, a.len) != 0);
    assert(corepdf_uuid_from(&b, 42u) == COREPDF_OK);
    assert(b.len == 36u && memcmp(a.data, b.data, a.len) == 0);
    corepdf_buf_free(&a);
    corepdf_buf_free(&b);
}

static void test_now_iso8601(void) {
    corepdf_buf_t buf;
    corepdf_buf_init(&buf);
    assert(corepdf_now_iso8601(&buf) == COREPDF_OK);
    assert(buf.len == 20u);
    assert(buf.data[4] == (unsigned char)'-' && buf.data[7] == (unsigned char)'-');
    assert(buf.data[10] == (unsigned char)'T');
    assert(buf.data[13] == (unsigned char)':' && buf.data[16] == (unsigned char)':');
    assert(buf.data[19] == (unsigned char)'Z');
    for (size_t i = 0; i < buf.len; i++) {
        if (i == 4u || i == 7u || i == 10u || i == 13u || i == 16u || i == 19u) continue;
        assert(is_digit_at(&buf, i));
    }
    /* Resets on reuse: still exactly one timestamp. */
    assert(corepdf_now_iso8601(&buf) == COREPDF_OK);
    assert(buf.len == 20u);
    corepdf_buf_free(&buf);
}

static void test_add_xmp_obj(void) {
    corepdf_doc_t doc;
    corepdf_doc_init(&doc, COREPDF_MODE_PDFA4);
    corepdf_xmp_cfg_t cfg = sample_cfg(true, false);
    uint64_t id = 0;
    assert(corepdf_add_xmp_obj(&doc, &cfg, &id) == COREPDF_OK);
    assert(id == 1u);
    assert(doc.n_objects == 1u);
    assert(doc.objects[0].id == 1u);
    assert(doc.objects[0].is_stream);
    assert(!doc.objects[0].compress);
    assert(strstr(doc.objects[0].dict, "/Type /Metadata") != NULL);
    assert(strstr(doc.objects[0].dict, "/Subtype /XML") != NULL);
    assert(doc.objects[0].stream_len == (size_t)3572);
    assert(doc.objects[0].stream_len > 2500u);
    assert(doc.objects[0].stream[0] == 0xEF && doc.objects[0].stream[1] == 0xBB &&
           doc.objects[0].stream[2] == 0xBF);

    /* Stored stream is exactly corepdf_xmp_bytes output. */
    corepdf_buf_t expect;
    corepdf_buf_init(&expect);
    assert(corepdf_xmp_bytes(&expect, &cfg) == COREPDF_OK);
    assert(expect.len == doc.objects[0].stream_len);
    assert(memcmp(expect.data, doc.objects[0].stream, expect.len) == 0);
    corepdf_buf_free(&expect);

    /* Assembled PDF carries the uncompressed metadata stream verbatim. */
    corepdf_buf_t pdf;
    corepdf_buf_init(&pdf);
    assert(corepdf_doc_build_pdf(&doc, &pdf) == COREPDF_OK);
    assert(buf_contains(&pdf, "/Type /Metadata"));
    assert(buf_contains(&pdf, "/Subtype /XML"));
    assert(buf_contains(&pdf, "id=\"W5M0MpCehiHzreSzNTczkc9d\""));
    assert(buf_contains(&pdf, "<?xpacket end=\"w\"?>"));
    assert(!buf_contains(&pdf, "/Filter /FlateDecode"));
    corepdf_buf_free(&pdf);
    corepdf_doc_free(&doc);
}

int main(void) {
    test_flag_combos();
    test_escaping();
    test_empty_optionals_and_uuid_prefix();
    test_null_strings();
    test_null_args();
    test_uuid_from();
    test_now_iso8601();
    test_add_xmp_obj();
    return 0;
}
