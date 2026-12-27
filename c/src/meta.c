#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "meta.h"

#include "doc.h"
#include <inttypes.h>
#include <string.h>
#include <time.h>

/* XMP metadata packet builder (Blood meta.blood). Layout mirrors the Blood
 * original byte for byte: BOM, xpacket begin, RDF description, then 2048
 * bytes of space padding (80 spaces + '\n' repeating, truncated), then
 * xpacket end="w". The buf-out generators reset *out on success-path entry
 * (after NULL validation) so results are exact on reuse, like
 * corepdf_doc_build_pdf. NULL cfg string fields are treated as "". */

#define META_TRY(expr)                                                     \
    do {                                                                   \
        corepdf_status_t st_ = (expr);                                     \
        if (st_ != COREPDF_OK) return st_;                                 \
    } while (0)

static const char *or_empty(const char *s) {
    return s != NULL ? s : "";
}

/* Escape straight into *out (no temp strings, unlike Blood's
 * xml_escape): unescaped runs are copied in bulk, only the five
 * special chars go out one replacement at a time. */
static corepdf_status_t push_escaped(corepdf_buf_t *out, const char *s) {
    const char *run = s;
    for (const char *p = s;; p++) {
        const char *rep = NULL;
        switch (*p) {
            case '&': rep = "&amp;"; break;
            case '<': rep = "&lt;"; break;
            case '>': rep = "&gt;"; break;
            case '"': rep = "&quot;"; break;
            case '\'': rep = "&apos;"; break;
            default: break;
        }
        if (*p == '\0' || rep != NULL) {
            if (p > run) {
                META_TRY(corepdf_buf_push_bytes(out, run, (size_t)(p - run)));
            }
            if (*p == '\0') break;
            META_TRY(corepdf_buf_push_str(out, rep));
            run = p + 1;
        }
    }
    return COREPDF_OK;
}

/* Blood uuid_prefixed + xml_escape: "" stays "", an existing "uuid:"
 * prefix is kept, anything else gets "uuid:" prepended; result escaped. */
static corepdf_status_t push_escaped_uuid(corepdf_buf_t *out, const char *id) {
    const char *s = or_empty(id);
    if (s[0] == '\0') return COREPDF_OK;
    if (strncmp(s, "uuid:", 5) != 0) {
        META_TRY(corepdf_buf_push_str(out, "uuid:"));
    }
    return push_escaped(out, s);
}

