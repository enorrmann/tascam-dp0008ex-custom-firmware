/*
 * Filter loops for the ColdFire EMAC in signed FRACTIONAL mode (MACSR =
 * 0x20: F/I = 1, no saturation, truncation; CFPRM Rev. 3 Fig. 1-10, MAC,
 * MOVE to ACC, MOVCLR).
 *
 * The arithmetic, as the C model here computes it (bit for bit what the
 * assembly in fltemac_cf.S must give):
 *   ACC is 48 bits, counted in 1/256 units of the 32-bit register value.
 *   MOVE.L v,ACC       ACC = v * 256
 *   MAC.L  a,b,ACC     ACC += floor(a * b / 2^23)  (64-bit product << 1,
 *                      upper 40 bits kept: a Q31 x Q31 product, plus 8
 *                      fraction bits)
 *   MOVCLR.L ACC,r     r = floor(ACC / 256) (ACC[39:8]); ACC = 0
 * So a single product read back is floor(a * b / 2^31): with b = c * 2^31
 * (Q31), a * c.  The manual does not say in words that the fractional
 * product is shifted left by one; flt_emac_probe() checks it on the chip.
 *
 * Ladder (ladder / acid / warm; engine.c ladder_run for the design), one
 * channel, m frames, in place on stride-2 int32 frames:
 *   x  = t[2i]                     input, sample * 256
 *   U  = x*ax + s1*c1 + s2*c2 + s3*c3 + s4*c4       (one accumulator)
 *   u  = (U << 7) + noise           noise = xorshift32 >> 21
 *   u  = clip(u)                    |u| >= L: +-2L/3, else u - u^3/(3L^2):
 *        w = u << sh (Q31 of u/L), t = w*w, t3 = w*(-1/3),
 *        u = (w + t*t3) >> sh     (L = 2^(31-sh): sh 3 ladder / warm, 4 acid)
 *   4 stages: d = in - s, w = d*g, y = w + s, s = y + w
 *   t[2i] = y >> 6                  y after stage 4 (acid: stage 3)
 * States s1..s4 at sample * 4096 (16x the C ladder: no fraction carry).
 *
 * SVF (lpf / bpf / hpf / peak / scream), one channel, in place:
 *   x  = t[2i] << 2                 sample * 1024
 *   hp = (x*ax + s1*a1 + s2*a2) << 2       (ax = h/4, a1 = -h(k+g)/4, a2 = -h/4)
 *   w  = ((hp*g4) << 2) + 2;  bp = w + s1;  s1 = w + bp   (g4 = g/4; + 2: the
 *        mean bias of the floor, else a DC offset ~ 1/g at low cutoffs)
 *   scream: s1 = clip(s1) as the ladder's, L = 2^26 (sh 5)
 *   w  = ((bp*g4) << 2) + 2;  lp = w + s2;  s2 = w + lp
 *   t[2i] = lpf / scream: lp >> 4, hpf: hp >> 4, bpf: bp*ob,
 *           peak: (x >> 4) + bp*ob      (ob = k/16, peak 3k/16)
 * States s1, s2 at sample * 1024 (16x the C SVF).
 *
 * fmix: a filtered channel (or two) into the mix with gain ramps:
 *   gl += dgl; mix[2i] += (l << 2) * gl   (product read back: floor(/2^31))
 */
#ifndef FLTEMAC_H
#define FLTEMAC_H

#include <stdint.h>

struct flt_lad {
    int32_t ax;                /* A / 8, Q31 (x -> u / 128) */
    int32_t c1, c2, c3, c4;    /* -KB G^3 / 128 .. -KB / 128, Q31 */
    int32_t g;                 /* G, Q31 */
};

struct flt_svf {
    int32_t ax, a1, a2;        /* h/4, -h(k+g)/4, -h/4, Q31 */
    int32_t g4;                /* g/4, Q31 */
    int32_t ob;                /* bpf k/16, peak 3k/16, Q31 */
};
enum { FSVF_LPF, FSVF_BPF, FSVF_HPF, FSVF_PEAK, FSVF_SCREAM };
#define FSVF_SH_SCREAM 5       /* L = 2^26 */

#define FLAD_SH_LADDER 3       /* L = 2^28 (sample * 4096: 2^24 sample * 256) */
#define FLAD_SH_ACID   4       /* L = 2^27: driven 2x harder */

/* C model (the reference; the PC build uses it) */
void flt_ladder_c(int32_t *t, uint32_t m, int32_t *st, const struct flt_lad *k, uint32_t *nz, int acid);
void flt_mix_c(const int32_t *t, int32_t *mix, uint32_t m, int stereo,
               int32_t gl, int32_t dgl, int32_t gr, int32_t dgr);
void flt_svf_c(int32_t *t, uint32_t m, int32_t *st, const struct flt_svf *k, int type);
typedef void (*flt_svf_fn)(int32_t *t, uint32_t m, int32_t *st, const struct flt_svf *k, int type);
extern flt_svf_fn flt_svf;

typedef void (*flt_ladder_fn)(int32_t *t, uint32_t m, int32_t *st, const struct flt_lad *k, uint32_t *nz, int acid);
typedef void (*flt_mix_fn)(const int32_t *t, int32_t *mix, uint32_t m, int stereo,
                           int32_t gl, int32_t dgl, int32_t gr, int32_t dgr);

/* in use; 0 = the old integer ladder (engine.c) / its output loop */
extern flt_ladder_fn flt_ladder;
extern flt_mix_fn flt_mix;

#if defined(__mcoldfire__)
void flt_ladder_emac(int32_t *t, uint32_t m, int32_t *st, const struct flt_lad *k, uint32_t *nz, int acid);
void flt_mix_emac(const int32_t *t, int32_t *mix, uint32_t m, int stereo,
                  int32_t gl, int32_t dgl, int32_t gr, int32_t dgr);
void flt_svf_emac(int32_t *t, uint32_t m, int32_t *st, const struct flt_svf *k, int type);
uint32_t flt_emac_probe(void);       /* 0x40000000 x 0x40000000 read back: 0x20000000 expected */
#endif

/* checks against the C model (random frames, coefficients, states):
 * returns the mismatching cases, 0 = bit-identical */
uint32_t flt_ladder_check(flt_ladder_fn f, uint32_t cases);
uint32_t flt_mix_check(flt_mix_fn f, uint32_t cases);
uint32_t flt_svf_check(flt_svf_fn f, uint32_t cases);

#endif
