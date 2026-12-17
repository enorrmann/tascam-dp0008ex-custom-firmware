/* SPDX-License-Identifier: MIT
 * ECHOFIELD DP-008EX: the per-sample stages of the effects chain and of
 * ef_post.  Each one is a C model here (the PC build, the fallback, the
 * reference) and two ColdFire loops that must give the same words: the
 * integer one (core/fx_cf.S) and the EMAC one (core/fx_emac.S, used when
 * the unit's boot check passes: fxk_check.c).  tools/bench/fx_check.sh
 * compares both in qemu, the EMAC one on the EMAC model (emacsim).
 * Every product here fits 32 bits or is split (fxk_mq15): the EMAC
 * computes the full product, so a wrapping one would differ.
 *
 * Per 64-frame block of ef_render (engine.c), in place on the bus:
 *   fxk_in    the play gain ramp, the DC blocker, the tape line written
 *   fxk_tape  the tape read (wow / flutter delay), saturation, tone, wear, mix
 *   fxk_hiss  the tape hiss
 *   fxk_t     the bus into the filter's frames (dsplib's EMAC SVF)
 *   fxk_out   the drive, then the send and the dry (width, level) out
 * and fxk_post: ef_post's loop (automatic gain, DC, limiter, clip, level)
 * when neither LISTEN nor RESAMPLE runs.
 */
#ifndef FXK_H
#define FXK_H
#include <stdint.h>
#include "efrate.h"

#define FXK_TAPE_LEN 1024u                /* tape line, frames: reads up to 424 back (848 at 44.1 kHz), a block written first */
#define FXK_TAPE_MASK8 ((FXK_TAPE_LEN - 1u) << 3)

struct fxk {                              /* fx_cf.S: FK_* (keep the offsets in step) */
    int32_t *L, *R;                       /*   0   4  the bus, Q15, in place */
    uint32_t m;                           /*   8      frames (> 0) */
    int32_t gg, dgg;                      /*  12  16  play gain ramp, Q14 (0 .. 16384) */
    int32_t dcx[2], dcy[2];               /*  20  28  DC blocker: input, output Q23 */
    int32_t *tb;                          /*  36      tape line, frames L R */
    uint32_t tw;                          /*  40      its write position, bytes (8 a frame) */
    const int32_t *rp;                    /*  44      tape read position per frame, Q8 frames (mod the line) */
    const int32_t *agv;                   /*  48      wear gain per frame, Q15 1 .. 32768; 0: no wear */
    int32_t sat12, satn14, tone_a, mixw;  /*  52  56  60  64 */
    int32_t lpz[2];                       /*  68  72  tape tone one-poles */
    int32_t hiss;                         /*  76 */
    int32_t hz[2];                        /*  80  84  hiss one-poles */
    uint32_t hrng;                        /*  88      hiss noise (LCG) */
    int32_t *t;                           /*  92      the filter's frames L R, sample * 256 */
    int32_t *lr, *send;                   /*  96 100  out, 24-bit stereo */
    int32_t drive12, driven, dry, width, master;   /* 104 108 112 116 120 */
};

struct fxkp {                             /* fx_cf.S: FP_* */
    int32_t *lr;                          /*   0      the whole mix, 24-bit stereo, in place */
    uint32_t n;                           /*   4 */
    int32_t agc, agt;                     /*   8  12  automatic gain now / target, Q20 */
    uint32_t sumsq;                       /*  16      += its measure */
    int32_t dx[2], dy[2];                 /*  20  28  DC: input, output Q23 */
    int32_t lim;                          /*  36      limiter gain, Q24 */
    int32_t pk;                           /*  40      peak out, Q15 */
    int32_t limiting;                     /*  44      set to 1 when the limiter acts */
    int32_t gain;                         /*  48      output level, Q15 <= 32440 */
};

#define FXI static inline __attribute__((always_inline))
FXI int32_t fxk_mq15(int32_t x, int32_t g) { return (x >> 15) * g + (((x & 0x7fff) * g) >> 15); }   /* g 0..32768 */
FXI int32_t fxk_mq16(int32_t x, int32_t g) { return (x >> 16) * g + (((x & 0xffff) * g) >> 16); }   /* g 0..32767 */
FXI int32_t fxk_clamp(int32_t x, int32_t lo, int32_t hi) { return x < lo ? lo : x > hi ? hi : x; }
FXI int32_t fxk_abs(int32_t x) { return x < 0 ? -x : x; }
/* soft clip x - 4/27 x^3 on +-1.5, +-1 beyond, Q15 (engine.c tanhq) */
FXI int32_t fxk_tanh(int32_t x)
{
    int32_t x2;
    if (x >= 49152) return 32768;
    if (x <= -49152) return -32768;
    x2 = ((x >> 1) * (x >> 1)) >> 13;
    return x - (((x2 * 4855) >> 15) * x >> 15);
}