corepdf_status_t corepdf_xmp_bytes(corepdf_buf_t *out, const corepdf_xmp_cfg_t *cfg) {
    if (out == NULL || cfg == NULL) return COREPDF_ERR_INVALID;
    const char *title = or_empty(cfg->title);
    const char *author = or_empty(cfg->author);
    const char *subject = or_empty(cfg->subject);
    const char *keywords = or_empty(cfg->keywords);
    const char *creator = or_empty(cfg->creator);
    const char *producer = or_empty(cfg->producer);
    const char *date = or_empty(cfg->date);

    corepdf_buf_reset(out);
    /* Template + 2048-byte pad exceeds 2.8KB even with empty fields;
     * reserve once so a fresh buffer grows once, not by doubling. */
    META_TRY(corepdf_buf_reserve(out, 4096u));
    /* Adjacent literals are one string: a single push for the whole
     * constant prefix (BOM bytes included), split only where the
     * pdfa/pdfua conditional xmlns lines go. */
    META_TRY(corepdf_buf_push_str(out,
        "\xEF\xBB\xBF<?xpacket begin=\"\xEF\xBB\xBF\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n"
        "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n"
        "  <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"
        "    <rdf:Description rdf:about=\"\"\n"
        "      xmlns:xmp=\"http://ns.adobe.com/xap/1.0/\"\n"
        "      xmlns:dc=\"http://purl.org/dc/elements/1.1/\"\n"
        "      xmlns:pdf=\"http://ns.adobe.com/pdf/1.3/\"\n"
        "      xmlns:xmpMM=\"http://ns.adobe.com/xap/1.0/mm/\""));
    if (cfg->pdfa) {
        META_TRY(corepdf_buf_push_str(out, "\n      xmlns:pdfaid=\"http://www.aiim.org/pdfa/ns/id/\""));
    }
    if (cfg->pdfua) {
        META_TRY(corepdf_buf_push_str(out,
            "\n      xmlns:pdfuaid=\"http://www.aiim.org/pdfua/ns/id/\""
            "\n      xmlns:pdfaExtension=\"http://www.aiim.org/pdfa/ns/extension/\""));
    }
    META_TRY(corepdf_buf_push_str(out, ">\n      <xmp:CreateDate>"));
    META_TRY(push_escaped(out, date));
    META_TRY(corepdf_buf_push_str(out, "</xmp:CreateDate>\n      <xmp:ModifyDate>"));
    META_TRY(push_escaped(out, date));
    META_TRY(corepdf_buf_push_str(out, "</xmp:ModifyDate>\n      <xmp:MetadataDate>"));
    META_TRY(push_escaped(out, date));
    META_TRY(corepdf_buf_push_str(out, "</xmp:MetadataDate>\n      <xmp:CreatorTool>"));
    META_TRY(push_escaped(out, creator));
    META_TRY(corepdf_buf_push_str(out,
        "</xmp:CreatorTool>\n"
        "      <dc:format>application/pdf</dc:format>\n"));
    if (title[0] != '\0') {
        META_TRY(corepdf_buf_push_str(out,
            "      <dc:title>\n"
            "        <rdf:Alt>\n"
            "          <rdf:li xml:lang=\"x-default\">"));
        META_TRY(push_escaped(out, title));
        META_TRY(corepdf_buf_push_str(out,
            "</rdf:li>\n"
            "        </rdf:Alt>\n"
            "      </dc:title>\n"));
    }
    if (author[0] != '\0') {
        META_TRY(corepdf_buf_push_str(out,
            "      <dc:creator>\n"
            "        <rdf:Seq>\n"
            "          <rdf:li>"));
        META_TRY(push_escaped(out, author));
        META_TRY(corepdf_buf_push_str(out,
            "</rdf:li>\n"
            "        </rdf:Seq>\n"
            "      </dc:creator>\n"));
    }
    if (subject[0] != '\0') {
        META_TRY(corepdf_buf_push_str(out,
            "      <dc:description>\n"
            "        <rdf:Alt>\n"
            "          <rdf:li xml:lang=\"x-default\">"));
        META_TRY(push_escaped(out, subject));
        META_TRY(corepdf_buf_push_str(out,
            "</rdf:li>\n"
            "        </rdf:Alt>\n"
            "      </dc:description>\n"));
    }
    if (keywords[0] != '\0') {
        META_TRY(corepdf_buf_push_str(out, "      <pdf:Keywords>"));
        META_TRY(push_escaped(out, keywords));
        META_TRY(corepdf_buf_push_str(out, "</pdf:Keywords>\n"));
    }
    META_TRY(corepdf_buf_push_str(out, "      <pdf:Producer>"));
    META_TRY(push_escaped(out, producer));
    META_TRY(corepdf_buf_push_str(out, "</pdf:Producer>\n      <xmpMM:DocumentID>"));
    META_TRY(push_escaped_uuid(out, cfg->document_id));
    META_TRY(corepdf_buf_push_str(out, "</xmpMM:DocumentID>\n      <xmpMM:InstanceID>"));
    META_TRY(push_escaped_uuid(out, cfg->instance_id));
    META_TRY(corepdf_buf_push_str(out, "</xmpMM:InstanceID>\n"));
    if (cfg->pdfa) {
        META_TRY(corepdf_buf_push_str(out,
            "      <pdfaid:part>4</pdfaid:part>\n"
            "      <pdfaid:rev>2020</pdfaid:rev>\n"));
    }
    if (cfg->pdfua) {
        META_TRY(corepdf_buf_push_str(out,
            "      <pdfuaid:part>2</pdfuaid:part>\n"
            "      <pdfuaid:rev>2024</pdfuaid:rev>\n"
            "      <pdfaExtension:schemas>\n"
            "        <rdf:Bag>\n"
            "          <rdf:li rdf:parseType=\"Resource\">\n"
            "            <pdfaExtension:namespaceURI>http://www.aiim.org/pdfua/ns/id/</pdfaExtension:namespaceURI>\n"
            "            <pdfaExtension:prefix>pdfuaid</pdfaExtension:prefix>\n"
            "            <pdfaExtension:property>\n"
            "              <rdf:Seq>\n"
            "                <rdf:li rdf:parseType=\"Resource\">\n"
            "                  <pdfaExtension:name>part</pdfaExtension:name>\n"
            "                  <pdfaExtension:valueType>Integer</pdfaExtension:valueType>\n"
            "                  <pdfaExtension:category>internal</pdfaExtension:category>\n"
            "                  <pdfaExtension:description>Part of PDF UA standard</pdfaExtension:description>\n"
            "                </rdf:li>\n"
            "                <rdf:li rdf:parseType=\"Resource\">\n"
            "                  <pdfaExtension:name>rev</pdfaExtension:name>\n"
            "                  <pdfaExtension:valueType>Integer</pdfaExtension:valueType>\n"
            "                  <pdfaExtension:category>internal</pdfaExtension:category>\n"
            "                  <pdfaExtension:description>Revision of PDF UA standard</pdfaExtension:description>\n"
            "                </rdf:li>\n"
            "              </rdf:Seq>\n"
            "            </pdfaExtension:property>\n"
            "          </rdf:li>\n"
            "        </rdf:Bag>\n"
            "      </pdfaExtension:schemas>\n"));
    }
    META_TRY(corepdf_buf_push_str(out,
        "    </rdf:Description>\n"
        "  </rdf:RDF>\n"
        "</x:xmpmeta>\n"));

    /* 2048 bytes of padding: 80 spaces + '\n' repeating, truncated.
     * Push the 81-byte line in bulk (25 lines + 23 spaces) instead of
     * 2048 single-byte pushes; bytes are identical. */
    {
        unsigned char pad_line[81];
        memset(pad_line, ' ', sizeof(pad_line));
        pad_line[80] = (unsigned char)'\n';
        size_t pad_remaining = 2048u;
        while (pad_remaining >= sizeof(pad_line)) {
            META_TRY(corepdf_buf_push_bytes(out, pad_line, sizeof(pad_line)));
            pad_remaining -= sizeof(pad_line);
        }
        if (pad_remaining != 0) {
            META_TRY(corepdf_buf_push_bytes(out, pad_line, pad_remaining));
        }
    }
    META_TRY(corepdf_buf_push_str(out, "<?xpacket end=\"w\"?>"));
    return COREPDF_OK;
}

