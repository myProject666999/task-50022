/* Large-scale correctness: random bit patterns, structured values, round-trip
 * and 26/17-byte slot bound.  Cross-format checks against strtod/strtof. */
#include "fjson.h"
#include "ryu.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>

static int failures;
static uint64_t rng_state = 0x123456789abcdef0ULL;

static uint64_t rng64(void)
{
    uint64_t x = rng_state;
    x ^= x << 13; x ^= x >> 7; x ^= x << 17;
    rng_state = x;
    return x;
}

static double bits_d(uint64_t b) { double d; memcpy(&d, &b, 8); return d; }
static float bits_f(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }
static uint64_t d_bits(double d) { uint64_t b; memcpy(&b, &d, 8); return b; }
static uint32_t f_bits(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }

static void test_random_d64(size_t n)
{
    char buf[64];
    for (size_t i = 0; i < n; i++) {
        uint64_t b = rng64();
        double v = bits_d(b);
        if (isnan(v) || isinf(v))
            continue;
        int len = ryu_d64_emit(v, buf, sizeof buf);
        if (len > FJSON_D64_MAX_CHARS - 1) {      /* no comma in single emit */
            printf("FAIL slot length %d for bits %016llx\n", len,
                   (unsigned long long)b);
            failures++;
        }
        buf[len] = 0;
        double back = strtod(buf, NULL);
        if (d_bits(back) != b) {
            printf("FAIL d64 roundtrip bits=%016llx text='%s' back=%016llx\n",
                   (unsigned long long)b, buf,
                   (unsigned long long)d_bits(back));
            if (++failures > 20) return;
        }
    }
}

static void test_random_f32(size_t n)
{
    char buf[32];
    for (size_t i = 0; i < n; i++) {
        uint32_t b = (uint32_t)rng64();
        float v = bits_f(b);
        if (isnan(v) || isinf(v))
            continue;
        int len = ryu_f32_emit(v, buf, sizeof buf);
        if (len > FJSON_F32_MAX_CHARS - 1) {
            printf("FAIL f32 slot length %d for bits %08x\n", len, b);
            failures++;
        }
        buf[len] = 0;
        float back = strtof(buf, NULL);
        if (f_bits(back) != b) {
            printf("FAIL f32 roundtrip bits=%08x text='%s' back=%08x\n",
                   b, buf, f_bits(back));
            if (++failures > 20) return;
        }
    }
}

/* Every float32 subnormal, plus sparse sweeps across representative normal
 * bands (an exhaustive 16M-value sweep is dominated by strtof, not useful). */
static void test_f32_bands(void)
{
    char buf[32];
    /* All subnormals (0x00000001..0x007fffff) and a few boundary values. */
    for (uint32_t b = 0x00000001u; b <= 0x00800000u; b++) {
        float v = bits_f(b);
        int len = ryu_f32_emit(v, buf, sizeof buf);
        buf[len] = 0;
        if (f_bits(strtof(buf, NULL)) != b) {
            printf("FAIL f32 subnormal bits=%08x text='%s'\n", b, buf);
            if (++failures > 20) return;
        }
    }
    /* Sparse sweep: every 4096th value through the whole normal range. */
    for (uint32_t b = 0x00800001u; b < 0x7f800000u; b += 4096u) {
        float v = bits_f(b);
        int len = ryu_f32_emit(v, buf, sizeof buf);
        buf[len] = 0;
        if (f_bits(strtof(buf, NULL)) != b) {
            printf("FAIL f32 sweep bits=%08x text='%s'\n", b, buf);
            if (++failures > 20) return;
        }
    }
    /* Explicit boundary values. */
    uint32_t edges[] = {0x7f7fffffu, 0x3f800000u, 0x00ffffffu, 0x4e23a055u,
                        0x15ae43fdu, 0xdf1d40bbu, 0x5aaf200bu};
    for (size_t i = 0; i < sizeof edges / sizeof edges[0]; i++) {
        uint32_t b = edges[i];
        float v = bits_f(b);
        int len = ryu_f32_emit(v, buf, sizeof buf);
        buf[len] = 0;
        if (f_bits(strtof(buf, NULL)) != b) {
            printf("FAIL f32 edge bits=%08x text='%s'\n", b, buf);
            failures++;
        }
    }
}

/* Deterministic structured double values: powers of two and neighbors. */
static void test_structured_d64(void)
{
    char buf[64];
    uint64_t bases[] = {
        UINT64_C(0x0010000000000000),   /* powers of two */
        UINT64_C(0x3ff0000000000000),
        UINT64_C(0x7fefffffffffffff),
    };
    for (size_t t = 0; t < sizeof bases / sizeof bases[0]; t++) {
        for (int d = -2; d <= 2; d++) {
            for (int e = -1074; e <= 1023; e += 37) {
                uint64_t b = bases[t];
                (void)d;
                double p = ldexp(1.0, e);
                uint64_t pb; memcpy(&pb, &p, 8);
                for (int delta = -1; delta <= 1; delta++) {
                    if ((long long)pb + delta < 0) continue;
                    uint64_t cb = (uint64_t)((long long)pb + delta);
                    double v = bits_d(cb);
                    int len = ryu_d64_emit(v, buf, sizeof buf);
                    buf[len] = 0;
                    if (d_bits(strtod(buf, NULL)) != cb) {
                        printf("FAIL structured %016llx '%s'\n",
                               (unsigned long long)cb, buf);
                        if (++failures > 20) return;
                    }
                }
            }
        }
    }
}

/* Array-level: no whitespace, comma-only separators, exact length accounting. */
static void test_array_shape(void)
{
    size_t n = 1000;
    double *v = malloc(n * sizeof *v);
    for (size_t i = 0; i < n; i++)
        v[i] = bits_d(rng64() & ~(UINT64_C(0x7ff) << 52));
    size_t cap = FJSON_D64_BUF_CAP(n);
    char *buf = malloc(cap);
    size_t need;
    int rc = fjson_dump_d64(v, n, buf, cap, &need, NULL);
    if (rc != FJSON_OK) { printf("FAIL array rc=%d\n", rc); failures++; }
    if (buf[0] != '[' || buf[need - 1] != ']') {
        printf("FAIL array brackets\n"); failures++;
    }
    if (strchr(buf, ' ') || strchr(buf, '\n') || strchr(buf, '\t')) {
        printf("FAIL whitespace in output\n"); failures++;
    }
    /* Re-serializing parsed values must reproduce identical bytes. */
    char *p = buf + 1;
    for (size_t i = 0; i < n; i++) {
        char *end;
        double parsed = strtod(p, &end);
        char one[64];
        int ln = ryu_d64_emit(parsed, one, sizeof one);
        if ((size_t)(end - p) != (size_t)ln || memcmp(p, one, ln) != 0) {
            printf("FAIL stable reserialize at %zu\n", i);
            failures++; break;
        }
        p = end;
        if (i + 1 < n && *p++ != ',') { printf("FAIL comma at %zu\n", i); failures++; break; }
    }
    free(buf); free(v);
}

int main(void)
{
    test_random_d64(2000000);
    test_random_f32(2000000);
    test_f32_bands();
    test_structured_d64();
    test_array_shape();
    if (failures) {
        printf("correctness: %d FAILURES\n", failures);
        return 1;
    }
    puts("correctness: OK (2M d64 + 2M f32 random, f32 bands, structured)");
    return 0;
}
