/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP on the DP-008EX: the per-sample loops of SLOOP's core, on the EMAC (PORTING.md rules 2-3).
 *
 * Each loop has three forms, all giving the same words:
 *   the model    (slk_*_model, port/slk_c.h): the core's own C, with its 64-bit products; the PC build runs it
 *   the integer  (slk_*_int,   port/slk_c.h): the same in 32-bit pieces (exact), the fallback
 *   the EMAC     (slk_*_e,     port/slk_emac.S): fractional MAC, checked against the model in qemu
 *                (tools/emac/check.sh, on drum_machine/kernel/tools/emacsim) and on the chip at boot (slk_select,
 *                port/slk_check.c); used only if the chip agrees, else the integer form.
 * The core calls them through `slk` (port/plat.h SLK()).
 */
#ifndef SLK_H
#define SLK_H
#include <stdint.h>

#define SLK_N 32                 /* the block (CTL) */

/* an FM6 operator over a block (fm6_core.c, msfa FmCore): out[i] (+)= sin(phase + in[i]) * g >> 15, g += dg first,
 * phase += freq after; sin: SINE (1025 Q15 points, Q24 phase) interpolated.  fb: the operator with feedback
 * (in unused): s = (y0 + y) >> sh, y0 = y, y = the product */
typedef struct {
    int32_t *out;
    const int32_t *in;
    const int16_t *sine;
    int32_t phase, freq, g, dg;
    int32_t y0, y, sh;           /* (fb) */
    int32_t add;                 /* 1: out[i] += y; 0: out[i] = y (in may be out: each in[i] read before out[i]) */
} slk_op_t;

/* an FM6 voice into its part (eng_fm6.c fm6_render): x = bus[i] - dc, dc += x >> 10, a += da, out[i] += x * a >> 26 */
typedef struct {
    int32_t *out;
    const int32_t *bus;
    int32_t dc, a, da;
} slk_vo_t;

/* a SAMPLE voice over n samples (eng_sample.c sample_render): the IMA ADPCM decode at the zone's rate, the linear
 * interpolation, BITS, DRIVE (softclip), the one-pole tone and the level ramp into out */
typedef struct {
    int32_t *out;                /* 0 */
    const uint8_t *data;         /* 4: the zone's ADPCM (SMP_DATA + off) */
    const int16_t *steps;        /* 8: IMA_STEP */
    const int8_t *idxt;          /* 12: IMA_IDX */
    const int16_t *tanh;         /* 16: TANH_Q15 */
    uint32_t pos, frac, stepq;   /* 20 24 28 */
    int32_t pred, idx, s2, s3, lpz;   /* 32 36 40 44 48 */
    uint32_t zn, le, ls;         /* 52 56 60 */
    int32_t loop, zpred, zidx;   /* 64 68 72: loop 1 = back to ls past le */
    int32_t sh, drv, lp;         /* 76 80 84: drv = DRIVE x 150 (0 off) */
    int32_t amp0, damp;          /* 88 92: the level ramp over the block (amp_at) */
    uint32_t n;                  /* 96 */
    int32_t ended;               /* 100: a one-shot reached its end */
} slk_smp_t;

typedef struct {
    void (*op)(slk_op_t *k);     /* with in */
    void (*op0)(slk_op_t *k);    /* in = 0 */
    void (*fb)(slk_op_t *k);
    void (*vout)(slk_vo_t *k);
    void (*smp)(slk_smp_t *k);
} slk_fns_t;

extern slk_fns_t slk;
extern const slk_fns_t slk_models, slk_ints, slk_emac;
extern const char *slk_status;   /* "emac"; CHECK=1 builds: the check's line (the chip's probes) */

void slk_select(void);                                            /* boot: the EMAC forms; CHECK=1: checked */
void slk_check(const slk_fns_t *f, uint32_t runs, uint32_t bad[5]);   /* against the models (after slk_tables) */
void slk_tables(const int16_t *sine, const int16_t *steps, const int8_t *idxt, const int16_t *tanh);   /* the core's */

void slk_op_e(slk_op_t *k), slk_op0_e(slk_op_t *k), slk_fb_e(slk_op_t *k), slk_vout_e(slk_vo_t *k);
void slk_smp_e(slk_smp_t *k);
#endif
