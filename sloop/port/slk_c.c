/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP on the DP-008EX: the C forms of port/slk.h's loops: the models (the core's own arithmetic, 64-bit
 * products: the reference, and the PC build) and the integer forms (the same words from 32-bit pieces: the
 * fallback when the chip's EMAC disagrees).  No 64-bit type outside the models.
 */
#include <stdint.h>
#include "slk.h"

static inline int32_t slk_sin(const int16_t *sine, int32_t ph)    /* fm6_core.c fm6_sin */
{
    const int16_t *s = &sine[((uint32_t)ph >> 14) & 1023u];
    return s[0] + (((s[1] - s[0]) * (int32_t)(ph & 0x3FFF)) >> 14);
}

/* floor(s * g / 2^15), s a Q15 sample, g any: g = gh 2^16 + gl, s gl fits 32 bits; the sum wraps as the model's cast */
static inline int32_t slk_mq15(int32_t s, int32_t g)
{
    int32_t gh = g >> 16, gl = g & 0xFFFF;
    return (int32_t)((uint32_t)(s * gh) * 2u + (uint32_t)((s * gl) >> 15));
}
/* floor(x * a / 2^26), |x| < 2^29, |a| < 2^16: x = xh 2^15 + xl, xl a fits 32 bits */
static inline int32_t slk_mq26(int32_t x, int32_t a)
{
    int32_t xh = x >> 15, xl = x & 0x7FFF;
    return (xh * a + ((xl * a) >> 15)) >> 11;
}

/* ---- the models */
static void slk_op_model(slk_op_t *k)
{
    int32_t ph = k->phase, g = k->g, i;
    for (i = 0; i < SLK_N; i++) {
        g += k->dg;
        { int32_t y = (int32_t)(((int64_t)slk_sin(k->sine, (int32_t)((uint32_t)ph + (uint32_t)k->in[i])) * g) >> 15); k->out[i] = k->add ? k->out[i] + y : y; }
        ph = (int32_t)((uint32_t)ph + (uint32_t)k->freq);
    }
}
static void slk_op0_model(slk_op_t *k)
{
    int32_t ph = k->phase, g = k->g, i;
    for (i = 0; i < SLK_N; i++) {
        g += k->dg;
        { int32_t y = (int32_t)(((int64_t)slk_sin(k->sine, ph) * g) >> 15); k->out[i] = k->add ? k->out[i] + y : y; }
        ph = (int32_t)((uint32_t)ph + (uint32_t)k->freq);
    }
}
static void slk_fb_model(slk_op_t *k)
{
    int32_t ph = k->phase, g = k->g, y0 = k->y0, y = k->y, i;
    for (i = 0; i < SLK_N; i++) {
        int32_t s = (y0 + y) >> k->sh;
        g += k->dg;
        y0 = y;
        y = (int32_t)(((int64_t)slk_sin(k->sine, (int32_t)((uint32_t)ph + (uint32_t)s)) * g) >> 15);
        k->out[i] = k->add ? k->out[i] + y : y;
        ph = (int32_t)((uint32_t)ph + (uint32_t)k->freq);
    }
    k->y0 = y0;
    k->y = y;
}
static void slk_vout_model(slk_vo_t *k)
{
    int32_t dc = k->dc, a = k->a, i;
    for (i = 0; i < SLK_N; i++) {
        int32_t x = k->bus[i] - dc;
        dc += x >> 10;
        a += k->da;
        k->out[i] += (int32_t)(((int64_t)x * a) >> 26);
    }
    k->dc = dc;
}

/* ---- the integer forms */
static void slk_op_int(slk_op_t *k)
{
    int32_t ph = k->phase, g = k->g, i;
    for (i = 0; i < SLK_N; i++) {
        g += k->dg;
        { int32_t y = slk_mq15(slk_sin(k->sine, (int32_t)((uint32_t)ph + (uint32_t)k->in[i])), g); k->out[i] = k->add ? k->out[i] + y : y; }
        ph = (int32_t)((uint32_t)ph + (uint32_t)k->freq);
    }
}
static void slk_op0_int(slk_op_t *k)
{
    int32_t ph = k->phase, g = k->g, i;
    for (i = 0; i < SLK_N; i++) {
        g += k->dg;
        { int32_t y = slk_mq15(slk_sin(k->sine, ph), g); k->out[i] = k->add ? k->out[i] + y : y; }
        ph = (int32_t)((uint32_t)ph + (uint32_t)k->freq);
    }
}
static void slk_fb_int(slk_op_t *k)
{
    int32_t ph = k->phase, g = k->g, y0 = k->y0, y = k->y, i;
    for (i = 0; i < SLK_N; i++) {
        int32_t s = (y0 + y) >> k->sh;
        g += k->dg;
        y0 = y;
        y = slk_mq15(slk_sin(k->sine, (int32_t)((uint32_t)ph + (uint32_t)s)), g);
        k->out[i] = k->add ? k->out[i] + y : y;
        ph = (int32_t)((uint32_t)ph + (uint32_t)k->freq);
    }
    k->y0 = y0;
    k->y = y;
}
static void slk_vout_int(slk_vo_t *k)
{
    int32_t dc = k->dc, a = k->a, i;
    for (i = 0; i < SLK_N; i++) {
        int32_t x = k->bus[i] - dc;
        dc += x >> 10;
        a += k->da;
        k->out[i] += slk_mq26(x, a);
    }
    k->dc = dc;
}

/* ---- SAMPLE (eng_sample.c sample_next, sample_render's loop): 32-bit only, the model is the integer form too */
static inline int32_t slk_smp_next(slk_smp_t *k)
{
    uint32_t pos = k->pos, b = k->data[pos >> 1];
    uint32_t code = (pos & 1u) ? (b >> 4) : (b & 15u);
    int32_t step = k->steps[(uint32_t)k->idx <= 88u ? k->idx : 88], vd = step >> 3, p, x;
    if (code & 4u)
        vd += step;
    if (code & 2u)
        vd += step >> 1;
    if (code & 1u)
        vd += step >> 2;
    p = k->pred + ((code & 8u) ? -vd : vd);
    k->pred = p < -32768 ? -32768 : p > 32767 ? 32767 : p;
    x = k->idx + k->idxt[code & 7u];
    k->idx = x < 0 ? 0 : x > 88 ? 88 : x;
    pos++;
    if (pos > k->le && k->loop) {
        pos = k->ls;
        k->pred = k->zpred;
        k->idx = k->zidx;
    }
    k->pos = pos;
    return k->pred;
}
static inline int32_t slk_softclip(const int16_t *t, int32_t x)   /* dsp.c softclip */
{
    int32_t a = x < 0 ? -x : x, i = a >> 8, y;
    if (i >= 256)
        y = t[256];
    else
        y = t[i] + (((t[i + 1] - t[i]) * (a & 255)) >> 8);
    return x < 0 ? -y : y;
}
static void slk_smp_model(slk_smp_t *k)
{
    uint32_t i, frac = k->frac;
    int32_t s2 = k->s2, s3 = k->s3, lpz = k->lpz;
    for (i = 0; i < k->n; i++) {
        int32_t s, x, amp;
        frac += k->stepq;
        while (frac >= 65536u) {
            frac -= 65536u;
            s2 = s3;
            if (k->pos >= k->zn) {                    /* one-shot reached its end */
                k->ended = 1;
                s3 = 0;
                break;
            }
            s3 = slk_smp_next(k);
        }
        s = s2 + (((s3 - s2) * (int32_t)(frac >> 1)) >> 15);
        if (k->sh)
            s = (s >> k->sh) << k->sh;
        if (k->drv)
            s = slk_softclip(k->tanh, s + (((s >> 2) * k->drv) >> 11));
        lpz += (((s - lpz) * k->lp) >> 15);
        x = k->damp * (int32_t)i;
        amp = k->amp0 + ((x + ((x >> 31) & 31)) >> 5);   /* dsp.c amp_at (CTL 32) */
        k->out[i] += ((((lpz * amp) >> 15) * 24000) >> 15) << 1;   /* (VOICE_FS) */
        if (k->ended)
            break;
    }
    k->frac = frac, k->s2 = s2, k->s3 = s3, k->lpz = lpz;
}

const slk_fns_t slk_models = {slk_op_model, slk_op0_model, slk_fb_model, slk_vout_model, slk_smp_model};
const slk_fns_t slk_ints = {slk_op_int, slk_op0_int, slk_fb_int, slk_vout_int, slk_smp_model};
