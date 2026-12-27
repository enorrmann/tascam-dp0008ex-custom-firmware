/* SPDX-License-Identifier: MIT
 * A WAV as packed 16-bit stereo frames (the PC tools here). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
typedef struct { uint32_t *x, n, rate; } wav_t;
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static int wav_load(const char *path, wav_t *w)
{
    FILE *f = fopen(path, "rb");
    uint8_t *b;
    long n;
    uint32_t p = 12, fmt = 0, ch = 0, bits = 0, i;
    memset(w, 0, sizeof *w);
    if (!f) return -1;
    fseek(f, 0, SEEK_END), n = ftell(f), rewind(f);
    b = malloc((size_t)n + 8);
    if (n < 44 || fread(b, 1, (size_t)n, f) != (size_t)n || memcmp(b, "RIFF", 4)) { fclose(f), free(b); return -1; }
    fclose(f);
    while (p + 8 <= (uint32_t)n) {
        uint32_t l = rd32(b + p + 4);
        const uint8_t *d = b + p + 8;
        if (l > (uint32_t)n - p - 8) l = (uint32_t)n - p - 8;
        if (!memcmp(b + p, "fmt ", 4)) fmt = d[0] | d[1] << 8, ch = d[2], w->rate = rd32(d + 4), bits = d[14], fmt = fmt == 0xfffe ? d[24] : fmt;
        if (!memcmp(b + p, "data", 4) && ch && bits) {
            uint32_t a = ch * bits / 8;
            w->n = l / a, w->x = malloc((size_t)w->n * 4 + 4);
            for (i = 0; i < w->n; i++) {
                int32_t v[2];
                uint32_t c;
                for (c = 0; c < 2; c++) {
                    const uint8_t *q = d + i * a + (ch > 1 ? c * bits / 8 : 0);
                    if (fmt == 3) { float g; memcpy(&g, q, 4); g = g > 1 ? 1 : g < -1 ? -1 : g; v[c] = (int32_t)(g * 32767); }
                    else v[c] = bits == 8 ? (q[0] - 128) * 256 : (int16_t)(q[bits / 8 - 2] | q[bits / 8 - 1] << 8);
                }
                w->x[i] = (uint32_t)v[0] << 16 | ((uint32_t)v[1] & 0xffff);
            }
            break;
        }
        p += 8 + l + (l & 1);
    }
    free(b);
    return w->n && w->rate ? 0 : -1;
}
