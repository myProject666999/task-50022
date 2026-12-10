/* Emit bits<TAB>text lines for cross-validation against an independent
 * implementation.  Usage: crossgen d64|f32 count seed. */
#include "ryu.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

static uint64_t st;
static uint64_t rnd(void)
{
    uint64_t x = st;
    x ^= x << 13; x ^= x >> 7; x ^= x << 17;
    return st = x;
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "usage: %s d64|f32 count seed\n", argv[0]);
        return 2;
    }
    int is64 = strcmp(argv[1], "d64") == 0;
    long n = atol(argv[2]);
    st = strtoull(argv[3], NULL, 10);
    char buf[64];
    for (long i = 0; i < n; i++) {
        if (is64) {
            uint64_t bits = rnd();
            double v; memcpy(&v, &bits, 8);
            if (isnan(v) || isinf(v)) continue;
            int len = ryu_d64_emit(v, buf, sizeof buf);
            buf[len] = 0;
            printf("%016llx\t%s\n", (unsigned long long)bits, buf);
        } else {
            uint32_t bits = (uint32_t)rnd();
            float v; memcpy(&v, &bits, 4);
            if (isnan(v) || isinf(v)) continue;
            int len = ryu_f32_emit(v, buf, sizeof buf);
            buf[len] = 0;
            printf("%08x\t%s\n", bits, buf);
        }
    }
    return 0;
}
