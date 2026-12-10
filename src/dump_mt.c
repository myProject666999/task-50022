/* Parallel array serialization.
 *
 * Two passes over per-thread contiguous chunks:
 *   1. validate (first non-finite index wins) and compute every chunk's exact
 *      output length,
 *   2. a prefix sum gives each chunk its starting offset; threads render
 *      straight into disjoint regions of the shared output buffer.
 * The result is one contiguous text, byte-identical to the serial output,
 * with no per-thread heap allocation beyond small stack frames.
 */
#include "fjson.h"
#include "ryu.h"

#include <pthread.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>

/* Serial render/measure entry points implemented in dump.c. */
int fjson_emit_d64(double v, char *out);
int fjson_emit_f32(float v, char *out);
int fjson_measure_d64(double v);
int fjson_measure_f32(float v);

#define MT_MIN_ELEMENTS 16384u

typedef struct {
    const double *v;
    size_t start, end;
    size_t len;
    size_t bad;
    int bad_code;
    char *base_out;
} chunk_d64;

typedef struct {
    const float *v;
    size_t start, end;
    size_t len;
    size_t bad;
    int bad_code;
    char *base_out;
} chunk_f32;

/* ---- double ----------------------------------------------------------- */

static void *pass_d64(void *arg)
{
    chunk_d64 *c = arg;
    size_t bad = (size_t)-1;
    int code = FJSON_OK;
    for (size_t i = c->start; i < c->end; i++) {
        if (isnan(c->v[i])) { bad = i; code = FJSON_E_NAN; break; }
        if (isinf(c->v[i])) { bad = i; code = FJSON_E_INFINITY; break; }
    }
    c->bad = bad;
    c->bad_code = code;
    if (code != FJSON_OK) {
        c->len = 0;
        return NULL;
    }
    size_t n = 0;
    for (size_t i = c->start; i < c->end; i++)
        n += (size_t)fjson_measure_d64(c->v[i]);
    c->len = n;
    return NULL;
}

static void *write_d64(void *arg)
{
    chunk_d64 *c = arg;
    char *p = c->base_out;
    for (size_t i = c->start; i < c->end; i++) {
        if (i != 0)
            *p++ = ',';
        p += fjson_emit_d64(c->v[i], p);
    }
    return NULL;
}

int fjson_dump_d64_mt(const double *values, size_t count,
                      char *buf, size_t buf_size, size_t *out_len,
                      size_t *bad_index, unsigned nthreads)
{
    if (nthreads <= 1 || count < MT_MIN_ELEMENTS)
        return fjson_dump_d64(values, count, buf, buf_size, out_len, bad_index);

    unsigned t = nthreads;
    if ((size_t)t > count)
        t = (unsigned)count;
    chunk_d64 *chunks = calloc(t, sizeof *chunks);
    if (!chunks)
        return fjson_dump_d64(values, count, buf, buf_size, out_len, bad_index);

    pthread_t *th = calloc(t, sizeof *th);
    if (!th) {
        free(chunks);
        return fjson_dump_d64(values, count, buf, buf_size, out_len, bad_index);
    }

    size_t step = count / t;
    for (unsigned i = 0; i < t; i++) {
        chunks[i].v = values;
        chunks[i].start = i * step;
        chunks[i].end = (i == t - 1) ? count : (i + 1) * step;
        pthread_create(&th[i], NULL, pass_d64, &chunks[i]);
    }
    for (unsigned i = 0; i < t; i++)
        pthread_join(th[i], NULL);

    size_t first_bad = (size_t)-1;
    int bad_code = FJSON_OK;
    for (unsigned i = 0; i < t; i++) {
        if (chunks[i].bad_code != FJSON_OK && chunks[i].bad < first_bad) {
            first_bad = chunks[i].bad;
            bad_code = chunks[i].bad_code;
        }
    }
    if (bad_code != FJSON_OK) {
        if (bad_index) *bad_index = first_bad;
        if (out_len) *out_len = 0;
        free(th); free(chunks);
        return bad_code;
    }

    /* Prefix sum: total = 2 brackets + digits + (count-1) commas. */
    size_t need = 2 + (count ? count - 1 : 0);
    for (unsigned i = 0; i < t; i++)
        need += chunks[i].len;
    if (out_len)
        *out_len = need;
    if (need > buf_size) {
        free(th); free(chunks);
        return FJSON_E_RANGE;
    }

    /* Assign output offsets: '[' then chunk 0 starts at 1.  A chunk's span is
     * its digit bytes plus the commas it emits -- chunk 0 emits one comma
     * fewer (its first element is the array's first, no leading comma). */
    size_t off = 1;
    for (unsigned i = 0; i < t; i++) {
        chunks[i].base_out = buf + off;
        size_t elems = chunks[i].end - chunks[i].start;
        size_t commas = elems - (chunks[i].start == 0 ? 1 : 0);
        off += chunks[i].len + commas;
    }
    buf[0] = '[';
    for (unsigned i = 0; i < t; i++)
        pthread_create(&th[i], NULL, write_d64, &chunks[i]);
    for (unsigned i = 0; i < t; i++)
        pthread_join(th[i], NULL);
    buf[need - 1] = ']';

    free(th); free(chunks);
    return FJSON_OK;
}

