/*
 * Bit-exactness check of a pair of voice loops against the C reference
 * (mixspan.h).  Portable, no libc: used by host/test_mixspan.c under
 * qemu-m68k and by the device at boot (app/ui/mixspan_sel.c).
 */
#include "mixspan.h"

#define NS 2048
static int16_t smp[NS];
static int32_t mix_a[2 * 32], mix_b[2 * 32];
static uint32_t rng;

static uint32_t rnd(void) { rng = rng * 1664525u + 1013904223u; return rng; }

static int16_t pick16(void)
{
    switch (rnd() % 8) {
    case 0: return 32767;
    case 1: return -32768;
    case 2: return 0;
    default: return (int16_t)(rnd() >> 16);
    }
}

static uint32_t ref_mono(const int16_t *d, uint32_t p, uint32_t step, int32_t *mix, uint32_t m,
                         int32_t gl, int32_t dgl, int32_t gr, int32_t dgr)
{ return mix_span_mono_c(d, p, step, mix, m, gl, dgl, gr, dgr); }
static uint32_t ref_stereo(const int16_t *d, uint32_t p, uint32_t step, int32_t *mix, uint32_t m,
                           int32_t gl, int32_t dgl, int32_t gr, int32_t dgr)
{ return mix_span_stereo_c(d, p, step, mix, m, gl, dgl, gr, dgr); }

uint32_t mixspan_check(mix_span_fn mono, mix_span_fn stereo, uint32_t cases)
{
    return mixspan_compare(ref_mono, ref_stereo, mono, stereo, cases);
}

static int unity;                       /* cases with step 1.0 and fraction 0 only */

uint32_t mixspan_check_unity(mix_span_fn mono, mix_span_fn stereo, uint32_t cases)
{
    uint32_t r;
    unity = 1;
    r = mixspan_compare(ref_mono, ref_stereo, mono, stereo, cases);
    unity = 0;
    return r;
}

uint32_t mixspan_compare_unity(mix_span_fn amono, mix_span_fn astereo, mix_span_fn mono, mix_span_fn stereo,
                               uint32_t cases)
{
    uint32_t r;
    unity = 1;
    r = mixspan_compare(amono, astereo, mono, stereo, cases);
    unity = 0;
    return r;
}

uint32_t mixspan_compare(mix_span_fn amono, mix_span_fn astereo, mix_span_fn mono, mix_span_fn stereo,
                         uint32_t cases)
{
    uint32_t t, fails = 0;
    int i;
    rng = 12345;
    for (i = 0; i < NS; i++) smp[i] = pick16();
    for (t = 0; t < cases; t++) {
        int st = (int)(t & 1);
        uint32_t m = 1 + rnd() % 32;
        uint32_t step = (rnd() % 4) == 0 || unity ? 0x10000 : rnd() % 0x40000;     /* up to 4x */
        uint32_t p = unity ? 0 : rnd() & 0xffff;
        uint32_t span = ((p + m * step) >> 16) + 2;
        uint32_t frames = st ? NS / 2 : NS;
        const int16_t *d = smp + (st ? 2 : 1) * (rnd() % (frames - span));
        int32_t gl = (int32_t)(rnd() % 32768) << 16, gr = (int32_t)(rnd() % 32768) << 16;
        int32_t dgl = (int32_t)(rnd() % 0x4000000) - 0x2000000;
        int32_t dgr = (int32_t)(rnd() % 0x4000000) - 0x2000000;
        uint32_t ra, rb;
        if ((rnd() & 7) == 0) { gl = 32767 << 16; dgl = 0; }
        /* the engine keeps every gain of a ramp inside 0 .. 32767 << 16 */
        if (gl + (int32_t)m * dgl < 0 || gl + (int32_t)m * dgl > (32767 << 16)) dgl = 0;
        if (gr + (int32_t)m * dgr < 0 || gr + (int32_t)m * dgr > (32767 << 16)) dgr = 0;
        for (i = 0; i < 64; i++) mix_a[i] = mix_b[i] = (int32_t)rnd() >> 6;
        if (st) {
            ra = astereo(d, p, step, mix_a, m, gl, dgl, gr, dgr);
            rb = stereo(d, p, step, mix_b, m, gl, dgl, gr, dgr);
        } else {
            ra = amono(d, p, step, mix_a, m, gl, dgl, gr, dgr);
            rb = mono(d, p, step, mix_b, m, gl, dgl, gr, dgr);
        }
        for (i = 0; i < 64; i++)
            if (mix_a[i] != mix_b[i]) break;
        if (i < 64 || ra != rb)
            fails++;
    }
    return fails;
}
