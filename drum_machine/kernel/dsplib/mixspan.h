/*
 * Inner voice loops: add m frames of one voice into the stereo mix.
 *
 *   d     first sample frame of the span (int16, mono or interleaved stereo)
 *   p     position relative to d, 16.16 (normally only the fraction)
 *   step  increment per frame, 16.16
 *   gl/gr gain at the frame before the first, Q31 (Q15 gain << 16); each
 *         frame first adds dgl/dgr, then uses the upper word (gain >> 16)
 *   returns the position after the last frame (16.16, relative to d)
 *
 * The arithmetic is the one of the ColdFire EMAC in signed INTEGER mode
 * (MACSR = 0; CFPRM Rev. 3: Fig. 1-11, MAC, MOVE to ACC, MOVCLR), using
 * only 16 x 16 products, which the accumulator holds exactly:
 *
 *   f   = (p & 0xffff) >> 1                       Q15 fraction
 *   X   = (a << 15) - a*f + b*f                    exact (msac.w / mac.w)
 *   s   = X >> 15                                  interpolated sample
 *   out = (s * (g >> 16)) >> 7                     mac.w, then shift
 *
 * mix_span_*_c is the reference and the PC build.  On the device the
 * assembly versions (mixspan_cf.S) must be bit-identical to it:
 * drum_machine/host/test_mixspan.c checks that under qemu-m68k, and the kernel checks
 * it once at boot (log line "mixspan").
 * The caller guarantees that every frame read (p >> 16 and the next one)
 * is inside the sample: no bounds checks here.
 */
#ifndef MIXSPAN_H
#define MIXSPAN_H

#include <stdint.h>

/* = ((a << 15) - a*f + b*f) >> 15; (b - a) * f fits in 32 bits
 * (|b - a| <= 65535, f <= 32767) */
static inline int32_t mix_interp(int32_t a, int32_t b, int32_t f)
{
    return a + (((b - a) * f) >> 15);
}

static inline int32_t mix_gain(int32_t s, int32_t g)
{
    return (s * (g >> 16)) >> 7;
}

static inline uint32_t mix_span_mono_c(const int16_t *d, uint32_t p, uint32_t step, int32_t *mix,
                                       uint32_t m, int32_t gl, int32_t dgl, int32_t gr, int32_t dgr)
{
    while (m--) {
        const int16_t *q = d + (p >> 16);
        int32_t x = mix_interp(q[0], q[1], (int32_t)((p & 0xffff) >> 1));
        gl += dgl;
        gr += dgr;
        mix[0] += mix_gain(x, gl);
        mix[1] += mix_gain(x, gr);
        mix += 2;
        p += step;
    }
    return p;
}

static inline uint32_t mix_span_stereo_c(const int16_t *d, uint32_t p, uint32_t step, int32_t *mix,
                                         uint32_t m, int32_t gl, int32_t dgl, int32_t gr, int32_t dgr)
{
    while (m--) {
        const int16_t *q = d + 2 * (p >> 16);
        int32_t f = (int32_t)((p & 0xffff) >> 1);
        int32_t xl = mix_interp(q[0], q[2], f);
        int32_t xr = mix_interp(q[1], q[3], f);
        gl += dgl;
        gr += dgr;
        mix[0] += mix_gain(xl, gl);
        mix[1] += mix_gain(xr, gr);
        mix += 2;
        p += step;
    }
    return p;
}

typedef uint32_t (*mix_span_fn)(const int16_t *d, uint32_t p, uint32_t step, int32_t *mix,
                                uint32_t m, int32_t gl, int32_t dgl, int32_t gr, int32_t dgr);

#if defined(__mcoldfire__)
uint32_t mix_span_mono_emac(const int16_t *, uint32_t, uint32_t, int32_t *, uint32_t, int32_t, int32_t, int32_t, int32_t);
uint32_t mix_span_stereo_emac(const int16_t *, uint32_t, uint32_t, int32_t *, uint32_t, int32_t, int32_t, int32_t, int32_t);
uint32_t mix_span_mono_mul(const int16_t *, uint32_t, uint32_t, int32_t *, uint32_t, int32_t, int32_t, int32_t, int32_t);
uint32_t mix_span_stereo_mul(const int16_t *, uint32_t, uint32_t, int32_t *, uint32_t, int32_t, int32_t, int32_t, int32_t);
uint32_t mix_span_mono_u_emac(const int16_t *, uint32_t, uint32_t, int32_t *, uint32_t, int32_t, int32_t, int32_t, int32_t);
uint32_t mix_span_stereo_u_emac(const int16_t *, uint32_t, uint32_t, int32_t *, uint32_t, int32_t, int32_t, int32_t, int32_t);
/* native rate (step 0x10000, fraction 0): the same result, no interpolation */
extern mix_span_fn mix_span_mono_u, mix_span_stereo_u;
/* the EMAC loops (kernel src/mixspan_sel.c: checked on the chip; CHECK=1 builds check them at boot) */
extern mix_span_fn mix_span_mono, mix_span_stereo;
void mixspan_select(void);               /* (mixspan_sel.c) CHECK=1 builds: the EMAC loops against the C model */
#else
#define mix_span_mono   mix_span_mono_c
#define mix_span_stereo mix_span_stereo_c
#define mix_span_mono_u   mix_span_mono_c
#define mix_span_stereo_u mix_span_stereo_c
#endif

/* mixspan_check.c: random + edge cases vs the C reference; returns the
 * number of mismatching cases (0 = bit-identical) */
uint32_t mixspan_check(mix_span_fn mono, mix_span_fn stereo, uint32_t cases);
/* the same between two pairs (a = reference) */
uint32_t mixspan_compare(mix_span_fn amono, mix_span_fn astereo, mix_span_fn mono, mix_span_fn stereo,
                         uint32_t cases);
/* native-rate loops vs the C reference: step 0x10000, fraction 0 only */
uint32_t mixspan_check_unity(mix_span_fn mono, mix_span_fn stereo, uint32_t cases);
uint32_t mixspan_compare_unity(mix_span_fn amono, mix_span_fn astereo, mix_span_fn mono, mix_span_fn stereo,
                               uint32_t cases);

#endif