static __attribute__((unused)) void fxk_in_c(struct fxk *p)
{
    int32_t *L = p->L, *R = p->R, gg = p->gg;
    uint32_t i, w = p->tw;
    for (i = 0; i < p->m; i++, gg += p->dgg) {
        int32_t l = fxk_clamp(fxk_mq15(L[i], gg) * 2, -131071, 131071);
        int32_t r = fxk_clamp(fxk_mq15(R[i], gg) * 2, -131071, 131071);
        p->dcy[0] = (int32_t)((uint32_t)(l - p->dcx[0]) << 8) + p->dcy[0] - fxk_mq16(p->dcy[0], FXK_DC_IN);
        p->dcx[0] = l;
        p->dcy[1] = (int32_t)((uint32_t)(r - p->dcx[1]) << 8) + p->dcy[1] - fxk_mq16(p->dcy[1], FXK_DC_IN);
        p->dcx[1] = r;
        l = p->dcy[0] >> 8;
        r = p->dcy[1] >> 8;
        p->tb[w >> 2] = l;
        p->tb[(w >> 2) + 1] = r;
        w = (w + 8u) & FXK_TAPE_MASK8;
        L[i] = l;
        R[i] = r;
    }
    p->gg = gg;
    p->tw = w;
}

static __attribute__((unused)) void fxk_tape_c(struct fxk *p)
{
    int32_t *X[2] = { p->L, p->R };
    uint32_t i, ch;
    for (i = 0; i < p->m; i++) {
        uint32_t rp = (uint32_t)p->rp[i], i0 = (rp >> 5) & FXK_TAPE_MASK8, i1 = (i0 + 8u) & FXK_TAPE_MASK8;
        int32_t fr = (int32_t)(rp & 255u);
        for (ch = 0; ch < 2; ch++) {
            int32_t a = p->tb[(i0 >> 2) + ch], b = p->tb[(i1 >> 2) + ch], tl;
            tl = a + (((b - a) * fr) >> 8);
            tl = (fxk_tanh((fxk_clamp(tl, -65536, 65536) * p->sat12) >> 12) * p->satn14) >> 14;
            p->lpz[ch] += fxk_mq15(tl - p->lpz[ch], p->tone_a);   /* the product needs 33 bits at the extremes */
            tl = p->lpz[ch];
            if (p->agv)
                tl = fxk_mq15(tl, p->agv[i]);
            X[ch][i] += fxk_mq15(tl - X[ch][i], p->mixw);
        }
    }
}

static __attribute__((unused)) void fxk_hiss_c(struct fxk *p)
{
    int32_t *X[2] = { p->L, p->R };
    uint32_t i, ch;
    for (i = 0; i < p->m; i++)
        for (ch = 0; ch < 2; ch++) {
            p->hrng = p->hrng * 1664525u + 1013904223u;
            p->hz[ch] += ((((int32_t)p->hrng >> 16) - p->hz[ch]) * FXK_HISS_A) >> 15;
            X[ch][i] += (p->hz[ch] * p->hiss) >> 15;
        }
}

static __attribute__((unused)) void fxk_t_c(struct fxk *p)
{
    uint32_t i;
    for (i = 0; i < p->m; i++) {
        p->t[2 * i] = fxk_clamp(p->L[i], -49152, 49152) * 256;
        p->t[2 * i + 1] = fxk_clamp(p->R[i], -49152, 49152) * 256;
    }
}

/* drive: 0 = none (the filter bypassed: the bus straight); send 0 = none (dry at unity) */
static __attribute__((unused)) void fxk_out_c(struct fxk *p, int drive)
{
    uint32_t i, ch;
    for (i = 0; i < p->m; i++) {
        int32_t v[2], m, sd;
        for (ch = 0; ch < 2; ch++) {
            int32_t x;
            if (drive) {
                x = fxk_clamp(p->t[2 * i + ch] >> 6, -65536, 65536);
                x = fxk_mq15(fxk_tanh((x * p->drive12) >> 12), p->driven);
            } else
                x = (ch ? p->R : p->L)[i];
            x = fxk_clamp(x, -65535, 65535);
            if (p->send) {
                p->send[2 * i + ch] = fxk_clamp(fxk_mq15(x, p->master), -32767, 32767) * 256;
                x = fxk_mq15(x, p->dry);
            }
            v[ch] = x;
        }
        m = (v[0] + v[1]) >> 1;
        sd = fxk_mq15((v[0] - v[1]) >> 1, p->width) * 2;
        p->lr[2 * i] = fxk_mq15(m + sd, p->master) * 512;
        p->lr[2 * i + 1] = fxk_mq15(m - sd, p->master) * 512;
    }
}