/* ---- float ------------------------------------------------------------ */

static void *pass_f32(void *arg)
{
    chunk_f32 *c = arg;
    size_t bad = (size_t)-1;
    int code = FJSON_OK;
    for (size_t i = c->start; i < c->end; i++) {
        if (isnan(c->v[i])) { bad = i; code = FJSON_E_NAN; break; }
        if (isinf(c->v[i])) { bad = i; code = FJSON_E_INFINITY; break; }
    }
    c->bad = bad;
    c->bad_code = code;
    if (code != FJSON_OK) {
        c->len = 0;
        return NULL;
    }
    size_t n = 0;
    for (size_t i = c->start; i < c->end; i++)
        n += (size_t)fjson_measure_f32(c->v[i]);
    c->len = n;
    return NULL;
}

static void *write_f32(void *arg)
{
    chunk_f32 *c = arg;
    char *p = c->base_out;
    for (size_t i = c->start; i < c->end; i++) {
        if (i != 0)
            *p++ = ',';
        p += fjson_emit_f32(c->v[i], p);
    }
    return NULL;
}

int fjson_dump_f32_mt(const float *values, size_t count,
                      char *buf, size_t buf_size, size_t *out_len,
                      size_t *bad_index, unsigned nthreads)
{
    if (nthreads <= 1 || count < MT_MIN_ELEMENTS)
        return fjson_dump_f32(values, count, buf, buf_size, out_len, bad_index);

    unsigned t = nthreads;
    if ((size_t)t > count)
        t = (unsigned)count;
    chunk_f32 *chunks = calloc(t, sizeof *chunks);
    if (!chunks)
        return fjson_dump_f32(values, count, buf, buf_size, out_len, bad_index);
    pthread_t *th = calloc(t, sizeof *th);
    if (!th) {
        free(chunks);
        return fjson_dump_f32(values, count, buf, buf_size, out_len, bad_index);
    }

    size_t step = count / t;
    for (unsigned i = 0; i < t; i++) {
        chunks[i].v = values;
        chunks[i].start = i * step;
        chunks[i].end = (i == t - 1) ? count : (i + 1) * step;
        pthread_create(&th[i], NULL, pass_f32, &chunks[i]);
    }
    for (unsigned i = 0; i < t; i++)
        pthread_join(th[i], NULL);

    size_t first_bad = (size_t)-1;
    int bad_code = FJSON_OK;
    for (unsigned i = 0; i < t; i++) {
        if (chunks[i].bad_code != FJSON_OK && chunks[i].bad < first_bad) {
            first_bad = chunks[i].bad;
            bad_code = chunks[i].bad_code;
        }
    }
    if (bad_code != FJSON_OK) {
        if (bad_index) *bad_index = first_bad;
        if (out_len) *out_len = 0;
        free(th); free(chunks);
        return bad_code;
    }

    size_t need = 2 + (count ? count - 1 : 0);
    for (unsigned i = 0; i < t; i++)
        need += chunks[i].len;
    if (out_len)
        *out_len = need;
    if (need > buf_size) {
        free(th); free(chunks);
        return FJSON_E_RANGE;
    }

    size_t off = 1;
    for (unsigned i = 0; i < t; i++) {
        chunks[i].base_out = buf + off;
        size_t elems = chunks[i].end - chunks[i].start;
        size_t commas = elems - (chunks[i].start == 0 ? 1 : 0);
        off += chunks[i].len + commas;
    }
    buf[0] = '[';
    for (unsigned i = 0; i < t; i++)
        pthread_create(&th[i], NULL, write_f32, &chunks[i]);
    for (unsigned i = 0; i < t; i++)
        pthread_join(th[i], NULL);
    buf[need - 1] = ']';

    free(th); free(chunks);
    return FJSON_OK;
}
