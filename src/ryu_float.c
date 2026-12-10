/* Shortest round-trip decimal conversion for IEEE-754 binary32, built on the
 * verified Swtch simple-and-fast core (src/short.h). */
#include "ryu.h"
#include "ecma.h"
#include "short.h"

#include <string.h>

#define MANT_BITS_F 23
#define MIN_EXP_F   (-189)

static inline uint32_t f32_bits(float v)
{
    uint32_t u;
    memcpy(&u, &v, sizeof u);
    return u;
}

static int f32_to_decimal(float value, char *digits, int *e10)
{
    uint32_t bits = f32_bits(value);
    uint32_t exp_field = (bits >> MANT_BITS_F) & 0xffu;
    uint32_t frac = bits & ((1u << MANT_BITS_F) - 1);

    /* Faithful Go ftoa32: stored field, subnormal reads as exp=1; then the
     * -127 bias is applied uniformly.  m=mant<<s, e=exp-s, shortFloat gets
     * e-mantBits. */
    uint32_t mant;
    int exp;
    if (exp_field == 0) {
        mant = frac;
        exp = 1;
    } else {
        mant = frac | (1u << MANT_BITS_F);
        exp = (int)exp_field;
    }
    exp += -127;
    int bitlen = 32 - __builtin_clz(mant);   /* 1-based */
    int s = 64 - bitlen;
    uint64_t m = (uint64_t)mant << s;        /* top-justify to bit63 */
    int e = exp - s - MANT_BITS_F;

    uint64_t d;
    int p;
    fjson_short(m, e, MANT_BITS_F, MIN_EXP_F, &d, &p);

    while (d >= 10 && d % 10 == 0) {
        d /= 10;
        p++;
    }

    int nd = fjson_u128_to_ascii((unsigned __int128)d, digits);
    *e10 = p;
    return nd;
}

int ryu_f32_emit(float value, char *out, int max_len)
{
    (void)max_len;
    char digits[16];
    int e10;
    int neg = (f32_bits(value) >> 31) != 0;
    char *p = out;
    if (value == 0.0f) {
        *p++ = '0';
        return 1;
    }
    if (neg)
        *p++ = '-';
    float abs_v = neg ? -value : value;
    int nd = f32_to_decimal(abs_v, digits, &e10);
    p += fjson_ecma_layout_f(digits, nd, e10, p);
    return (int)(p - out);
}

int ryu_f32_len(float value)
{
    char tmp[24];
    return ryu_f32_emit(value, tmp, sizeof tmp);
}