static __attribute__((unused)) void fxk_post_c(struct fxkp *p)
{
    uint32_t i;
    int32_t *lr = p->lr;
    for (i = 0; i < p->n; i++) {
        int32_t v[2], pk = 0, nd, k, ch;
        uint32_t s = 0;
        p->agc += (p->agt - p->agc) >> FXK_AGC_SH;
        for (ch = 0; ch < 2; ch++) {
            int32_t x = (lr[2 * i + ch] + 128) >> 8, a = fxk_clamp(x >> 3, -8191, 8191);
            s += (uint32_t)(a * a);
            x = (fxk_clamp(x, -65535, 65535) * (p->agc >> 8)) >> 12;
            p->dy[ch] = (int32_t)((uint32_t)(x - p->dx[ch]) << 8) + p->dy[ch] - fxk_mq16(p->dy[ch], FXK_DC_OUT);
            p->dx[ch] = x;
            v[ch] = p->dy[ch] >> 8;
            if (fxk_abs(v[ch]) > pk) pk = fxk_abs(v[ch]);
        }
        p->sumsq += s >> 4;
        nd = pk > 29164 ? (int32_t)(((uint32_t)29164 << 15) / (uint32_t)pk) << 9 : 1 << 24;
        if (nd < p->lim) p->lim = nd;
        else p->lim += fxk_mq16((1 << 24) - p->lim, FXK_LIM_REL);
        if (p->lim < (1 << 24) - (1 << 14)) p->limiting = 1;
        for (ch = 0; ch < 2; ch++) {
            int32_t x = fxk_mq15(v[ch], p->lim >> 9);
            if (fxk_abs(x) > 29491) {
                k = 29491 + ((fxk_tanh(fxk_clamp((fxk_abs(x) - 29491) * 10, 0, 49152)) * 3277) >> 15);
                x = x > 0 ? k : -k;
            }
            x = fxk_clamp(x, -32767, 32767);
            if (fxk_abs(x) > p->pk) p->pk = fxk_abs(x);
            lr[2 * i + ch] = ((x * p->gain) >> 15) * 256;
        }
    }
}

/* a grain's run inside its cached block (engine.c render_grains): this C
 * model, grain_cf.S (integer) and grain_emac.S (EMAC) give the same words */
struct grun {
    const int16_t *c;
    int32_t *L, *R;
    uint32_t p;                           /* Q16 inside the block */
    int32_t inc, gl, gr, dgl, dgr;        /* inc < 0: reversed; gains Q14 */
    uint32_t m;
    int32_t z, ta;                        /* the colour's one-pole */
};
static __attribute__((unused)) void grain_run_c(struct grun *r, int tone)
{
    const int16_t *c = r->c;
    int32_t *L = r->L, *R = r->R, gl = r->gl, gr = r->gr, z = r->z;
    uint32_t p = r->p, m = r->m;
    do {
        uint32_t j = p >> 16;
        int32_t x = c[j] + ((((int32_t)c[j + 1u] - c[j]) * (int32_t)((p >> 8) & 255u)) >> 8);
        if (tone) {
            z += ((x - z) * r->ta) >> 14;
            x = tone == 1 ? z : x - z;
        }
        *L++ += (x * gl) >> 14;
        *R++ += (x * gr) >> 14;
        gl += r->dgl;
        gr += r->dgr;
        p += (uint32_t)r->inc;
    } while (--m);
    r->p = p;
    r->z = z;
}
/* one set of the loops, for fxk_check (core/fxk_check.c) */
struct fxk_fns {
    void (*in)(struct fxk *), (*tape)(struct fxk *), (*hiss)(struct fxk *), (*out)(struct fxk *);
    void (*post)(struct fxkp *);
    void (*grain[3])(struct grun *);
};
/* f against the C models: random blocks of each stage inside the engine's
 * ranges; bad[]: failed blocks of in, tape, hiss, out, post, grain */
void fxk_check(const struct fxk_fns *f, uint32_t blocks, uint32_t bad[6]);

#if defined(__mcoldfire__) && !defined(EF_FX_C)
void ef_fxk_in(struct fxk *p);
void ef_fxk_in_e(struct fxk *p);          /* fx_emac.S: the same on the EMAC */
void ef_fxk_tape_e(struct fxk *p);
void ef_fxk_hiss_e(struct fxk *p);
void ef_fxk_out_e(struct fxk *p);
void ef_fxk_post_e(struct fxkp *p);
void ef_fxk_tape(struct fxk *p);
void ef_fxk_hiss(struct fxk *p);
void ef_fxk_t(struct fxk *p);
void ef_fxk_out(struct fxk *p);           /* drive on, send on */
void ef_fxk_post(struct fxkp *p);
#define FXK_ASM 1
#endif

#endif
