/* ECMA-262 Number-to-string layout, shared by the double and float cores.
 *
 * Input: a finite, non-negative decimal significand expressed as digits[0..nd)
 * (no leading zero, most significant first) and exponent e10, meaning
 *
 *     value = digits * 10^e10            (e10 may be negative)
 *
 * Output follows ES 7.1.12.1 n <-> Number conversion exactly:
 *   - plain decimal when -5 <= e10 <= 21, scientific notation otherwise
 *   - scientific exponent carries an explicit sign and no leading zeroes
 *     ("1e+21", "1e-7")
 * The sign is handled by the caller (negative zero renders as plain "0").
 */
#ifndef FJSON_ECMA_H
#define FJSON_ECMA_H

#include <stdint.h>
#include <string.h>

#if defined(__GNUC__)
#define FJSON_INLINE static inline __attribute__((always_inline))
#else
#define FJSON_INLINE static inline
#endif

static const char fjson_digits[201] =
    "0001020304050607080910111213141516171819"
    "2021222324252627282930313233343536373839"
    "4041424344454647484950515253545556575859"
    "6061626364656667686970717273747576777879"
    "8081828384858687888990919293949596979899";

/* Write an unsigned 64-bit integer, return bytes written. */
FJSON_INLINE int fjson_u64_to_ascii(uint64_t x, char *out)
{
    char tmp[20];
    int n = 0;
    while (x >= 100) {
        unsigned c = (unsigned)(x % 100);
        x /= 100;
        tmp[n++] = fjson_digits[2 * c + 1];
        tmp[n++] = fjson_digits[2 * c];
    }
    if (x >= 10) {
        unsigned c = (unsigned)x;
        tmp[n++] = fjson_digits[2 * c + 1];
        tmp[n++] = fjson_digits[2 * c];
    } else {
        tmp[n++] = (char)('0' + (unsigned)x);
    }
    for (int i = 0; i < n; i++)
        out[i] = tmp[n - 1 - i];
    return n;
}

/* Number of bytes fjson_u64_to_ascii would write. */
FJSON_INLINE int fjson_u64_digits(uint64_t x)
{
    int n = 1;
    while (x >= 10) { x /= 10; n++; }
    return n;
}

/* Append "e+ddd" or "e-ddd" (no leading zeroes in the exponent).  Returns the
 * number of bytes written; avoids sprintf on the hot path. */
FJSON_INLINE int fjson_append_exp(int sci, char *out)
{
    char *p = out;
    *p++ = 'e';
    int neg = sci < 0;
    *p++ = neg ? '-' : '+';
    uint32_t mag = neg ? (uint32_t)(-(int64_t)sci) : (uint32_t)sci;
    p += fjson_u64_to_ascii(mag, p);
    return (int)(p - out);
}
/* Write an unsigned integer significand (always <= 2^64) into out, most
 * significant digit first.  Writes backwards into a fixed buffer then copies
 * out; the pair-of-digits table removes half the divisions.  Returns the
 * number of digits. */
FJSON_INLINE int fjson_u128_to_ascii(unsigned __int128 x128, char *out)
{
    uint64_t x = (uint64_t)x128;
    char tmp[20];
    int n = 0;
    while (x >= 100) {
        unsigned c = (unsigned)(x % 100);
        x /= 100;
        tmp[n++] = fjson_digits[2 * c + 1];
        tmp[n++] = fjson_digits[2 * c];
    }
    if (x >= 10) {
        unsigned c = (unsigned)x;
        tmp[n++] = fjson_digits[2 * c + 1];
        tmp[n++] = fjson_digits[2 * c];
    } else {
        tmp[n++] = (char)('0' + (unsigned)x);
    }
    for (int i = 0; i < n; i++)
        out[i] = tmp[n - 1 - i];
    return n;
}

/* Core layout, parameterized by the largest scientific exponent rendered as a
 * plain decimal (the negative bound is always -6, per the task's layout).
 * Convention from the core: e10 is the *total* exponent (value = digits*10^e10)
 * and sci = e10+nd-1 is the scientific (leading-digit) exponent. */
FJSON_INLINE int fjson_layout_core(const char *digits, int nd, int e10,
                                    int plain_max, char *out)
{
    char *p = out;
    int sci = e10 + nd - 1;
    if (sci >= 0) {
        if (sci <= plain_max) {
            int e = sci;
            if (e < nd) {
                int split = e + 1;    /* digits before the dot */
                memcpy(p, digits, (size_t)split);
                p += split;
                if (split < nd) {
                    *p++ = '.';
                    memcpy(p, digits + split, (size_t)(nd - split));
                    p += nd - split;
                }
            } else {
                memcpy(p, digits, (size_t)nd);
                p += nd;
                for (int i = 0; i < e - nd + 1; i++)
                    *p++ = '0';
            }
        } else {
            *p++ = digits[0];
            if (nd > 1) {
                *p++ = '.';
                memcpy(p, digits + 1, (size_t)(nd - 1));
                p += nd - 1;
            }
            p += fjson_append_exp(sci, p);
        }
    } else {
        if (sci >= -6) {
            *p++ = '0';
            *p++ = '.';
            for (int i = 0; i < -1 - sci; i++)
                *p++ = '0';
            memcpy(p, digits, (size_t)nd);
            p += nd;
        } else {
            *p++ = digits[0];
            if (nd > 1) {
                *p++ = '.';
                memcpy(p, digits + 1, (size_t)(nd - 1));
                p += nd - 1;
            }
            p += fjson_append_exp(sci, p);
        }
    }
    return (int)(p - out);
}

/* binary64: task-mandated plain range [-6, 20]. */
FJSON_INLINE int fjson_ecma_layout(const char *digits, int nd, int e10, char *out)
{
    return fjson_layout_core(digits, nd, e10, 20, out);
}

/* binary32: same style; the plain upper bound is 14 so the longest rendering
 * (sign + 9 significand digits + dot + exponent) stays within the 16-character
 * slot (17 with the separating comma). */
FJSON_INLINE int fjson_ecma_layout_f(const char *digits, int nd, int e10, char *out)
{
    return fjson_layout_core(digits, nd, e10, 14, out);
}

/* Length-only counterpart of fjson_layout_core. */
FJSON_INLINE int fjson_layout_len(int nd, int e10, int plain_max)
{
    int sci = e10 + nd - 1;
    if (sci >= 0) {
        if (sci <= plain_max) {
            if (sci < nd)
                return nd + (sci + 1 < nd ? 1 : 0);
            return sci + 2;                    /* nd digits + (sci-nd+1) zeroes */
        }
        int exp_digits = fjson_u64_digits((uint64_t)sci);
        return (nd > 1 ? nd + 1 : 1) + 2 + exp_digits;
    }
    if (sci >= -6)
        return 2 + (-1 - sci) + nd;
    int ae = -sci;
    int exp_digits = fjson_u64_digits((uint64_t)ae);
    return (nd > 1 ? nd + 1 : 1) + 1 + exp_digits;
}

FJSON_INLINE int fjson_ecma_len(int nd, int e10)
{
    return fjson_layout_len(nd, e10, 20);
}
FJSON_INLINE int fjson_ecma_len_f(int nd, int e10)
{
    return fjson_layout_len(nd, e10, 14);
}

#endif