corepdf_status_t corepdf_add_xmp_obj(corepdf_doc_t *doc, const corepdf_xmp_cfg_t *cfg,
                                     uint64_t *out_id) {
    if (doc == NULL || cfg == NULL || out_id == NULL) return COREPDF_ERR_INVALID;
    corepdf_buf_t bytes;
    corepdf_buf_init(&bytes);
    corepdf_status_t st = corepdf_xmp_bytes(&bytes, cfg);
    if (st != COREPDF_OK) {
        corepdf_buf_free(&bytes);
        return st;
    }
    /* Blood add_xmp_obj: stream obj, uncompressed. */
    st = corepdf_doc_add_stream_obj(doc, "/Type /Metadata /Subtype /XML",
                                    bytes.data, bytes.len, false, out_id);
    corepdf_buf_free(&bytes);
    return st;
}

corepdf_status_t corepdf_now_iso8601(corepdf_buf_t *out) {
    if (out == NULL) return COREPDF_ERR_INVALID;
    time_t now = time(NULL);
    if (now == (time_t)-1) return COREPDF_ERR_IO;
    struct tm tmv;
    if (gmtime_r(&now, &tmv) == NULL) return COREPDF_ERR_IO;
    corepdf_buf_reset(out);
    return corepdf_buf_push_fmt(out, "%04d-%02d-%02dT%02d:%02d:%02dZ",
                                tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                                tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
}

static uint64_t splitmix_next(uint64_t *state) {
    *state += UINT64_C(0x9E3779B97F4A7C15);
    uint64_t z = *state;
    z = (z ^ (z >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94D049BB133111EB);
    return z ^ (z >> 31);
}

corepdf_status_t corepdf_uuid_from(corepdf_buf_t *out, uint64_t seed) {
    if (out == NULL) return COREPDF_ERR_INVALID;
    uint64_t state = seed;
    uint64_t a0 = splitmix_next(&state);
    uint64_t b0 = splitmix_next(&state);
    uint64_t a = (a0 & ~UINT64_C(0x000000000000F000)) | UINT64_C(0x0000000000004000);
    uint64_t b = (b0 & ~UINT64_C(0xC000000000000000)) | UINT64_C(0x8000000000000000);
    corepdf_buf_reset(out);
    return corepdf_buf_push_fmt(out, "%08" PRIx64 "-%04" PRIx64 "-%04" PRIx64
                                     "-%04" PRIx64 "-%012" PRIx64,
                                a >> 32, (a >> 16) & UINT64_C(0xFFFF),
                                a & UINT64_C(0xFFFF), b >> 48,
                                b & UINT64_C(0xFFFFFFFFFFFF));
}
