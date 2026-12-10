/* Command-line front end for libfjson.
 *
 * Reads whitespace-separated decimal floating-point literals from stdin (or
 * a file) and writes one RFC-8259 JSON array with no whitespace between
 * numbers.  NaN/Infinity in the input cause a diagnostic naming the position
 * and a non-zero exit, with no partial JSON written.
 *
 *   fjson [--f32] [--input raw64|raw32] [file]
 *     --f32           treat inputs/output as binary32
 *     --input raw64   stdin is raw native-endian 8-byte doubles
 *     --input raw32   stdin is raw native-endian 4-byte floats
 */
#include "fjson.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

int main(int argc, char **argv)
{
    int is_f32 = 0;
    enum { INPUT_TEXT, INPUT_RAW64, INPUT_RAW32 } input = INPUT_TEXT;
    const char *path = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--f32") == 0)
            is_f32 = 1;
        else if (strcmp(argv[i], "--input") == 0 && i + 1 < argc) {
            const char *kind = argv[++i];
            if (strcmp(kind, "raw64") == 0)
                input = INPUT_RAW64;
            else if (strcmp(kind, "raw32") == 0)
                input = INPUT_RAW32;
            else {
                fprintf(stderr, "unknown --input kind: %s\n", kind);
                return 2;
            }
        } else if (argv[i][0] != '-') {
            path = argv[i];
        }
    }

    FILE *in = stdin;
    if (path && !(in = fopen(path, "r"))) {
        perror(path);
        return 2;
    }

    size_t cap = 1024, count = 0;
    void *vals = malloc(cap * (is_f32 ? sizeof(float) : sizeof(double)));
    if (!vals) {
        fprintf(stderr, "out of memory\n");
        return 2;
    }

    if (input == INPUT_TEXT) {
        char token[128];
        while (fscanf(in, "%127s", token) == 1) {
            if (is_f32) {
                float f = strtof(token, NULL);
                if (count == cap) {
                    cap *= 2;
                    vals = realloc(vals, cap * sizeof(float));
                }
                ((float *)vals)[count++] = f;
            } else {
                double d = strtod(token, NULL);
                if (count == cap) {
                    cap *= 2;
                    vals = realloc(vals, cap * sizeof(double));
                }
                ((double *)vals)[count++] = d;
            }
        }
    } else {
        size_t width = (input == INPUT_RAW32) ? 4 : 8;
        unsigned char tmp[8];
        while (fread(tmp, 1, width, in) == width) {
            if (count == cap) {
                cap *= 2;
                vals = realloc(vals, cap * width);
            }
            if (width == 8) {
                double d;
                memcpy(&d, tmp, 8);
                ((double *)vals)[count++] = d;
            } else {
                float f;
                memcpy(&f, tmp, 4);
                ((float *)vals)[count++] = f;
            }
        }
    }
    if (in != stdin)
        fclose(in);

    size_t bad = 0;
    size_t need;
    int rc;
    size_t bufcap = is_f32 ? FJSON_F32_BUF_CAP(count) : FJSON_D64_BUF_CAP(count);
    if (bufcap < 2)
        bufcap = 2;
    char *out = malloc(bufcap);

    if (is_f32)
        rc = fjson_dump_f32((const float *)vals, count, out, bufcap, &need, &bad);
    else
        rc = fjson_dump_d64((const double *)vals, count, out, bufcap, &need, &bad);

    if (rc == FJSON_E_NAN || rc == FJSON_E_INFINITY) {
        fprintf(stderr, "error: %s at index %zu; no JSON written\n",
                rc == FJSON_E_NAN ? "NaN" : "infinity", bad);
        free(vals);
        free(out);
        return 1;
    }
    if (rc != FJSON_OK) {
        fprintf(stderr, "error: buffer/range failure (%d)\n", rc);
        free(vals);
        free(out);
        return 2;
    }
    fwrite(out, 1, need, stdout);
    putchar('\n');

    free(vals);
    free(out);
    return 0;
}
