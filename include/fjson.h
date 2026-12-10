/*
 * fjson — batch JSON text serialization for float arrays.
 *
 * The output is a single RFC 8259 array with no whitespace between numbers,
 * e.g. [0.1,0.2,0.3].  Renderings follow ECMA-262 Number-to-string for
 * doubles and the analogous shortest-round-trip form for floats, so parsing
 * the text reproduces every input bit for bit.
 *
 * NaN and +/-infinity have no JSON representation: the call fails, reports
 * the first offending index, and no array text is produced.
 *
 * Buffer contract (snprintf-style): *out_len always receives the number of
 * bytes the full array would occupy; when the buffer is too small nothing is
 * written past buf[buf_size-1].
 */
#ifndef FJSON_H
#define FJSON_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    FJSON_OK = 0,
    FJSON_E_NAN = 1,        /* element is NaN */
    FJSON_E_INFINITY = 2,   /* element is +/-infinity */
    FJSON_E_RANGE = 3       /* buffer too small; *out_len holds the need */
};

/* Worst-case slot width including the separating comma. */
#define FJSON_D64_MAX_CHARS 26
#define FJSON_F32_MAX_CHARS 17
/* Conservative whole-array capacity the caller may preallocate. */
#define FJSON_D64_BUF_CAP(n) (2 + (size_t)(n) * FJSON_D64_MAX_CHARS)
#define FJSON_F32_BUF_CAP(n) (2 + (size_t)(n) * FJSON_F32_MAX_CHARS)

int fjson_dump_d64(const double *values, size_t count,
                   char *buf, size_t buf_size, size_t *out_len,
                   size_t *bad_index);
int fjson_dump_f32(const float *values, size_t count,
                   char *buf, size_t buf_size, size_t *out_len,
                   size_t *bad_index);

/* Parallel variants.  nthreads <= 1 (or small arrays) fall back to the serial
 * implementation.  Output is one contiguous buffer, byte-identical to the
 * serial result; each thread only touches its own stack plus the output
 * region assigned to it. */
int fjson_dump_d64_mt(const double *values, size_t count,
                      char *buf, size_t buf_size, size_t *out_len,
                      size_t *bad_index, unsigned nthreads);
int fjson_dump_f32_mt(const float *values, size_t count,
                      char *buf, size_t buf_size, size_t *out_len,
                      size_t *bad_index, unsigned nthreads);

/* Exact required capacity for a given count. */
size_t fjson_d64_required_capacity(size_t count);
size_t fjson_f32_required_capacity(size_t count);

#ifdef __cplusplus
}
#endif

#endif
