/* test_sbgrains.c: the DSP module "sbgrains" (dspfx/sbgrains.c: SOUNDBOX's grain cloud on the link's third send)
 * against eng/xdsp.c xd_grains_next, at 16 kHz (the rate SOUNDBOX ran it at on the main CPU): the same tape, the
 * same seed, word for word.  Blocks of 1..24 frames at random, the reverb and delay sends at 0.
 *   test_sbgrains [seconds]: exit 1 at the first word that differs */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xdsp.h"
#include "fxsim.h"

char _image_end[4], _bss_end[4];
extern const struct fx_module fx_module;
static struct fx_sim sim;                  /* the DSP runtime's host (fxsim.h) */

int main(int argc, char **argv)
{
    uint32_t N = 16000u * (argc > 1 ? (uint32_t)atoi(argv[1]) : 60u), f = 0, i, rs = 7;
    static int16_t buf[8192];
    static int32_t x[2 * FX_BLOCK];
    int32_t *aux = sim.aux;
    struct xd_tape t;
    struct xd_grains g;
    fx_sim_init(&sim, 2);
    sim.h.fs = 16000;                      /* (SOUNDBOX's grain rate: the model's) */
    if (fx_module.init(&sim.h)) { puts("init failed"); return 1; }
    xd_tape_init(&t, buf, 8192);
    memset(&g, 0, sizeof g);
    g.pitch = 2 << 16;
    g.size = (int32_t)(16000 * 0.12 * 65536);
    g.spread = 1500 << 16;
    xd_seed = 0x1234ABCD;
    while (f < N) {
        uint32_t n;
        rs = rs * 1664525u + 1013904223u;
        n = 1 + (rs >> 8) % 24;
        for (i = 0; i < n; i++) {
            rs = rs * 1664525u + 1013904223u;
            aux[i] = (f / 8000) & 1 ? (int32_t)rs >> 16 : (int32_t)rs >> 22;
            x[2 * i] = x[2 * i + 1] = 0;
        }
        fx_module.process(x, x, n);
        for (i = 0; i < n; i++, f++) {
            int32_t v = aux[i] > 32767 ? 32767 : aux[i] < -32767 ? -32767 : aux[i], want;
            t.buf[t.w] = (int16_t)v;
            t.w = (t.w + 1) & t.mask;
            want = m31(xd_grains_next(&g, &t), 32767 << 7);
            if (x[2 * i] != want || x[2 * i + 1] != want) {
                printf("frame %u: %d %d, xd_grains_next %d\n", (unsigned)f, (int)x[2 * i], (int)x[2 * i + 1], (int)want);
                return 1;
            }
        }
    }
    printf("sbgrains = xd_grains_next: %u frames at 16 kHz, blocks of 1..24\n", (unsigned)N);
    return 0;
}
