/* PADLOOP: the voice loops (drum_machine/app/core/mixspan_cf.S) as this engine calls them, against their C model
 * (mixspan.h): forward at any step, and REVERSE, a negative step (the loop's position arithmetic is unsigned and
 * wraps as the model's; the drum machine's own check, mixspan_check.c, takes positive steps only).  Portable, no
 * libc: the device's CHECK=1 boot check (ui/mixsel.c) and tools/bench/span_check.sh (emu/out/cfrun, the EMAC
 * model checked against the chip). */
#include <stdint.h>
#include "mixspan.h"
#include "plcheck.h"
#include "rsdot.h"

#define NS 1024
static int16_t smp[2 * NS + 8];
static int32_t mix_a[2 * 64], mix_b[2 * 64];
static uint32_t rng;

static uint32_t rnd(void) { rng = rng * 1664525u + 1013904223u; return rng >> 1 ^ rng << 31; }

static int16_t pick16(void)
{
    switch (rnd() % 8u) {
    case 0: return 32767;
    case 1: return -32768;
    case 2: return 0;
    default: return (int16_t)rnd();
    }
}

uint32_t pl_span_check(mix_span_fn mono, mix_span_fn stereo, uint32_t cases, uint32_t seed)
{
    uint32_t c, bad = 0, i;
    rng = seed | 1u;
    for (i = 0; i < sizeof smp / sizeof smp[0]; i++) smp[i] = pick16();
    for (c = 0; c < cases; c++) {
        int st = (int)(c & 1u), rev = (int)(c >> 1 & 1u);
        uint32_t m = 1u + rnd() % 32u, step = 0x1000u + rnd() % 0x7f000u, frac = rnd() & 0xffffu, p;
        uint32_t span = ((m - 1u) * step + frac) >> 16, lo;
        int32_t gl = (int32_t)(rnd() % 32768u) << 16, gr = (int32_t)(rnd() % 32768u) << 16;
        int32_t dgl = (int32_t)(rnd() % 65536u) - 32768, dgr = (int32_t)(rnd() % 65536u) - 32768;
        const int16_t *d;
        mix_span_fn ref = st ? mix_span_stereo_c : mix_span_mono_c, f = st ? stereo : mono;
        if (span + 2u >= NS) continue;
        lo = rnd() % (NS - span - 2u);
        d = smp + (st ? 2u : 1u) * lo;
        if (rev) {                        /* from the top of the span down: p relative to d, never below 0 */
            p = (span << 16) | frac;
            if (((m - 1u) * step) > p) p = (m - 1u) * step + (frac & 0x7fffu);
            if ((p >> 16) + 2u >= NS - lo) continue;
            step = (uint32_t)-(int32_t)step;
        } else
            p = frac;
        for (i = 0; i < 2u * m; i++) mix_a[i] = mix_b[i] = (int32_t)rnd() >> 4;
        if (ref(d, p, step, mix_a, m, gl, dgl, gr, dgr) != f(d, p, step, mix_b, m, gl, dgl, gr, dgr)) bad++;
        for (i = 0; i < 2u * m; i++)
            if (mix_a[i] != mix_b[i]) { bad++; break; }
    }
    return bad;
}

/* the import's dot product (rsdot.h) against its model: random frames (full scale and 0 often), coefficients inside
 * the bound (32768 sum|c| < 2^31), every length 1..128 */
uint32_t pl_rsdot_check(uint32_t cases, uint32_t seed)
{
    static uint32_t x[128];
    static int16_t c[128] __attribute__((aligned(4)));
    uint32_t k, i, n, bad = 0;
    rng = seed | 1u;
    for (k = 0; k < cases; k++) {
        int32_t l0, r0, l1, r1;
        n = 1u + rnd() % 128u;
        for (i = 0; i < n; i++) {
            x[i] = ((uint32_t)(uint16_t)pick16() << 16) | (uint16_t)pick16();
            c[i] = (int16_t)((int32_t)(rnd() % 501u) - 250);   /* (127 x 250 + 16384: inside it) */
        }
        if (k & 1u) c[rnd() % n] = 16384;  /* (a centre tap) */
        rs_dot_c(x, c, n, &l0, &r0);
        rs_dot(x, c, n, &l1, &r1);
        bad += (l0 != l1) + (r0 != r1);
    }
    return bad;
}
