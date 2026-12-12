/*
 * The JT-4000 SDK's sound building blocks (engines/sdk/src/dsp.c, jt_dsp.h)
 * in fixed point, for the engines ported from the SDK examples.  They run as
 * the SDK does: 32 kHz, mono; eng/xhost.c resamples to the DP-008EX's 44.1 kHz
 * and puts the JT-4000's analog filter after them.
 *
 * Numbers:
 *   signal         Q24: 1.0 = 1 << 24 (X1); headroom to 128
 *   coefficient    Q31 when |c| < 1 (C31(f)), Q28 when |c| < 8 (C28(f))
 *   phase          uint32_t, a whole cycle = 2^32 (the SDK's 0..1)
 * Multiplies go through the EMAC in signed fractional mode (MACSR 0x20, set
 * by xhost around the render): m31(a, b) = floor(a b / 2^31) in two
 * instructions.  On the PC the same in 64-bit C.
 */
#ifndef XDSP_H
#define XDSP_H

#include <stdint.h>
#include "dsplib.h"

#define XD_RATE   32000
#define X1        (1 << 24)
#define XF(f)     ((int32_t)((f) * 16777216.0 + ((f) < 0 ? -0.5 : 0.5)))        /* float -> Q24 (constants) */
#define C31(f)    ((int32_t)((f) >= 1.0 ? 2147483647.0 : (f) * 2147483648.0 + ((f) < 0 ? -0.5 : 0.5)))
#define C28(f)    ((int32_t)((f) * 268435456.0 + ((f) < 0 ? -0.5 : 0.5)))
#define C30(f)    ((int32_t)((f) * 1073741824.0 + ((f) < 0 ? -0.5 : 0.5)))
#define PH(f)     ((uint32_t)((f) * 4294967296.0))                                 /* 0..1 -> phase */

#ifdef __mcoldfire__
#define XD_CODE   __attribute__((section(".sram.text"), noinline))
#define XD_DATA   __attribute__((section(".sram.data"), aligned(4)))
#define XD_INLINE static inline __attribute__((always_inline))
/* the engine's own hot code / data: SRAM0, loaded when the engine starts
 * (tools/mkld.py: one engine's at a time) */
#define XO_CODE   __attribute__((section(".ovl.text"), noinline))
#define XO_DATA   __attribute__((section(".ovl.data"), aligned(4)))
XD_INLINE int32_t m31(int32_t a, int32_t b)
{
    int32_t r;
    __asm__("mac.l %1,%2,%%acc0\n\tmovclr.l %%acc0,%0" : "=d"(r) : "r"(a), "r"(b));
    return r;
}
XD_INLINE int32_t m31_2(int32_t a, int32_t b, int32_t c, int32_t d)   /* a b + c d, one accumulator */
{
    int32_t r;
    __asm__("mac.l %1,%2,%%acc0\n\tmac.l %3,%4,%%acc0\n\tmovclr.l %%acc0,%0" : "=d"(r) : "r"(a), "r"(b), "r"(c), "r"(d));
    return r;
}
XD_INLINE int32_t m31_3(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f)   /* a b + c d + e f */
{
    int32_t r;
    __asm__("mac.l %1,%2,%%acc0\n\tmac.l %3,%4,%%acc0\n\tmac.l %5,%6,%%acc0\n\tmovclr.l %%acc0,%0"
            : "=d"(r) : "r"(a), "r"(b), "r"(c), "r"(d), "r"(e), "r"(f));
    return r;
}
XD_INLINE int32_t m31_5(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f,
                        int32_t g, int32_t h, int32_t i, int32_t j)   /* five products, one accumulator */
{
    int32_t r;
    __asm__("mac.l %1,%2,%%acc0\n\tmac.l %3,%4,%%acc0\n\tmac.l %5,%6,%%acc0\n\tmac.l %7,%8,%%acc0\n\t"
            "mac.l %9,%10,%%acc0\n\tmovclr.l %%acc0,%0"
            : "=d"(r) : "r"(a), "r"(b), "r"(c), "r"(d), "r"(e), "r"(f), "r"(g), "r"(h), "r"(i), "r"(j));
    return r;
}
XD_INLINE uint32_t xd_macsr_set(uint32_t v)   /* MACSR = v, the old one back */
{
    uint32_t old;
    __asm__ volatile("move.l %%macsr,%0\n\tmove.l %1,%%macsr" : "=&d"(old) : "d"(v));
    return old;
}
XD_INLINE void xd_macsr_put(uint32_t v) { __asm__ volatile("move.l %0,%%macsr" :: "d"(v)); }
#else
#define XD_CODE
#define XD_DATA
#define XO_CODE
#define XO_DATA
#define XD_INLINE static inline
XD_INLINE int32_t m31(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 31); }
XD_INLINE int32_t m31_2(int32_t a, int32_t b, int32_t c, int32_t d) { return (int32_t)(((int64_t)a * b + (int64_t)c * d) >> 31); }
XD_INLINE int32_t m31_3(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f)
{
    return (int32_t)(((int64_t)a * b + (int64_t)c * d + (int64_t)e * f) >> 31);
}
XD_INLINE int32_t m31_5(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f,
                        int32_t g, int32_t h, int32_t i, int32_t j)
{
    return (int32_t)(((int64_t)a * b + (int64_t)c * d + (int64_t)e * f + (int64_t)g * h + (int64_t)i * j) >> 31);
}
XD_INLINE uint32_t xd_macsr_set(uint32_t v) { (void)v; return 0; }
XD_INLINE void xd_macsr_put(uint32_t v) { (void)v; }
#endif

