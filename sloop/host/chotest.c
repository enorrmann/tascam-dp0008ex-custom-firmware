/* SPDX-License-Identifier: GPL-3.0-only
 * chotest.c: the chorus on the DSP (dspfx/sloopfx.c, kernel 1.58) against the one that ran on the main CPU (core/fx.c
 * cho_bus before 1.58, copied below as the model): the same send, word for word.  The model takes SLOOP's blocks (32
 * frames), the module the runtime's (24 at 22.05 kHz, here also 1..24 at random); random rate and depth changes at
 * the model's block starts.  The module's output is the chorus alone (no reverb or delay send): cho_bus' wet / 2,
 * as the return carries it at half level.   chotest [seconds]: exit 1 at the first word that differs. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fxsim.h"
#define SL_S0R
#include "felucca_tables.h"
#define CHO_LEN 1024u
#define CHO_BASE ((uint32_t)400u * FS / 44100u)
#define CTL_LOG2 5

char _image_end[4], _bss_end[4];
extern const struct fx_module fx_module;
static struct fx_sim sim;                  /* the DSP runtime's host (fxsim.h) */

static int32_t clamp(int32_t x, int32_t a, int32_t b) { return x < a ? a : x > b ? b : x; }
static inline int32_t osc_sine(uint32_t ph)
{
    uint32_t i = ph >> 22;
    int32_t a = SINE[i], b = SINE[(i + 1u) & 1023u];
    return a + (((b - a) * (int32_t)((ph >> 7) & 0x7FFFu)) >> 15);
}
/* the model: core/fx.c cho_bus as it was (song.g[G_CRATE], song.g[G_CDEPTH] as arguments) */
static int16_t cho_buf[CHO_LEN];
static struct { uint32_t cho_w, cho_ph; } fx;
static void cho_bus(const int32_t *cho_in, int32_t *wet_l, int32_t *wet_r, uint32_t n, int crate, int cdep)
{
    uint32_t i;
    int32_t cdepth = cdep * 6 * (int32_t)FS / 44100;
    int32_t ca0, ca1, cb0, cb1, dca, dcb;
    {
        int32_t s0 = osc_sine(fx.cho_ph), s1;
        fx.cho_ph += LFO_INC[crate & 127];
        s1 = osc_sine(fx.cho_ph);
        ca0 = (CHO_BASE << 8) + ((s0 + 32768) * cdepth >> 8), ca1 = (CHO_BASE << 8) + ((s1 + 32768) * cdepth >> 8);
        cb0 = (CHO_BASE << 8) + ((32767 - s0) * cdepth >> 8), cb1 = (CHO_BASE << 8) + ((32767 - s1) * cdepth >> 8);
        dca = (ca1 - ca0) >> CTL_LOG2, dcb = (cb1 - cb0) >> CTL_LOG2;
    }
    for (i = 0; i < n; i++) {
        cho_buf[fx.cho_w & (CHO_LEN - 1u)] = (int16_t)clamp(cho_in[i] >> 1, -32768, 32767);
        {
            int32_t r0 = ca0 + dca * (int32_t)i, r1 = cb0 + dcb * (int32_t)i;
            uint32_t i0 = (uint32_t)r0 >> 8, i1 = (uint32_t)r1 >> 8;
            int32_t c0 = cho_buf[(fx.cho_w - i0) & (CHO_LEN - 1u)], c1 = cho_buf[(fx.cho_w - i0 - 1u) & (CHO_LEN - 1u)];
            int32_t d0 = cho_buf[(fx.cho_w - i1) & (CHO_LEN - 1u)], d1 = cho_buf[(fx.cho_w - i1 - 1u) & (CHO_LEN - 1u)];
            wet_l[i] = (c0 + (((c1 - c0) * (r0 & 255)) >> 8)) << 1;
            wet_r[i] = (d0 + (((d1 - d0) * (r1 & 255)) >> 8)) << 1;
        }
        fx.cho_w++;
    }
}

int main(int argc, char **argv)
{
    uint32_t N = (uint32_t)FS * (argc > 1 ? (uint32_t)atoi(argv[1]) : 60u), f, i, rs = 1, done = 0;
    static int32_t snd[1 << 22], aux[1 << 22], wl[1 << 22], wr[1 << 22], io[2 * FX_BLOCK], pb[1 << 17];
    int crate = 40, cdep = 64;
    if (N > (1u << 22) - 32) N = (1u << 22) - 32;
    fx_sim_init(&sim, 2);
    sim.h.fs = FS;
    if (fx_module.init(&sim.h)) return 1;
    for (f = 0; f < N; f += 32) {                     /* the model, SLOOP's blocks; the parameters at each block */
        rs = rs * 1664525u + 1013904223u;
        if (!(rs >> 28)) crate = (int)((rs >> 8) & 127), cdep = (int)((rs >> 16) & 127);
        for (i = 0; i < 32; i++) {
            rs = rs * 1664525u + 1013904223u;
            snd[f + i] = (f / 22050) & 1 ? (int32_t)rs >> 14 : (int32_t)rs >> 22;   /* loud (clipped by the line) / soft */
            aux[f + i] = clamp(snd[f + i] >> 1, -32768, 32767);                     /* the link: as mix_render sends it */
        }
        cho_bus(snd + f, wl + f, wr + f, 32, crate, cdep);
        pb[f / 32] = crate | cdep << 8;
    }
    for (f = 0; f < N;) {                             /* the module, the runtime's blocks */
        uint32_t n;
        rs = rs * 1664525u + 1013904223u;
        n = (rs >> 24) & 1 ? 24 : 1 + (rs >> 8) % 24;
        if (f + n > N) n = N - f;
        if (f % 32 == 0 || (f / 32 != (f + n - 1) / 32)) {   /* the parameters as the model had them at its block */
            uint32_t b = ((f + 31) / 32) * 32 < f + n ? (f + 31) / 32 : f / 32, p = pb[b];
            if (f % 32) n = ((f + 31) / 32) * 32 - f;      /* (cut at the model's block start) */
            else p = pb[f / 32];
            fx_module.set_param(8, (int32_t)(p & 255));
            fx_module.set_param(9, (int32_t)(p >> 8) * 6 * (int32_t)FS / 44100);
        }
        memset(io, 0, sizeof io);
        memcpy(sim.aux, aux + f, n * 4);
        fx_module.process(io, io, n);
        for (i = 0; i < n; i++)
            if (io[2 * i] != clamp(wl[f + i] >> 1, -32768, 32767) || io[2 * i + 1] != clamp(wr[f + i] >> 1, -32768, 32767)) {
                printf("frame %u: %d %d, the model %d %d\n", (unsigned)(f + i), (int)io[2 * i], (int)io[2 * i + 1],
                       (int)wl[f + i] >> 1, (int)wr[f + i] >> 1);
                return 1;
            }
        f += n;
        done += n;
    }
    printf("the chorus on the DSP = cho_bus: %u frames, blocks of 1..24\n", (unsigned)done);
    return 0;
}
