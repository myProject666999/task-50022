/* Serial array serialization for fjson. */
#include "fjson.h"
#include "ryu.h"
#include "ecma.h"

#include <math.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* Fast paths                                                          */
/* ------------------------------------------------------------------ */

/* Integer-valued doubles in [0, 2^53] print as plain integers.  Uses integer
 * bit inspection only (no floor, no double<->uint64 round trip). */
static inline int try_integer_fast(double v, char *out)
{
    uint64_t bits;
    memcpy(&bits, &v, sizeof bits);
    if (bits >> 63)                      /* negative */
        return 0;
    uint64_t exp_field = (bits >> 52) & 0x7ff;
    if (exp_field == 0 || exp_field >= 0x433)   /* subnormal, or > 2^52 */
        return 0;
    uint64_t frac = bits & ((UINT64_C(1) << 52) - 1);
    uint64_t mant = frac | (UINT64_C(1) << 52);
    int unbiased = (int)exp_field - 1023;         /* value exponent */
    if (unbiased < 52 && (frac & ((UINT64_C(1) << (52 - unbiased)) - 1)))
        return 0;                      /* has fractional bits */
    uint64_t u = unbiased >= 52 ? mant << (unbiased - 52) : mant >> (52 - unbiased);
    if (u > 9007199254740992ULL)       /* 2^53 */
        return 0;
    return fjson_u64_to_ascii(u, out);
}

/* Values that are exact multiples of 0.01 up to 9e15 are rendered from the
 * integer cents directly; trailing zeroes in the fraction are dropped.
 * The exponent gate rejects the overwhelming majority of arbitrary bit
 * patterns without touching the (relatively expensive) FP multiply. */
static inline int try_price_fast(double v, char *out)
{
    if (v < 0.0 || !isfinite(v))
        return 0;
    uint64_t bits;
    memcpy(&bits, &v, sizeof bits);
    uint64_t exp_field = (bits >> 52) & 0x7ff;
    if (exp_field == 0)
        return 0;
    int unbiased = (int)exp_field - 1023;
    if (unbiased < -7 || unbiased > 53)       /* outside any cents range */
        return 0;

    double scaled = v * 100.0;
    if (scaled != floor(scaled) || scaled > 9.0e17)
        return 0;
    uint64_t cents = (uint64_t)scaled;
    if ((double)cents != scaled)
        return 0;
    uint64_t whole = cents / 100;
    unsigned frac = (unsigned)(cents % 100);
    char *p = out;
    p += fjson_u64_to_ascii(whole, p);
    if (frac) {
        *p++ = '.';
        *p++ = (char)('0' + frac / 10);
        if (frac % 10)
            *p++ = (char)('0' + frac % 10);
    }
    return (int)(p - out);
}

static int emit_d64(double v, char *out)
{
    int n = try_integer_fast(v, out);
    if (n)
        return n;
    n = try_price_fast(v, out);
    if (n)
        return n;
    return ryu_d64_emit(v, out, 32);
}

static int emit_f32(float v, char *out)
{
    /* Small integer-valued floats are exact and shortest as plain ints. */
    if (v >= 0.0f && v == floorf(v) && v <= 16777216.0f) {
        uint32_t u = (uint32_t)v;
        if ((float)u == v)
            return fjson_u64_to_ascii(u, out);
    }
    return ryu_f32_emit(v, out, 24);
}

/* Shared with the parallel layer. */
int fjson_emit_d64(double v, char *out) { return emit_d64(v, out); }
int fjson_emit_f32(float v, char *out) { return emit_f32(v, out); }
int fjson_measure_d64(double v)
{
    char tmp[32];
    return emit_d64(v, tmp);
}
int fjson_measure_f32(float v)
{
    char tmp[24];
    return emit_f32(v, tmp);
}

/* ------------------------------------------------------------------ */
/* Validation                                                          */
/* ------------------------------------------------------------------ */