XD_INLINE int32_t m28(int32_t a, int32_t c28) { return m31(a, c28) * 8; }     /* a x (c / 2^28) */
XD_INLINE int32_t mx(int32_t a, int32_t b)                                     /* Q24 x Q24 */
{
    return (b < X1 && b > -X1) ? m31(a, b * 128) : m31(a, b) * 128;
}
XD_INLINE int32_t xclamp(int32_t x, int32_t lo, int32_t hi) { return x < lo ? lo : x > hi ? hi : x; }
XD_INLINE int32_t xabs(int32_t x) { return x < 0 ? -x : x; }

/* ---- maths ---- */
int32_t  xd_exp2(int32_t x);                /* 2^x: x Q24 (|x| <= 7), result Q24 (saturates) */
uint32_t xd_exp2u(int32_t x16, int q);      /* 2^(x / 65536) in Q q, saturating */
uint32_t xd_note_inc(int32_t note);         /* MIDI note (Q24, fractions allowed) -> phase step at 32 kHz */
uint32_t xd_hz_inc(int32_t hz);             /* Hz (Q16) -> phase step at 32 kHz */
int32_t  xd_note_hz(int32_t note);          /* MIDI note Q24 -> Hz Q16 (as jt_note_hz) */
uint32_t xd_fall(int32_t sec);              /* per-sample factor Q31: 60 dB in sec (Q24) seconds */
uint32_t xd_fall_n(int32_t smp8);           /* the same in that many samples (Q8) */
int32_t  xd_glide(int32_t ms_q8);           /* the SDK envelope's 1 / (1 + ms SR / 3000), Q31 */
int32_t  xd_div(int32_t a, int32_t b, int q);   /* a / b in Q q (|result| < 2^31) */
int32_t  xd_sqrt(int32_t x);                /* Q24 -> Q24 */
int32_t  xd_sqrtq(int32_t x, int q);        /* Q q -> Q q (q even) */

XD_INLINE int32_t xd_sin(uint32_t ph)       /* jt_sin: the SDK's parabola, Q24 */
{
    int32_t x = (int32_t)(ph ^ 0x80000000u) >> 7;              /* 2 ph - 1, Q24 */
    int32_t ax = xabs(x), y = mx(x, X1 - ax) * 4, ay = xabs(y);
    y = mx(mx(y, ay) - y, XF(0.225)) + y;
    return -y;
}

extern uint32_t xd_seed;                    /* jt_rand's state (0x1234ABCD at power on) */
XD_INLINE int32_t xd_rand(void)             /* -1..1, Q24: the same sequence as jt_rand */
{
    uint32_t s = xd_seed;
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    xd_seed = s;
    return (int32_t)s >> 7;
}
XD_INLINE int32_t xd_rand31(void) { xd_rand(); return (int32_t)xd_seed; }   /* the same, Q31 */

