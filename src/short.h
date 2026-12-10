/* Shortest round-trip float -> decimal, a faithful C port of the Swtch
 * "Floating-Point Printing and Parsing Can Be Simple And Fast" algorithm
 * shipped in Go 1.27 (internal/strconv/uscale.go).  The 128-bit power-of-10
 * table in generated/pow10_table.h is byte-identical to Go's table.
 *
 * The arithmetic tracks an "unrounded" fixed-point number in the low 62 bits
 * plus two sticky/guard bits, mirroring the Go unrounded type, so every
 * rounding decision (half-even, ceil/floor boundaries) behaves identically.
 */
#ifndef FJSON_SHORT_H
#define FJSON_SHORT_H

#include <stdint.h>
#include <string.h>
#include "../generated/pow10_table.h"

#if defined(__GNUC__)
#define FJSON_INLINE static inline __attribute__((always_inline))
#else
#define FJSON_INLINE static inline
#endif

/* ---- log helpers (Go log10Pow2 / log2Pow10) ---- */
FJSON_INLINE int fjson_log10_pow2(int x)
{
    return (int)(((int64_t)x * 78913) >> 18);
}
FJSON_INLINE int fjson_log2_pow10(int x)
{
    return (int)(((int64_t)x * 108853) >> 15);
}
FJSON_INLINE int fjson_skewed(int e)
{
    return (int)(((int64_t)e * 631305 - 261663) >> 21);
}

typedef struct { uint64_t pm_hi, pm_lo; int s; } fjson_scaler;

FJSON_INLINE void fjson_prescale(fjson_scaler *c, int e, int p, int lp)
{
    const fjson_pow10_t *t = &fjson_pow10_tab[p - FJSON_POW10_MIN];
    c->pm_hi = t->hi;
    c->pm_lo = t->lo;
    c->s = -(e + lp + 3);
}

/* 64x64 -> 128 multiply helpers. */
FJSON_INLINE uint64_t mul64_hi(uint64_t a, uint64_t b)
{
    return (uint64_t)(((unsigned __int128)a * b) >> 64);
}
FJSON_INLINE uint64_t mul64_lo(uint64_t a, uint64_t b)
{
    return (uint64_t)((unsigned __int128)a * b);
}

/* unround(x * 2^e * 10^p); x is left-justified (high bit set).
 * Faithful port of Go's uscale.  pm_lo holds the two's-complement negative
 * low word, so the second product subtracts; any borrow propagates into hi
 * before the shifted result is assembled. */
FJSON_INLINE uint64_t fjson_uscale(uint64_t x, const fjson_scaler *c)
{
    unsigned __int128 prod_hi = (unsigned __int128)x * c->pm_hi;
    uint64_t hi = (uint64_t)(prod_hi >> 64);
    uint64_t mid = (uint64_t)prod_hi;
    int s = c->s & 63;
    if ((hi >> s << s) != hi)
        return (hi >> s) | 1u;
    /* Go: mid2, _ := bits.Mul64(x, pmLo) -- it keeps the HIGH word of the
     * second product (the low word is discarded).  pmLo is the negated low
     * word of the 128-bit power, so this high word subtracts from hi. */
    unsigned __int128 prod_lo = (unsigned __int128)x * c->pm_lo;
    uint64_t mid2 = (uint64_t)(prod_lo >> 64);
    uint64_t borrow = (mid < mid2);
    hi -= borrow;
    uint64_t diff = mid - mid2;           /* wraps identically to Go */
    uint64_t sticky = diff > 1;
    return (hi >> s) | sticky;
}

/* unrounded rounding primitives (Go unrounded methods). */
FJSON_INLINE uint64_t un_floor(uint64_t u)     { return (u + 0) >> 2; }
FJSON_INLINE uint64_t un_ceil(uint64_t u)      { return (u + 3) >> 2; }
FJSON_INLINE uint64_t un_round(uint64_t u)
{
    return (u + 1 + ((u >> 2) & 1)) >> 2;
}
FJSON_INLINE uint64_t un_nudge(uint64_t u, int d)
{
    return (uint64_t)((int64_t)u + d);
}

/* Generic shortest conversion.
 *   mant_bits: 52 (f64) / 23 (f32)
 *   min_exp  : -1085 (f64) / -189 (f32)
 * Input m is the stored significand with the implicit bit, e its unbiased
 * binary exponent such that value = m * 2^(e-mant_bits).
 * Output: decimal significand d and decimal exponent p_out with
 * value = d * 10^p_out (shortest round-trippable). */
FJSON_INLINE void fjson_short(uint64_t m, int e, int mant_bits, int min_exp,
                               uint64_t *out_d, int *out_p)
{
    uint64_t dmin, dmax, d;
    int odd;
    int z = 63 - mant_bits;
    int p;
    if (m == (1ULL << 63) && e > min_exp) {
        p = -fjson_skewed(e + z);
        dmin = m - (1ULL << (z - 2));
        dmax = m + (1ULL << (z - 1));
        odd = (int)((m >> z) & 1);
    } else if (e >= min_exp) {
        p = -fjson_log10_pow2(e + z);
        dmin = m - (1ULL << (z - 1));
        dmax = m + (1ULL << (z - 1));
        odd = (int)((m >> z) & 1);
    } else {
        z = z + (min_exp - e);
        p = -fjson_log10_pow2(e + z);
        dmin = m - (1ULL << (z - 1));
        dmax = m + (1ULL << (z - 1));
        odd = (int)((m >> z) & 1);
    }

    fjson_scaler pre;
    fjson_prescale(&pre, e, p, fjson_log2_pow10(p));

    /* Compute the three scaled values together so the table entry is loaded
     * once and the six independent multiplies can pipeline. */
    uint64_t u_min = fjson_uscale(dmin, &pre);
    uint64_t u_max = fjson_uscale(dmax, &pre);
    uint64_t u_mid = fjson_uscale(m, &pre);

    uint64_t a = un_ceil(un_nudge(u_min, +odd));
    uint64_t b = un_floor(un_nudge(u_max, -odd));
    dmin = a;
    dmax = b;

    if ((d = dmax / 10) != 0 && d * 10 >= dmin) {
        *out_d = d;
        *out_p = -(p - 1);
        return;
    }
    if ((d = dmin) < dmax)
        d = un_round(u_mid);
    *out_d = d;
    *out_p = -p;
}

#endif
