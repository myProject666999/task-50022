/* Throughput/latency benchmarks for the fjson targets in the spec. */
#include "fjson.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <pthread.h>

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static uint64_t st = 0x9e3779b97f4a7c15ULL;
static uint64_t rnd(void)
{
    uint64_t x = st;
    x ^= x << 13; x ^= x >> 7; x ^= x << 17;
    return st = x;
}

static double bits_d(uint64_t b) { double d; memcpy(&d, &b, 8); return d; }

static double *gen_random(size_t n)
{
    double *a = malloc(n * sizeof *a);
    for (size_t i = 0; i < n; i++) {
        double v = bits_d(rnd());
        if (isnan(v) || isinf(v)) v = 1.0;
        a[i] = v;
    }
    return a;
}
static double *gen_prices(size_t n)
{
    double *a = malloc(n * sizeof *a);
    for (size_t i = 0; i < n; i++)
        a[i] = (double)(rnd() % 900000000) / 100.0 + 0.01;
    return a;
}
static double *gen_integers(size_t n)
{
    double *a = malloc(n * sizeof *a);
    for (size_t i = 0; i < n; i++)
        a[i] = (double)(rnd() % 9007199254740992ULL);
    return a;
}
static double *gen_loguniform(size_t n)
{
    double *a = malloc(n * sizeof *a);
    for (size_t i = 0; i < n; i++) {
        double u = (double)(rnd() & 0xffff) / 65535.0;  /* [0,1] */
        double e = -300.0 + u * 600.0;                  /* 10^e in [1e-300,1e300] */
        a[i] = exp(e * log(10.0));
        if (!isfinite(a[i]))
            a[i] = 1.0;
    }
    return a;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static void bench_ser(const char *name, const double *v, size_t n)
{
    size_t cap = FJSON_D64_BUF_CAP(n);
    char *buf = malloc(cap);
    /* warmup */
    size_t need;
    fjson_dump_d64(v, n, buf, cap, &need, NULL);
    double t0 = now_sec();
    int reps = 0;
    double elapsed = 0;
    while (elapsed < 0.3) {
        fjson_dump_d64(v, n, buf, cap, &need, NULL);
        reps++;
        elapsed = now_sec() - t0;
    }
    double sec_per = elapsed / reps;
    printf("%-22s n=%-9zu %8.3f ms/call  %7.1f Mvals/s  %5.2f ns/val\n",
           name, n, sec_per * 1e3, n / sec_per / 1e6, sec_per / n * 1e9);
    free(buf);
}

static void bench_mt(const double *v, size_t n, unsigned threads)
{
    size_t cap = FJSON_D64_BUF_CAP(n);
    char *buf = malloc(cap);
    size_t need;
    fjson_dump_d64_mt(v, n, buf, cap, &need, NULL, threads);
    double t0 = now_sec();
    int reps = 0; double elapsed = 0;
    while (elapsed < 0.3) {
        fjson_dump_d64_mt(v, n, buf, cap, &need, NULL, threads);
        reps++;
        elapsed = now_sec() - t0;
    }
    double sec_per = elapsed / reps;
    printf("%-22s n=%-9zu %8.3f ms/call  %7.1f Mvals/s  (%u threads)\n",
           "mt random", n, sec_per * 1e3, n / sec_per / 1e6, threads);
    free(buf);
}

/* Small-call latency: 100 values, measure p50/p99. */
static void bench_latency(void)
{
    enum { N = 100, REPS = 200000 };
    double v[N];
    for (int i = 0; i < N; i++) {
        double x = bits_d(rnd());
        v[i] = (isnan(x) || isinf(x)) ? 1.0 : x;
    }
    size_t cap = FJSON_D64_BUF_CAP(N);
    char *buf = malloc(cap);
    double *times = malloc(REPS * sizeof *times);
    size_t need;
    for (int r = 0; r < REPS; r++) {
        double t0 = now_sec();
        fjson_dump_d64(v, N, buf, cap, &need, NULL);
        times[r] = now_sec() - t0;
    }
    qsort(times, REPS, sizeof *times, cmp_double);
    double us = 1e6;
    printf("%-22s n=%-9d mean=%6.2fus p50=%6.2fus p99=%6.2fus (%.1f ns/val avg)\n",
           "small-call latency", N,
           times[REPS / 2] * us, times[REPS / 2] * us,
           times[(REPS * 99) / 100] * us,
           times[REPS / 2] / N * 1e9);
    free(times); free(buf);
}

int main(void)
{
    size_t n = 10000000;
    double *rndv = gen_random(n);
    double *prices = gen_prices(n);
    double *ints = gen_integers(n);
    double *logu = gen_loguniform(n);

    bench_ser("random bit patterns", rndv, n);
    bench_ser("two-decimal prices", prices, n);
    bench_ser("integer values", ints, n);
    bench_ser("log-uniform 1e-300..", logu, n);

    /* f32 random */
    float *fv = malloc(n * sizeof *fv);
    for (size_t i = 0; i < n; i++) {
        uint32_t b = (uint32_t)rnd();
        float f; memcpy(&f, &b, 4);
        fv[i] = (isnan(f) || isinf(f)) ? 1.0f : f;
    }
    size_t fcap = FJSON_F32_BUF_CAP(n);
    char *fbuf = malloc(fcap);
    size_t fneed;
    double t0 = now_sec(); int reps = 0; double el = 0;
    while (el < 0.3) {
        fjson_dump_f32(fv, n, fbuf, fcap, &fneed, NULL); reps++;
        el = now_sec() - t0;
    }
    double sp = el / reps;
    printf("%-22s n=%-9zu %8.3f ms/call  %7.1f Mvals/s\n",
           "random f32", n, sp * 1e3, n / sp / 1e6);
    free(fbuf); free(fv);

    bench_mt(rndv, n, 16);
    bench_latency();

    free(rndv); free(prices); free(ints); free(logu);
    return 0;
}