XD_INLINE int32_t xd_softclip(int32_t x)    /* x (1.5 - 0.5 x^2), within -1..1 */
{
    if (x >= X1) return X1;
    if (x <= -X1) return -X1;
    return mx(x, XF(1.5) - mx(x, x) / 2);
}

/* ---- oscillator (jt_osc_t): saw and square band-limited ---- */
enum { XW_SAW, XW_SQUARE, XW_TRIANGLE, XW_SINE, XW_NOISE };
struct xd_osc { uint32_t ph, inc; uint8_t wave; };
int32_t xd_osc_next(struct xd_osc *o);
void xd_osc_block(struct xd_osc *o, int32_t *out, int n, int add);   /* n of them, into out (add: onto it) */

/* ---- envelope (jt_env_t): level Q30 ---- */
struct xd_env { int32_t a, d, s, r, level; uint8_t stage; };   /* a d r Q31, s Q30 */
void xd_env_set(struct xd_env *e, int32_t attack_ms_q8, int32_t decay_ms_q8, int32_t sustain_q24, int32_t release_ms_q8);
XD_INLINE void xd_env_gate(struct xd_env *e, int on) { if (on) e->stage = 1; else if (e->stage) e->stage = 3; }
XD_INLINE int32_t xd_env_next(struct xd_env *e)   /* Q24 */
{
    switch (e->stage) {
    case 1:
        e->level += m31(((int32_t)(1.2 * (1 << 30))) - e->level, e->a);
        if (e->level >= (1 << 30)) { e->level = 1 << 30; e->stage = 2; }
        break;
    case 2:
        e->level += m31(e->s - e->level, e->d);
        break;
    case 3:
        e->level -= m31(e->level, e->r);
        if (e->level < (int32_t)(0.0003 * (1 << 30))) { e->level = 0; e->stage = 0; }
        break;
    }
    return e->level >> 6;
}

/* ---- LFO (jt_lfo_t) ---- */
enum { XL_SINE, XL_TRIANGLE, XL_SQUARE, XL_RANDOM };
struct xd_lfo { uint32_t ph, inc; int32_t held; uint8_t wave; };
int32_t xd_lfo_next(struct xd_lfo *l);      /* -1..1, Q24 */

/* ---- state-variable filter (jt_svf_t) ---- */
struct xd_svf { int32_t a1, a2, a3, k, s1, s2, low, band, high; };   /* a Q31, k Q28, the rest Q24 */
void xd_svf_set(struct xd_svf *f, int32_t hz, int32_t reso);         /* hz Q24 (as at 32 kHz), reso Q24 0..1 */
XD_INLINE int32_t xd_svf_next(struct xd_svf *f, int32_t x)
{
    int32_t v3 = x - f->s2;
    int32_t v1 = m31(f->s1, f->a1) + m31(v3, f->a2);
    int32_t v2 = f->s2 + m31(f->s1, f->a2) + m31(v3, f->a3);
    f->s1 = 2 * v1 - f->s1;
    f->s2 = 2 * v2 - f->s2;
    f->low = v2;
    f->band = v1;
    f->high = x - m28(v1, f->k) - v2;
    return v2;
}

/* ---- tape (jt_tape_t): int16 samples ---- */
struct xd_tape { int16_t *buf; uint32_t mask, w; };
void xd_tape_init(struct xd_tape *t, int16_t *buf, uint32_t size);
XD_INLINE int16_t xd_i16(int32_t x)         /* Q24 -> int16 as the SDK's to_i16 (x 32767, clamped) */
{
    x = m31(x, 32767 << 7);                  /* x 32767 / 2^24 */
    return (int16_t)(x > 32767 ? 32767 : x < -32767 ? -32767 : x);
}
XD_INLINE void xd_tape_write(struct xd_tape *t, int32_t x) { t->buf[t->w] = xd_i16(x); t->w = (t->w + 1) & t->mask; }
int32_t xd_tape_read(const struct xd_tape *t, int32_t delay_q16);    /* samples back, Q16 */

