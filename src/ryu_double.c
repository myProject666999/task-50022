/* Shortest round-trip decimal conversion for IEEE-754 binary64, built on the
 * verified Swtch simple-and-fast core (src/short.h). */
#include "ryu.h"
#include "ecma.h"
#include "short.h"

#include <string.h>

#define MANT_BITS 52
#define MIN_EXP   (-1085)

static inline uint64_t d64_bits(double v)
{
    uint64_t u;
    memcpy(&u, &v, sizeof u);
    return u;
}

/* Core conversion of a finite, non-negative double.
 * Produces ASCII digits and the *total* exponent: value = digits * 10^e10. */
static int d64_to_decimal(double value, char *digits, int *e10)
{
    uint64_t bits = d64_bits(value);
    uint32_t exp_field = (uint32_t)((bits >> MANT_BITS) & 0x7ff);
    uint64_t frac = bits & ((UINT64_C(1) << MANT_BITS) - 1);

    /* Faithful Go ftoa64: subnormal stored exponent reads as 1, otherwise the
     * raw field; then the -1023 bias is applied uniformly. */
    uint64_t mant;
    int exp;
    if (exp_field == 0) {
        mant = frac;
        exp = 1;
    } else {
        mant = frac | (UINT64_C(1) << MANT_BITS);
        exp = (int)exp_field;
    }
    exp += -1023;
    int bitlen = 64 - __builtin_clzll(mant);   /* 1-based */
    int s = 64 - bitlen;
    uint64_t m = mant << s;
    int e = exp - s - MANT_BITS;               /* shortFloat's e argument */

    uint64_t d;
    int p;
    fjson_short(m, e, MANT_BITS, MIN_EXP, &d, &p);

    /* Go's setDigits strips trailing zeroes; each removed zero lowers the
     * digit count and raises the total exponent by one. */
    while (d >= 10 && d % 10 == 0) {
        d /= 10;
        p++;
    }

    int nd = fjson_u128_to_ascii((unsigned __int128)d, digits);
    *e10 = p;
    return nd;
}

int ryu_d64_emit(double value, char *out, int max_len)
{
    (void)max_len;
    char digits[24];
    int e10;
    int neg = (d64_bits(value) >> 63) != 0;
    char *p = out;
    if (value == 0.0) {
        *p++ = '0';                     /* negative zero renders as 0 */
        return 1;
    }
    if (neg)
        *p++ = '-';
    double abs_v = neg ? -value : value;
    int nd = d64_to_decimal(abs_v, digits, &e10);
    p += fjson_ecma_layout(digits, nd, e10, p);
    return (int)(p - out);
}

int ryu_d64_len(double value)
{
    char tmp[32];
    return ryu_d64_emit(value, tmp, sizeof tmp);
}
