#include "doc.h"

#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>
#include <zlib.h>

static char *dup_str(const char *s) {
    if (s == NULL) s = "";
    size_t n = strlen(s) + 1;
    char *copy = (char *)malloc(n);
    if (copy == NULL) return NULL;
    memcpy(copy, s, n);
    return copy;
}

void corepdf_doc_init(corepdf_doc_t *doc, corepdf_mode_t mode) {
    if (doc == NULL) return;
    memset(doc, 0, sizeof(*doc));
    doc->mode = mode;
    doc->next_id = 1;
}

void corepdf_doc_free(corepdf_doc_t *doc) {
    if (doc == NULL) return;
    for (size_t i = 0; i < doc->n_objects; i++) {
        free(doc->objects[i].dict);
        free(doc->objects[i].stream);
    }
    free(doc->objects);
    memset(doc, 0, sizeof(*doc));
    doc->next_id = 1;
}

bool corepdf_doc_has_mode(const corepdf_doc_t *doc, corepdf_mode_t mode) {
    return doc != NULL && (doc->mode & mode) == mode && mode != 0;
}

corepdf_status_t corepdf_doc_alloc_id(corepdf_doc_t *doc, uint64_t *out_id) {
    if (doc == NULL || out_id == NULL) return COREPDF_ERR_INVALID;
    /* UINT64_MAX is never handed out: next_id = id + 1 would wrap to 0,
     * which is not a valid object id. Leave *out_id untouched. */
    if (doc->next_id == 0 || doc->next_id == UINT64_MAX) return COREPDF_ERR_RANGE;
    *out_id = doc->next_id++;
    return COREPDF_OK;
}

/* Saturating size_t addition for capacity estimates. */
static size_t sat_add(size_t a, size_t b) {
    return b > SIZE_MAX - a ? SIZE_MAX : a + b;
}