/* ---- grains (jt_grains_t) ---- */
#define XD_GRAINS 4
struct xd_grains {
    struct { int32_t delay, age, len; uint32_t ph, inc; } g[XD_GRAINS];   /* Q16 samples; len 0 = free;
                                                         * ph = age / len x 2^31 (inc: a step, no divide each sample) */
    int32_t size, pitch, spread;                         /* Q16 samples, ratio Q16, Q16 samples */
    int32_t wait;
};
int32_t xd_grains_next(struct xd_grains *c, const struct xd_tape *t);

/* ---- reverb (jt_reverb_t): one, its lines are static as the SDK's ---- */
struct xd_reverb { int32_t decay, damp, lp[4]; uint32_t lfo; uint16_t w[6]; };   /* decay, damp Q24 */
int32_t xd_reverb_next(struct xd_reverb *r, int32_t x);

/* ---- gate (jt_gate_t) ---- */
enum { XG_FLAT, XG_NONLIN, XG_REVERSE };
struct xd_gate {
    int32_t hold, release, depth, threshold;   /* seconds Q24, seconds Q24, Q24, Q24 */
    uint8_t shape;
    int32_t env, follow, timer, fall, step;    /* Q24 (fall Q31) */
};
void xd_gate_set(struct xd_gate *g, int rate);   /* rate: the calls a second (32000, 16000) */
XD_INLINE void xd_gate_trigger(struct xd_gate *g) { g->timer = X1; }
int32_t xd_gate_next(struct xd_gate *g, int32_t key, int32_t x);

/* ---- the JT-4000's analog filter: what jt_filter() sets (0..1000 each) ---- */
void xd_filter(int cutoff, int resonance);

/* The analog filter's model: the SDK simulator's stand-in (sdk/host/host.c
 * analog()), four TPT one-poles with the resonance fed back around them and
 * a soft clip at the input.  Only for the engines whose own cutoff /
 * resonance it is (eng/xhost.c; the others run dry, xsdk.dry).
 * xd_ana_set once a block (cut / res -> coefficients, the cutoff smoothed
 * as the SDK's control voltage), then xd_ana_next a sample on a state of
 * the caller's (z[4], Q24).  Both need the EMAC in fractional mode (MACSR
 * 0x20).
 *
 * The cheap form of the same equations: the SDK's
 *   back = (1 - G) (G^3 z0 + G^2 z1 + G z2 + z3)
 *   u    = clip((x (1 + 0.4 k) - k back) / (1 + k G^4))
 * is, with the block's coefficients folded in,
 *   u    = clip(a x + d0 z0 + d1 z1 + d2 z2 + d3 z3)
 * a = (1 + 0.4 k) n, di = -k n (1 - G) G^(3-i), n = 1 / (1 + k G^4):
 * five products in one accumulator (was eight in four, then the norm). */
struct xd_ana {
    volatile int16_t cut, res;              /* 0..1000: jt_filter's */
    int32_t kx;                             /* pi / rate: Hz (Q16) -> pi hz / rate (Q28), Q31 */
    int32_t smooth;                         /* the cutoff's smoothing, a block (Q31) */
    int32_t g_now, G;                       /* Q31: G = g / (1 + g) */
    int32_t a, d[4];                        /* Q28 (above) */
};
void xd_ana_init(struct xd_ana *a, uint32_t rate, int32_t smooth_q31);   /* open (cut 1000, res 0), state not included */
void xd_ana_set(struct xd_ana *a);
XD_INLINE int32_t xd_ana_next(const struct xd_ana *a, int32_t *z, int32_t x)   /* Q24 */
{
    int32_t u, v, x2;
    int s;
    u = m31_5(x, a->a, z[0], a->d[0], z[1], a->d[1], z[2], a->d[2], z[3], a->d[3]) * 8;
    if (u >= X1) u = X1;                                         /* xd_softclip: x (1.5 - 0.5 x^2) */
    else if (u <= -X1) u = -X1;
    else {
        x2 = m31(u, u * 128);                                    /* Q24, < 1 */
        u = m31(u, (XF(1.5) - x2 / 2) * 64) * 2;                 /* (1..1.5) Q30 */
    }
    for (s = 0; s < 4; s++) {
        v = m31(u - z[s], a->G);
        u = v + z[s];
        z[s] = u + v;
    }
    return u;
}

#endif
