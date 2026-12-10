/* Edge cases named in the specification plus the structural boundaries that
 * must round-trip bit-for-bit. */
#include "fjson.h"
#include "ryu.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>

static int failures;

static void check_str(double v, const char *want)
{
    char buf[64];
    int n = ryu_d64_emit(v, buf, sizeof buf);
    buf[n] = 0;
    if (strcmp(buf, want) != 0) {
        printf("FAIL d64 %.20g -> '%s', want '%s'\n", v, buf, want);
        failures++;
    }
}

static void check_str_f(float v, const char *want)
{
    char buf[64];
    int n = ryu_f32_emit(v, buf, sizeof buf);
    buf[n] = 0;
    if (strcmp(buf, want) != 0) {
        printf("FAIL f32 %.9g -> '%s', want '%s'\n", (double)v, buf, want);
        failures++;
    }
}

static double bits_to_d(uint64_t b)
{
    double d;
    memcpy(&d, &b, 8);
    return d;
}
static float bits_to_f(uint32_t b)
{
    float f;
    memcpy(&f, &b, 4);
    return f;
}

static void roundtrip_d(double v)
{
    char buf[64];
    int n = ryu_d64_emit(v, buf, sizeof buf);
    buf[n] = 0;
    double back = strtod(buf, NULL);
    uint64_t a, c;
    memcpy(&a, &v, 8);
    memcpy(&c, &back, 8);
    if (a != c) {
        printf("FAIL roundtrip d64 bits=%016llx text='%s' back=%016llx\n",
               (unsigned long long)a, buf, (unsigned long long)c);
        failures++;
    }
}

static void roundtrip_f(float v)
{
    char buf[64];
    int n = ryu_f32_emit(v, buf, sizeof buf);
    buf[n] = 0;
    float back = strtof(buf, NULL);
    uint32_t a, c;
    memcpy(&a, &v, 4);
    memcpy(&c, &back, 4);
    if (a != c) {
        printf("FAIL roundtrip f32 bits=%08x text='%s' back=%08x\n",
               a, buf, c);
        failures++;
    }
}

int main(void)
{
    /* Exact strings from the task statement. */
    check_str(0.1 + 0.7, "0.7999999999999999");
    check_str(bits_to_d(UINT64_C(0x0000000000000001)), "5e-324");
    check_str(1e21, "1e+21");
    check_str(1e-7, "1e-7");
    check_str(0.000001, "0.000001");
    check_str(123456789012345680000.0, "123456789012345680000");
    check_str(-0.0, "0");
    check_str(0.0, "0");
    check_str(1.0, "1");
    check_str(-1.0, "-1");
    check_str(0.1, "0.1");
    check_str(1.5, "1.5");

    /* Boundary of scientific/decimal layout (e10 == -5 and -6). */
    check_str(1e-5, "0.00001");
    check_str(1e-6, "0.000001");  /* sci=-6 stays plain decimal per task spec */
    check_str(1e20, "100000000000000000000");
    check_str(1000000000000000000000.0, "1e+21");
    check_str(1e22, "1e+22");
    check_str(100.0, "100");
    check_str(0.01, "0.01");

    /* Double extrema and subnormals. */
    roundtrip_d(bits_to_d(UINT64_C(0x7fefffffffffffff)));  /* DBL_MAX */
    roundtrip_d(bits_to_d(UINT64_C(0x0000000000000001)));  /* min subnormal */
    roundtrip_d(bits_to_d(UINT64_C(0x000fffffffffffff)));  /* max subnormal */
    roundtrip_d(bits_to_d(UINT64_C(0x0010000000000000)));  /* min normal */
    roundtrip_d(bits_to_d(UINT64_C(0x7fefffffffffffff)));  /* DBL_MAX again */
    roundtrip_d(-bits_to_d(UINT64_C(0x7fefffffffffffff))); /* -DBL_MAX */
    roundtrip_d(bits_to_d(UINT64_C(0x8000000000000001)));  /* -min subnormal */

    /* Powers of two and both neighbors, across the whole exponent range. */
    for (int e = -1074; e <= 1023; e++) {
        double p = ldexp(1.0, e);
        roundtrip_d(p);
        uint64_t b;
        memcpy(&b, &p, 8);
        if (b > 1) roundtrip_d(bits_to_d(b - 1));
        roundtrip_d(bits_to_d(b + 1));
        if (e <= 1022)
            roundtrip_d(bits_to_d(b + 2));
    }

    /* Float extrema and subnormals. */
    roundtrip_f(bits_to_f(0x7f7fffffu));   /* FLT_MAX */
    roundtrip_f(bits_to_f(0x00000001u));   /* min subnormal */
    roundtrip_f(bits_to_f(0x007fffffu));   /* max subnormal */
    roundtrip_f(bits_to_f(0x00800000u));   /* min normal */
    for (int e = -149; e <= 127; e++) {
        float p = ldexpf(1.0f, e);
        roundtrip_f(p);
        uint32_t b;
        memcpy(&b, &p, 4);
        if (b > 1) roundtrip_f(bits_to_f(b - 1));
        roundtrip_f(bits_to_f(b + 1));
    }

    /* A few float layout checks. */
    check_str_f(1.0f, "1");
    check_str_f(0.1f, "0.1");
    check_str_f(1e-7f, "1e-7");
    check_str_f(1e21f, "1e+21");

    /* NaN / infinity reporting. */
    double bad[3] = {1.0, NAN, 2.0};
    size_t bi = 999;
    size_t need;
    int rc = fjson_dump_d64(bad, 3, NULL, 0, &need, &bi);
    if (rc != FJSON_E_NAN || bi != 1) {
        printf("FAIL NaN report rc=%d idx=%zu\n", rc, bi);
        failures++;
    }
    double inf[2] = {INFINITY, 1.0};
    rc = fjson_dump_d64(inf, 2, NULL, 0, &need, &bi);
    if (rc != FJSON_E_INFINITY || bi != 0) {
        printf("FAIL Inf report rc=%d idx=%zu\n", rc, bi);
        failures++;
    }
    double neg_inf[2] = {1.0, -INFINITY};
    rc = fjson_dump_d64(neg_inf, 2, NULL, 0, &need, &bi);
    if (rc != FJSON_E_INFINITY || bi != 1) {
        printf("FAIL -Inf report rc=%d idx=%zu\n", rc, bi);
        failures++;
    }

    /* Buffer contract: exact need, undersized returns need, no overflow. */
    double vals[4] = {0.1, 0.2, 0.3, 1e100};
    rc = fjson_dump_d64(vals, 4, NULL, 0, &need, NULL);
    if (rc != FJSON_E_RANGE) {
        printf("FAIL null buffer rc=%d\n", rc);
        failures++;
    }
    char small[8];
    size_t need2;
    rc = fjson_dump_d64(vals, 4, small, sizeof small, &need2, NULL);
    if (rc != FJSON_E_RANGE || need2 != need) {
        printf("FAIL small buffer rc=%d need=%zu need2=%zu\n", rc, need, need2);
        failures++;
    }
    char *big = malloc(need);
    rc = fjson_dump_d64(vals, 4, big, need, &need2, NULL);
    if (rc != FJSON_OK || need2 != need || big[need - 1] != ']') {
        printf("FAIL exact-fit buffer rc=%d\n", rc);
        failures++;
    }
    free(big);

    if (failures) {
        printf("edge tests: %d FAILURES\n", failures);
        return 1;
    }
    puts("edge tests: OK");
    return 0;
}