/* Decimal digits of v (least significant first) into rev (>= 20 bytes). */
static size_t fmt_u64_rev(uint64_t v, char *rev) {
    size_t n = 0;
    do {
        rev[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v != 0);
    return n;
}

/* v in decimal at dst (>= 20 bytes); returns the digit count. */
static size_t fmt_u64_dec(char *dst, uint64_t v) {
    char rev[20];
    size_t n = fmt_u64_rev(v, rev);
    for (size_t i = 0; i < n; i++) dst[i] = rev[n - 1 - i];
    return n;
}

/* v zero-padded to at least 10 digits (the xref offset field, %010zu). */
static size_t fmt_u64_pad10(char *dst, uint64_t v) {
    char rev[20];
    size_t n = fmt_u64_rev(v, rev);
    size_t pad = n < 10 ? 10 - n : 0;
    memset(dst, '0', pad);
    for (size_t i = 0; i < n; i++) dst[pad + i] = rev[n - 1 - i];
    return pad + n;
}

/* Insert keeping objects sorted by id; duplicate id is an error. */
static corepdf_status_t insert_obj(corepdf_doc_t *doc, const corepdf_obj_t *obj) {
    /* next_id becomes id + 1 below; UINT64_MAX would wrap it to 0. */
    if (obj->id == UINT64_MAX) return COREPDF_ERR_RANGE;
    /* Binary search for the insertion point (the insert itself still
     * memmoves the tail; out-of-order emitters like font.c, which inserts
     * reserved ids in descending order, previously paid a linear scan
     * from the front on top of that). */
    size_t pos = 0;
    size_t hi = doc->n_objects;
    while (pos < hi) {
        size_t mid = pos + (hi - pos) / 2;
        if (doc->objects[mid].id < obj->id) pos = mid + 1;
        else hi = mid;
    }
    if (pos < doc->n_objects && doc->objects[pos].id == obj->id) return COREPDF_ERR_INVALID;
    if (doc->n_objects == doc->cap_objects) {
        if (doc->cap_objects > SIZE_MAX / 2) return COREPDF_ERR_RANGE;
        size_t cap = doc->cap_objects != 0 ? doc->cap_objects * 2 : 16;
        if (cap > SIZE_MAX / sizeof(corepdf_obj_t)) return COREPDF_ERR_RANGE;
        corepdf_obj_t *next = (corepdf_obj_t *)realloc(doc->objects, cap * sizeof(*next));
        if (next == NULL) return COREPDF_ERR_NOMEM;
        doc->objects = next;
        doc->cap_objects = cap;
    }
    memmove(doc->objects + pos + 1, doc->objects + pos,
            (doc->n_objects - pos) * sizeof(corepdf_obj_t));
    doc->objects[pos] = *obj;
    doc->n_objects++;
    if (obj->id >= doc->next_id) doc->next_id = obj->id + 1;
    return COREPDF_OK;
}

static corepdf_status_t add_common(corepdf_doc_t *doc, uint64_t id, const char *dict_inner,
                                   const unsigned char *stream, size_t stream_len, bool is_stream,
                                   bool compress) {
    corepdf_obj_t obj;
    memset(&obj, 0, sizeof(obj));
    obj.id = id;
    obj.is_stream = is_stream;
    obj.compress = compress;
    obj.dict = dup_str(dict_inner != NULL ? dict_inner : "");
    if (obj.dict == NULL) return COREPDF_ERR_NOMEM;
    if (is_stream && stream_len != 0) {
        obj.stream = (unsigned char *)malloc(stream_len);
        if (obj.stream == NULL) { free(obj.dict); return COREPDF_ERR_NOMEM; }
        memcpy(obj.stream, stream, stream_len);
        obj.stream_len = stream_len;
    }
    corepdf_status_t st = insert_obj(doc, &obj);
    if (st != COREPDF_OK) { free(obj.dict); free(obj.stream); }
    return st;
}

corepdf_status_t corepdf_doc_add_obj(corepdf_doc_t *doc, const char *dict_inner, uint64_t *out_id) {
    if (doc == NULL || out_id == NULL) return COREPDF_ERR_INVALID;
    uint64_t id = 0;
    corepdf_status_t st = corepdf_doc_alloc_id(doc, &id);
    if (st != COREPDF_OK) return st;
    st = add_common(doc, id, dict_inner, NULL, 0, false, false);
    if (st == COREPDF_OK) *out_id = id;
    return st;
}

corepdf_status_t corepdf_doc_add_obj_at(corepdf_doc_t *doc, uint64_t id, const char *dict_inner) {
    if (doc == NULL || id == 0) return COREPDF_ERR_INVALID;
    return add_common(doc, id, dict_inner, NULL, 0, false, false);
}

corepdf_status_t corepdf_doc_add_stream_obj(corepdf_doc_t *doc, const char *dict_inner,
                                            const unsigned char *stream, size_t stream_len,
                                            bool compress, uint64_t *out_id) {
    if (doc == NULL || out_id == NULL || (stream == NULL && stream_len != 0)) return COREPDF_ERR_INVALID;
    uint64_t id = 0;
    corepdf_status_t st = corepdf_doc_alloc_id(doc, &id);
    if (st != COREPDF_OK) return st;
    st = add_common(doc, id, dict_inner, stream, stream_len, true, compress);
    if (st == COREPDF_OK) *out_id = id;
    return st;
}

corepdf_status_t corepdf_doc_add_stream_obj_at(corepdf_doc_t *doc, uint64_t id,
                                               const char *dict_inner,
                                               const unsigned char *stream, size_t stream_len,
                                               bool compress) {
    if (doc == NULL || id == 0 || (stream == NULL && stream_len != 0)) return COREPDF_ERR_INVALID;
    return add_common(doc, id, dict_inner, stream, stream_len, true, compress);
}

/* Fixed trailer /ID (Blood/Go: hex of sha256("gocorepdfengine")[:32] bytes repeated). */
static const char kFixedIdHex[] =
    "c55c5898dcdbf0678c0f2f7a7a525a62e5912e82c8aec6f1f520e05baed0ed56"
    "c55c5898dcdbf0678c0f2f7a7a525a62e5912e82c8aec6f1f520e05baed0ed56";


/* Parallel pre-compression of stream objects (phase-6 plan item: parallel
 * FlateEncode with serialized write order preserved). Each stream is
 * compressed independently with compress2 level 1, so output bytes are
 * identical to the sequential path; only the scheduling differs. Used
 * only when there are several large compressible streams (HFT docs);
 * small docs keep the sequential scratch path in build_pdf. */
typedef struct comp_job {
    const unsigned char *src;
    size_t src_len;
    unsigned char *out; /* owned by caller after success */
    size_t out_len;
    corepdf_status_t status;
} comp_job_t;

typedef struct comp_pool {
    comp_job_t *jobs;
    size_t n_jobs;
    _Atomic size_t next;
} comp_pool_t;

static void comp_run_jobs(comp_pool_t *pool) {
    for (;;) {
        size_t j = atomic_fetch_add_explicit(&pool->next, 1, memory_order_relaxed);
        if (j >= pool->n_jobs) break;
        comp_job_t *job = &pool->jobs[j];
        uLong bound = compressBound((uLong)job->src_len);
        job->out = (unsigned char *)malloc(bound != 0 ? (size_t)bound : 1);
        if (job->out == NULL) { job->status = COREPDF_ERR_NOMEM; continue; }
        uLongf clen = bound;
        int rc = compress2(job->out, &clen, job->src, (uLong)job->src_len, 1);
        if (rc != Z_OK) { job->status = COREPDF_ERR_IO; continue; }
        job->out_len = (size_t)clen;
        job->status = COREPDF_OK;
    }
}

static void *comp_thread_main(void *arg) {
    comp_run_jobs((comp_pool_t *)arg);
    return NULL;
}

static void free_comp_jobs(comp_job_t *jobs, size_t n_jobs) {
    if (jobs == NULL) return;
    for (size_t i = 0; i < n_jobs; i++) free(jobs[i].out);
    free(jobs);
}

/* Pre-compress compressible streams in parallel when worthwhile.
 * On success jobs_out/job_of_out own arrays sized n_jobs/n (job_of[i] is
 * SIZE_MAX for objects without a job); caller frees via free_comp_jobs +
 * free(job_of). On failure everything is freed and NULLs are returned. */
static corepdf_status_t precompress_parallel(const corepdf_doc_t *doc, size_t n,
                                             comp_job_t **jobs_out, size_t **job_of_out,
                                             size_t *n_jobs_out) {
    *jobs_out = NULL;
    *job_of_out = NULL;
    *n_jobs_out = 0;
    size_t n_jobs = 0;
    size_t total = 0;
    for (size_t i = 0; i < n; i++) {
        const corepdf_obj_t *obj = &doc->objects[i];
        if (obj->is_stream && obj->compress && obj->stream_len != 0) {
            n_jobs++;
            total = sat_add(total, obj->stream_len);
        }
    }
    if (n_jobs < 4 || total < 256u * 1024u) return COREPDF_OK; /* sequential path */
    /* COREPDF_DEFLATE_THREADS=1 forces the sequential path (strict
     * single-threaded benchmarking parity with Blood/V); 2..4 caps the
     * worker count. Unset/invalid means the default of 4. */
    long want_threads = 4;
    {
        const char *env = getenv("COREPDF_DEFLATE_THREADS");
        if (env != NULL && env[0] != '\0') {
            char *end = NULL;
            long v = strtol(env, &end, 10);
            if (end != env) want_threads = v;
        }
    }
    if (want_threads <= 1) return COREPDF_OK; /* sequential path */
    comp_job_t *jobs = (comp_job_t *)calloc(n_jobs, sizeof(*jobs));
    size_t *job_of = (size_t *)malloc(n * sizeof(*job_of));
    if (jobs == NULL || job_of == NULL) { free(jobs); free(job_of); return COREPDF_ERR_NOMEM; }
    for (size_t i = 0; i < n; i++) job_of[i] = SIZE_MAX;
    size_t j = 0;
    for (size_t i = 0; i < n; i++) {
        const corepdf_obj_t *obj = &doc->objects[i];
        if (obj->is_stream && obj->compress && obj->stream_len != 0) {
            jobs[j].src = obj->stream;
            jobs[j].src_len = obj->stream_len;
            jobs[j].status = COREPDF_ERR_IO;
            job_of[i] = j;
            j++;
        }
    }
    long cpus = sysconf(_SC_NPROCESSORS_ONLN);
    size_t nthreads = want_threads > 4 ? 4 : (size_t)want_threads;
    if (cpus > 1 && (uint64_t)cpus < (uint64_t)nthreads) nthreads = (size_t)cpus;
    if (nthreads > n_jobs) nthreads = n_jobs;
    comp_pool_t pool;
    pool.jobs = jobs;
    pool.n_jobs = n_jobs;
    atomic_init(&pool.next, 0);
    pthread_t threads[4];
    size_t spawned = 0;
    for (size_t k = 0; k < nthreads; k++) {
        if (pthread_create(&threads[k], NULL, comp_thread_main, &pool) != 0) break;
        spawned++;
    }
    if (spawned == 0) comp_run_jobs(&pool); /* create failed outright: finish inline */
    for (size_t k = 0; k < spawned; k++) pthread_join(threads[k], NULL);
    if (spawned != 0 && spawned < nthreads) comp_run_jobs(&pool); /* cursor may have leftovers if a create failed mid-spawn... actually workers drain the cursor fully; this call is a no-op safety net */
    corepdf_status_t st = COREPDF_OK;
    for (size_t k = 0; k < n_jobs; k++) {
        if (jobs[k].status != COREPDF_OK) { st = jobs[k].status; break; }
    }
    if (st != COREPDF_OK) {
        free_comp_jobs(jobs, n_jobs);
        free(job_of);
        return st;
    }
    *jobs_out = jobs;
    *job_of_out = job_of;
    *n_jobs_out = n_jobs;
    return COREPDF_OK;
}

corepdf_status_t corepdf_doc_build_pdf(const corepdf_doc_t *doc, corepdf_buf_t *out) {
    if (doc == NULL || out == NULL) return COREPDF_ERR_INVALID;

    /* Validate before touching *out, so these errors leave it untouched.
     * Objects built through add_* always satisfy this; the checks guard
     * hand-assembled docs against NULL derefs below. */
    size_t n = doc->n_objects;
    if (n != 0 && doc->objects == NULL) return COREPDF_ERR_INVALID;
    if (n > SIZE_MAX / sizeof(size_t)) return COREPDF_ERR_RANGE;
    uint64_t max_id = 0;
    /* Capacity estimate, accumulated in the same pass as validation:
     * 512 covers the header, xref head and trailer (the old estimate
     * counted neither, so sparse docs under-reserved by 20 bytes per
     * missing id and paid repeated doubling realloc+memcpy in xref).
     * Per object: dict bytes + a fixed allowance for the emitted
     * framing (object header, "<< >>", "/Length <n>", the filter text
     * and stream/endstream lines; 112 > the 69 fixed bytes plus two
     * 20-digit numbers a stream object can carry, 48 likewise covers a
     * non-stream's 21 fixed bytes plus a 20-digit id). Stream bytes are
     * counted as compressBound() for compressed streams -- zlib's
     * guaranteed upper bound on the level-1 output, so incompressible
     * streams cannot under-reserve -- and raw otherwise. */
    size_t est = 512;
    for (size_t i = 0; i < n; i++) {
        const corepdf_obj_t *obj = &doc->objects[i];
        if (obj->dict == NULL) return COREPDF_ERR_INVALID;
        if (obj->stream == NULL && obj->stream_len != 0)
            return COREPDF_ERR_INVALID;
        if (obj->id > max_id) max_id = obj->id;
        size_t add = strlen(obj->dict);
        add = sat_add(add, obj->is_stream ? 112 : 48);
        if (obj->is_stream && obj->stream_len != 0) {
            size_t sl = obj->stream_len;
            if (obj->compress) sl = (size_t)compressBound((uLong)sl);
            add = sat_add(add, sl);
        }
        est = sat_add(est, add);
    }
    /* The xref section holds max_id + 1 entries of 20 bytes each; refuse
     * ids whose xref could never fit (and make max_id + 1 wrap) instead
     * of looping effectively forever emitting gap entries. */
    if (max_id >= (uint64_t)(SIZE_MAX / 20u)) return COREPDF_ERR_RANGE;
    est = sat_add(est, (size_t)(max_id + 1) * 20u);

    /* Offsets indexed by position in the sorted object array. */
    size_t *offsets = NULL;
    if (n != 0) {
        offsets = (size_t *)malloc(n * sizeof(*offsets));
        if (offsets == NULL) return COREPDF_ERR_NOMEM;
    }
    /* One compression scratch buffer reused (grown-only) across all
     * compressed streams of this build, instead of a compressBound
     * malloc/free per stream. Freed once on every exit path below. */
    unsigned char *scratch = NULL;
    size_t scratch_cap = 0;
    comp_job_t *comp_jobs = NULL;
    size_t *comp_job_of = NULL;
    size_t n_comp_jobs = 0;
    /* Parallel pre-compression happens before *out is touched, so a
     * failure here leaves the caller's buffer untouched. */
    corepdf_status_t st = precompress_parallel(doc, n, &comp_jobs, &comp_job_of, &n_comp_jobs);
    if (st != COREPDF_OK) { free(offsets); return st; }

    corepdf_buf_reset(out);
    st = corepdf_buf_reserve(out, est);
    if (st == COREPDF_OK) st = corepdf_buf_push_str(out, "%PDF-2.0\n%\x80\x80\x80\x80\n");
    if (st != COREPDF_OK) goto done;

    for (size_t i = 0; i < n; i++) {
        const corepdf_obj_t *obj = &doc->objects[i];
        offsets[i] = out->len;
        /* Object header via a stack buffer: push_fmt would run
         * vsnprintf twice (measure + write) for this per-object line. */
        {
            char head[27];
            size_t hn = fmt_u64_dec(head, obj->id);
            memcpy(head + hn, " 0 obj\n", 7);
            st = corepdf_buf_push_bytes(out, head, hn + 7);
        }
        if (st != COREPDF_OK) goto done;
        if (!obj->is_stream) {
            st = corepdf_buf_push_str(out, "<< ");
            if (st == COREPDF_OK) st = corepdf_buf_push_str(out, obj->dict);
            if (st == COREPDF_OK) st = corepdf_buf_push_str(out, " >>\nendobj\n");
            if (st != COREPDF_OK) goto done;
        } else {
            const unsigned char *data = obj->stream;
            size_t data_len = obj->stream_len;
            if (obj->compress && data_len != 0 && comp_jobs != NULL &&
                comp_job_of[i] != SIZE_MAX) {
                data = comp_jobs[comp_job_of[i]].out;
                data_len = comp_jobs[comp_job_of[i]].out_len;
            } else if (obj->compress && data_len != 0) {
                uLong bound = compressBound((uLong)data_len);
                if ((size_t)bound > scratch_cap) {
                    unsigned char *next = (unsigned char *)realloc(scratch, bound != 0 ? (size_t)bound : 1);
                    if (next == NULL) { st = COREPDF_ERR_NOMEM; goto done; }
                    scratch = next;
                    scratch_cap = bound != 0 ? (size_t)bound : 1;
                }
                uLongf clen = (uLongf)scratch_cap;
                int rc = compress2(scratch, &clen, data, (uLong)data_len, 1);
                if (rc != Z_OK) { st = COREPDF_ERR_IO; goto done; }
                data = scratch;
                data_len = (size_t)clen;
            }
            st = corepdf_buf_push_str(out, "<< ");
            if (st == COREPDF_OK && obj->dict[0] != '\0') {
                st = corepdf_buf_push_bytes(out, obj->dict, strlen(obj->dict));
                if (st == COREPDF_OK) st = corepdf_buf_push_str(out, " ");
            }
            if (st == COREPDF_OK) {
                char lenbuf[28];
                memcpy(lenbuf, "/Length ", 8);
                size_t ln = fmt_u64_dec(lenbuf + 8, (uint64_t)data_len);
                st = corepdf_buf_push_bytes(out, lenbuf, 8 + ln);
            }
            if (st == COREPDF_OK && obj->compress) st = corepdf_buf_push_str(out, " /Filter /FlateDecode");
            if (st == COREPDF_OK) st = corepdf_buf_push_str(out, " >>\nstream\n");
            if (st == COREPDF_OK) st = corepdf_buf_push_bytes(out, data, data_len);
            if (st == COREPDF_OK) st = corepdf_buf_push_str(out, "\nendstream\nendobj\n");
            if (st != COREPDF_OK) goto done;
        }
    }

    {
        size_t xref_off = out->len;
        uint64_t total = max_id + 1;
        st = corepdf_buf_push_fmt(out, "xref\n0 %llu\n0000000000 65535 f \n",
                                  (unsigned long long)total);
        if (st != COREPDF_OK) goto done;
        /* Single pass over the id-sorted objects (the old per-id scan was
         * O(n * max_id)); runs of missing ids reuse one prebuilt block of
         * the 20-byte zero entry, byte-identical to the per-entry format. */
        {
            static const char kGapEntry[] = "0000000000 00000 n \n";
            char gap_block[51 * 20];
            for (size_t k = 0; k < 51; k++) memcpy(gap_block + k * 20, kGapEntry, 20);
            size_t oi = 0;
            uint64_t next_id = 1;
            while (next_id <= max_id && st == COREPDF_OK) {
                if (oi < n && doc->objects[oi].id == next_id) {
                    char entry[40];
                    size_t en = fmt_u64_pad10(entry, (uint64_t)offsets[oi]);
                    memcpy(entry + en, " 00000 n \n", 10);
                    st = corepdf_buf_push_bytes(out, entry, en + 10);
                    oi++;
                    next_id++;
                } else {
                    uint64_t gap_end = oi < n ? doc->objects[oi].id : max_id + 1;
                    uint64_t gap = gap_end - next_id;
                    while (gap > 0 && st == COREPDF_OK) {
                        size_t chunk = gap > 51 ? 51 : (size_t)gap;
                        st = corepdf_buf_push_bytes(out, gap_block, chunk * 20);
                        gap -= chunk;
                        next_id += chunk;
                    }
                }
            }
            if (st != COREPDF_OK) goto done;
        }
        st = corepdf_buf_push_fmt(out,
                                  "trailer\n<< /Size %llu /Root %llu 0 R /ID [<%s><%s>] >>\n"
                                  "startxref\n%zu\n%%%%EOF\n",
                                  (unsigned long long)total, (unsigned long long)doc->catalog_id,
                                  kFixedIdHex, kFixedIdHex, xref_off);
    }
done:
    free(scratch);
    free(offsets);
    free_comp_jobs(comp_jobs, n_comp_jobs);
    free(comp_job_of);
    return st;
}
