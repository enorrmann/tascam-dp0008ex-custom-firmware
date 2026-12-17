/* the reverb of SLOOP's fx_buses at 44.1 kHz against sloopfx's at 22.05 kHz, the same input (a sine burst) */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#define FX_HOST
#include "fxsim.h"
#include "sloopfx.c"
static struct fx_sim sim;                  /* the DSP runtime's host (fxsim.h) */
static int32_t clampi(int32_t x, int32_t a, int32_t b) { return x < a ? a : x > b ? b : x; }
/* SLOOP's reverb, 44.1 kHz, no modulation of line 0 (the module's is at the same rate: a small difference) */
static const uint16_t RL[4] = {1559, 1931, 2389, 2791}, RA[2] = {556, 441};
static int16_t ln[4][2800], ap[2][560];
static int32_t llp[4]; static uint32_t li[4], ai[2];
static void sloop_rev(int32_t in, int32_t g, int32_t lpk, int32_t *yl, int32_t *yr)
{
    int32_t a = (in * 13000) >> 15, k, o[4], s0, s1, d0, d1;
    for (k = 0; k < 2; k++) { int32_t b = ap[k][ai[k]], v = a + (b >> 1); ap[k][ai[k]] = clampi(v, -32768, 32767); a = b - (v >> 1); if (++ai[k] >= RA[k]) ai[k] = 0; }
    for (k = 0; k < 4; k++) o[k] = ln[k][li[k]];
    s0 = o[0] + o[1], d0 = o[0] - o[1], s1 = o[2] + o[3], d1 = o[2] - o[3];
    llp[0] += (((s0 + s1) >> 1) - llp[0]) * lpk >> 15; llp[1] += (((d0 + d1) >> 1) - llp[1]) * lpk >> 15;
    llp[2] += (((s0 - s1) >> 1) - llp[2]) * lpk >> 15; llp[3] += (((d0 - d1) >> 1) - llp[3]) * lpk >> 15;
    ln[0][li[0]] = clampi((llp[0] * g >> 15) + a, -32768, 32767); ln[1][li[1]] = clampi((llp[1] * g >> 15) - a, -32768, 32767);
    ln[2][li[2]] = clampi((llp[2] * g >> 15) + a, -32768, 32767); ln[3][li[3]] = clampi((llp[3] * g >> 15) - a, -32768, 32767);
    for (k = 0; k < 4; k++) if (++li[k] >= RL[k]) li[k] = 0;
    *yl = o[0] + o[2]; *yr = o[1] - o[3];
}
int main(int c, char **v)
{
    int32_t G = 17000 + 90 * 104, LPK = 32767 - 60 * 200, amp = 8000, k;
    double f = 262, e44[16] = {0}, e22[16] = {0}, s44[16] = {0}, s22[16] = {0};
    fx_sim_init(&sim, 2);
    if (fx_module.init(&sim.h)) return 1;
    { int32_t a = 32767 - LPK; a = (a * a) >> 15; fx_module.set_param(P_RLPK, 32767 - a); }
    fx_module.set_param(P_RG, G); fx_module.set_param(P_DMIX, 0);
    for (k = 0; k < 44100 * 2; k++) {
        int32_t x = k < 22050 ? (int32_t)(amp * sin(2 * M_PI * f * k / 44100)) : 0, yl, yr;
        sloop_rev(x, G, LPK, &yl, &yr);
        e44[k / 4410] += (double)(yl + yr) * (yl + yr) / 4; s44[k / 4410] += (double)(yl - yr) * (yl - yr) / 4;
    }
    for (k = 0; k < 22050 * 2; k++) {
        int32_t x = k < 11025 ? (int32_t)(amp * sin(2 * M_PI * f * k / 22050)) : 0, in[2], out[2];
        in[0] = (x * 13000) >> 15; in[1] = 0;
        fx_module.process(in, out, 1);
        { double l = out[0] * 2.0, r = out[1] * 2.0; e22[k / 2205] += (l + r) * (l + r) / 4; s22[k / 2205] += (l - r) * (l - r) / 4; }
    }
    for (k = 0; k < 20 && k < 16; k++) printf("%4.1f s  mid %6.1f %6.1f  side %6.1f %6.1f\n", k * 0.1, 10 * log10(e44[k] / 4410 + 1e-9), 10 * log10(e22[k] / 2205 + 1e-9), 10 * log10(s44[k] / 4410 + 1e-9), 10 * log10(s22[k] / 2205 + 1e-9));
}