int fjson_is_nonfinite_d64(const double *v, size_t n, size_t *bad_index)
{
    for (size_t i = 0; i < n; i++) {
        if (isnan(v[i])) {
            if (bad_index) *bad_index = i;
            return FJSON_E_NAN;
        }
        if (isinf(v[i])) {
            if (bad_index) *bad_index = i;
            return FJSON_E_INFINITY;
        }
    }
    return FJSON_OK;
}

int fjson_is_nonfinite_f32(const float *v, size_t n, size_t *bad_index)
{
    for (size_t i = 0; i < n; i++) {
        if (isnan(v[i])) {
            if (bad_index) *bad_index = i;
            return FJSON_E_NAN;
        }
        if (isinf(v[i])) {
            if (bad_index) *bad_index = i;
            return FJSON_E_INFINITY;
        }
    }
    return FJSON_OK;
}

/* ------------------------------------------------------------------ */
/* Serial dumps                                                        */
/* ------------------------------------------------------------------ */

int fjson_dump_d64(const double *values, size_t count,
                   char *buf, size_t buf_size, size_t *out_len,
                   size_t *bad_index)
{
    int rc = fjson_is_nonfinite_d64(values, count, bad_index);
    if (rc != FJSON_OK) {
        if (out_len) *out_len = 0;
        return rc;
    }

    /* Fast single pass: when the caller supplied the conservative worst-case
     * capacity, render straight into the buffer and accumulate the exact
     * length, converting each value only once. */
    if (buf != NULL && buf_size >= FJSON_D64_BUF_CAP(count)) {
        char *p = buf;
        *p++ = '[';
        for (size_t i = 0; i < count; i++) {
            if (i)
                *p++ = ',';
            p += emit_d64(values[i], p);
        }
        *p++ = ']';
        if (out_len)
            *out_len = (size_t)(p - buf);
        return FJSON_OK;
    }

    /* Slow path for tight/absent buffers: measure, report need, then write. */
    size_t need = 2;
    char tmp[32];
    for (size_t i = 0; i < count; i++) {
        if (i)
            need++;
        need += (size_t)emit_d64(values[i], tmp);
    }
    if (out_len)
        *out_len = need;
    if (need > buf_size)
        return FJSON_E_RANGE;

    char *p = buf;
    *p++ = '[';
    for (size_t i = 0; i < count; i++) {
        if (i)
            *p++ = ',';
        p += emit_d64(values[i], p);
    }
    *p++ = ']';
    return FJSON_OK;
}

int fjson_dump_f32(const float *values, size_t count,
                   char *buf, size_t buf_size, size_t *out_len,
                   size_t *bad_index)
{
    int rc = fjson_is_nonfinite_f32(values, count, bad_index);
    if (rc != FJSON_OK) {
        if (out_len) *out_len = 0;
        return rc;
    }

    if (buf != NULL && buf_size >= FJSON_F32_BUF_CAP(count)) {
        char *p = buf;
        *p++ = '[';
        for (size_t i = 0; i < count; i++) {
            if (i)
                *p++ = ',';
            p += emit_f32(values[i], p);
        }
        *p++ = ']';
        if (out_len)
            *out_len = (size_t)(p - buf);
        return FJSON_OK;
    }

    size_t need = 2;
    char tmp[24];
    for (size_t i = 0; i < count; i++) {
        if (i)
            need++;
        need += (size_t)emit_f32(values[i], tmp);
    }
    if (out_len)
        *out_len = need;
    if (need > buf_size)
        return FJSON_E_RANGE;

    char *p = buf;
    *p++ = '[';
    for (size_t i = 0; i < count; i++) {
        if (i)
            *p++ = ',';
        p += emit_f32(values[i], p);
    }
    *p++ = ']';
    return FJSON_OK;
}

size_t fjson_d64_required_capacity(size_t count)
{
    return FJSON_D64_BUF_CAP(count);
}

size_t fjson_f32_required_capacity(size_t count)
{
    return FJSON_F32_BUF_CAP(count);
}
