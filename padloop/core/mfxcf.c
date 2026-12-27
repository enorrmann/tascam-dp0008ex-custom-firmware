/* PADLOOP: the effects of BUS 1 .. 4 and INPUT FX, and the side chain (mfxcf.h), the R24 version's DSP module "mfx"
 * written for the ColdFire: the same words (mfx_wire.h), the same algorithms, five instances of any of them.
 *
 * How it runs (PORTING.md):
 *   pieces     of PL_FXBLK frames (32): an algorithm reads its arguments, moves its filters and its LFO once a piece.
 *              Its code is in the SDRAM (PL_COOL): the loops fit the I-cache and go over four pieces a block, so the
 *              misses are paid once a block (rule 18); the filters are the kernel's EMAC loop, in SRAM
 *   data       the instances' state and the scratch blocks in SRAM; a delay line is int16 stereo in the SDRAM, moved by
 *              16-byte lines only (rule 25), written a piece at a time at an aligned place
 *   products   on the EMAC (cf_q31, cf_q31p, cf_q31x2, cf_q15); no 64-bit type (rule 17)
 *   memory     nothing is cleared: `age` counts the frames written since the effect started, a read from before gives
 *              zeros.  An effect whose lines are not there yet (pl_fx_mem, the UI task) plays dry
 */
#include <stddef.h>
#include <string.h>
#include "mfxcf.h"
#include "plrate.h"
#include "plsec.h"
#include "plmath.h"
#include "cfint.h"
#include "dsplib.h"
#include "fltemac.h"

typedef int32_t s32;
typedef uint32_t u32;
#define F       PL_FXBLK
#define FS1     0x800000                  /* full scale */
#define ONE     0x7fffffff
#define WARM    192u                      /* an effect's first frames, not heard: its filters settle */
#define BF      PL_COOL
#define K12_FLAT 5793                     /* the SVF's damping for a flat (Butterworth) response: sqrt 2, Q12 */
#define KHZ_INC ((u32)(1099511627776.0 / (1000.0 * PL_SR_HZ)))   /* 2^40 / (1000 SR): 1 mHz's phase step x 2^8 */
#define RVL     4096u                     /* a reverb line, frames (int16); eight, and four all-passes of RVA */
#define RVA     1024u
#define RV_BYTES ((8u * RVL + 4u * RVA) * 2u)

struct fxi {
    u32 w[MFX_NW];                        /* what runs */
    s32 fade;                             /* Q15: 0 dry .. 32768 the effect */
    s32 dry, wet;                         /* the gains now, Q12 */
    u32 up, wp, age;                      /* it runs; the lines' write frame; frames written */
    u32 mask;                             /* its stereo line's frames - 1 */
    int16_t *ln, *rv;                     /* the stereo line; the reverb's (or the algorithm's own) memory */
    u32 ph;                               /* a free LFO */
    s32 a[6];                             /* the arguments */
    s32 f[6][4];                          /* filter states: L, R */
    s32 s[44];                            /* the algorithm's own, from zero */
};
#if PL_SR_HZ == 22050                     /* (SRAM1's low 28 KB: the importer's window is longer there; its top has room) */
#define FX_MEM PL_S1H
#else
#define FX_MEM PL_S1
#endif
static struct fxi FX[MFX_NI] FX_MEM;
static struct { void *mem; u32 bytes; } fm[MFX_NI];   /* (the UI task's) */
uint32_t mfxr_w[MFX_NP] PL_FAST;
volatile uint8_t mfxr_act PL_FAST;
#ifndef MFXR_SECOND                       /* (a second copy of this file in a build: LOOPER's freeze, core/insoff.c) */
int16_t pl_sintab[1025] PL_S1;            /* dsp_sin_tab, in SRAM1 (plmath.h) */
#endif
static s32 *scr PL_FAST;                  /* the scratch: T(0) .. T(5), then the lines' stage */
static u32 rnd_s PL_FAST = 0x1234567u;
static u32 binc PL_FAST, binc_fpt PL_FAST;   /* the beat's step a frame (2^32 = 48 quarter notes), of that tempo */
static struct { s32 env, g; } sc PL_FAST;

#define T(k)   (scr + (k) * 2 * (int)F)   /* a stereo block of F frames.  0..3 an algorithm's; 4 the dry sound; 5 a helper's */
#define LS     ((int16_t *)(void *)(scr + 6 * 2 * F))   /* 544 bytes: 136 stereo frames */
_Static_assert(6u * 2u * PL_FXBLK * 4u + 544u <= MFXR_SCRATCH && PL_FXBLK == 32u, "the scratch");

/* ------------------------------------------------------------------ arithmetic */
#define mul(a, b) cf_q31((a), (b))
INL s32 lim(s32 x, s32 lo, s32 hi) { return x < lo ? lo : x > hi ? hi : x; }
INL s32 iab(s32 x) { return x < 0 ? -x : x; }
INL s32 sat16(s32 x) { return (u32)(x + 32768) > 65535u ? (x < 0 ? -32768 : 32767) : x; }
INL s32 tri(u32 ph) { return (s32)(ph < 0x80000000u ? ph : ~ph); }     /* 0 .. ONE .. 0 */
INL u32 rnd(void) { return rnd_s = rnd_s * 1664525u + 1013904223u; }

/* 2^(o / 65536) in Q16, o < 15 octaves */
static BF u32 ex2(s32 o)
{
    s32 i = o >> 16, sh = 15 - i;
    u32 m = dsp_exp2_frac((u32)o & 0xffffu);   /* 2^31 .. 2^32 */
    return sh >= 32 ? 0 : sh >= 0 ? m >> sh : 0xffffffffu;
}
#define db(d10) ex2((d10) * 1088)              /* dB x 10 -> a gain, Q16 */

/* log2(x), Q16 (error < 0.006) */
static BF s32 lg2(u32 x)
{
    s32 e = 31;
    u32 f;
    if (!x) return -(32 << 16);
    if (!(x & 0xffff0000u)) { x <<= 16; e -= 16; }
    if (!(x & 0xff000000u)) { x <<= 8; e -= 8; }
    if (!(x & 0xf0000000u)) { x <<= 4; e -= 4; }
    while (!(x & 0x80000000u)) { x <<= 1; e--; }
    f = (x >> 15) & 0xffffu;
    return (e << 16) + (s32)(f + ((f * (65536u - f) >> 16) * 22282u >> 16));
}

/* soft, full scale at 1.5: a - 4/27 a^3 */
INL s32 clip(s32 x)
{
    s32 a = lim(x, -FS1 * 3 / 2, FS1 * 3 / 2), q = a << 7;             /* +-1.5 -> +-0.75, Q31 */
    return a - (mul(mul(mul(q, q), q), 1272582903) >> 7);
}
/* x by a gain in Q16, 1 or more; past 2^31 it is over any clip that follows */
struct gain { s32 top; int up; s32 q; };
static BF struct gain gain_of(u32 g)
{
    struct gain k = { (1 << 24) - 1, 0, 0 };
    if (g >= 127u << 16) { k.top = (1 << 21) - 1; k.up = 3; g >>= 3; }
    if (g >= 127u << 16) g = 127u << 16;
    k.q = (s32)(g << 8);                       /* gain / 128, Q31 */
    return k;
}
#define GAIN(x, k) mul((lim((x), -(k).top, (k).top) << (k).up) << 7, (k).q)

/* ------------------------------------------------------------------ filters */
/* Hz -> flt_g's index x 8 (20 Hz .. 18 kHz at 44.1 kHz: 103.5 an octave) */
static BF s32 hzc(s32 hz)
{
    if (PL_SR_HZ == 22050) hz *= 2;
    return lim(((lg2((u32)(hz < 1 ? 1 : hz)) - 283244) >> 6) * 1035 / 10240, 0, 1016);
}
static BF void svf_set(struct flt_svf *k, s32 c, s32 k12)
{
    u32 g24;
    s32 g12, kg, h;
    c = lim(c, 0, 1016);
    g24 = flt_g[c >> 3] + (((flt_g[(c >> 3) + 1] - flt_g[c >> 3]) * (u32)(c & 7)) >> 3);
    g12 = (s32)(g24 >> 12);
    kg = k12 + g12;
    h = (s32)((1u << 30) / ((((u32)1 << 24) + (u32)g12 * (u32)kg) >> 9));
    if (h > 32767) h = 32767;
    k->ax = h << 14;
    k->a2 = -(h << 14);
    k->a1 = -((h * kg) << 2);
    k->g4 = (s32)(g24 << 5);
    k->ob = k12 << 15;
}
/* the damping of RESONANCE 0..100: Butterworth .. Q ~22 */
static BF s32 kres(s32 r) { return (s32)(((u32)K12_FLAT * ex2(-r * 3277)) >> 16); }

/* the kernel's loop (fltemac.h) leaves a quarter of the level: run4 as it leaves it, run2 at the sound's own */
static BF void run4(struct fxi *I, int k, s32 *x, u32 n, const struct flt_svf *q, int type)
{
    flt_svf(x, n, I->f[k], q, type);
    flt_svf(x + 1, n, I->f[k] + 2, q, type);
}
static BF void run2(struct fxi *I, int k, s32 *x, u32 n, const struct flt_svf *q, int type)
{
    run4(I, k, x, n, q, type);
    for (; n; n--, x += 2) { x[0] <<= 2; x[1] <<= 2; }
}
static BF void flt2(struct fxi *I, int k, s32 *x, u32 n, s32 c, s32 k12, int type)
{
    struct flt_svf q;
    svf_set(&q, c, k12);
    run2(I, k, x, n, &q, type);
}
static BF void flt4(struct fxi *I, int k, s32 *x, u32 n, s32 c, s32 k12, int type)
{
    struct flt_svf q;
    svf_set(&q, c, k12);
    run4(I, k, x, n, &q, type);
}
/* a low cut and a high cut, Hz (0: none): filters k, k + 1 */
static BF void cuts(struct fxi *I, int k, s32 lo, s32 hi, s32 *x, u32 n)
{
    if (lo) flt2(I, k, x, n, hzc(lo), K12_FLAT, FSVF_HPF);
    if (hi) flt2(I, k + 1, x, n, hzc(hi), K12_FLAT, FSVF_LPF);
}
/* a shelf: the sound + (gain - 1) x its low (or high) part; dB x 10 */
static BF void shelf(struct fxi *I, int k, s32 *x, u32 n, s32 hz, s32 d10, int high)
{
    s32 *t = T(5), g;
    u32 i;
    if (!d10) return;
    g = (s32)(db(d10) - 65536u) << 11;         /* (gain - 1) / 16, Q31 */
    for (i = 0; i < 2 * n; i++) t[i] = x[i];
    flt4(I, k, t, n, hzc(hz), K12_FLAT, high ? FSVF_HPF : FSVF_LPF);
    for (i = 0; i < 2 * n; i++) x[i] += mul(t[i] << 6, g);
}
static BF void bell(struct fxi *I, int k, s32 *x, u32 n, s32 hz, s32 d10)
{
    struct flt_svf q;
    if (!d10) return;
    svf_set(&q, hzc(hz), K12_FLAT);
    q.ob = (K12_FLAT * ((s32)(db(d10) - 65536u) >> 4)) << 3;            /* k (gain - 1) / 16, Q31 */
    run2(I, k, x, n, &q, FSVF_PEAK);
}
static BF void eq2(struct fxi *I, int k, s32 lo, s32 hi, s32 *x, u32 n)   /* shelves k, k + 1, dB */
{
    shelf(I, k, x, n, 300, lo * 10, 0);
    shelf(I, k + 1, x, n, 3500, hi * 10, 1);
}

/* ------------------------------------------------------------------ the lines */
/* the piece into the line at its write frame (n a multiple of 4, wp too: whole lines) */
static BF void wr(const struct fxi *I, const s32 *x, u32 n)
{
    int16_t *q = LS;
    u32 i;
    for (i = 2 * n; i; i--) *q++ = (int16_t)sat16(*x++ >> 8);
    cf_lines(I->ln + 2 * (I->wp & I->mask), LS, n >> 2);
}
/* c frames (<= 133) from frame p of the line, in the stage; past its end from its start */
static BF const int16_t *win(const struct fxi *I, u32 p, u32 c)
{
    u32 a, off, l, m;
    p &= I->mask;
    off = p & 3u;
    a = p - off;
    l = (off + c + 3u) >> 2;
    m = (I->mask + 1u - a) >> 2;
    if (m > l) m = l;
    cf_lines(LS, I->ln + 2 * a, m);
    if (l > m) cf_lines(LS + 8 * m, I->ln, l - m);
    return LS + 2 * off;
}
/* the window of k frames read from pos (Q15 frames) at step (Q15, signed, under 4); *q: pos inside it */
INL const int16_t *seg_win(const struct fxi *I, u32 pos, s32 step, u32 k, u32 *q)
{
    s32 t = step * (s32)(k - 1u);
    u32 lo = step < 0 ? pos + (u32)t : pos, b = lo >> 15;
    *q = pos - (b << 15);
    return win(I, b, (((lo & 32767u) + (u32)(t < 0 ? -t : t)) >> 15) + 2u);
}
static BF void seg(const struct fxi *I, u32 pos, s32 step, s32 *o, u32 k)      /* stereo */
{
    u32 q;
    const int16_t *w = seg_win(I, pos, step, k, &q);
    if (step == 32768 && !(q & 32767u)) {
        w += 2 * (q >> 15);
        for (k *= 2; k; k--) *o++ = *w++ << 8;
        return;
    }
    for (; k; k--) {
        const int16_t *p = w + 2 * (q >> 15);
        s32 f = (s32)(q & 32767u), a = p[0], b = p[1];
        *o++ = (a << 8) + (((p[2] - a) * f) >> 7);
        *o++ = (b << 8) + (((p[3] - b) * f) >> 7);
        q += (u32)step;
    }
}
/* one channel, x a gain that moves (Q31, a triangle of phase ph), added to every second word of o */
static BF void seg_tri(const struct fxi *I, int ch, u32 pos, s32 step, u32 ph, u32 dph, s32 *o, u32 k)
{
    u32 q;
    const int16_t *w = seg_win(I, pos, step, k, &q) + ch;
    for (; k; k--) {
        const int16_t *p = w + 2 * (q >> 15);
        s32 a = p[0];
        *o += mul((a << 8) + (((p[2] - a) * (s32)(q & 32767u)) >> 7), tri(ph));
        o += 2;
        q += (u32)step;
        ph += dph;
    }
}
/* the line d0 .. d1 frames (Q15) back over the piece */
static BF void rd(const struct fxi *I, u32 d0, u32 d1, s32 *o, u32 n)
{
    u32 i;
    if (((d0 > d1 ? d0 : d1) >> 15) + 1u > I->age) { for (i = 0; i < 2 * n; i++) o[i] = 0; return; }
    seg(I, (I->wp << 15) - d0, 32768 - (s32)(d1 - d0) / (s32)n, o, n);
}

/* an argument that is a time (> 0 ms, < 0 ticks) -> frames, Q15; what does not fit the line is halved until it does */
static BF u32 frames(const struct fxi *I, s32 v)
{
    u32 f = v < 0 ? ((u32)-v * (mfxr_w[MFX_W_FPT] >> 8)) >> 8 : (u32)v * (PL_SR / 100u) / 10u;
    while (f >= I->mask - 1024u) f >>= 1;
    return (f < F + 2u ? F + 2u : f) << 15;
}
/* an LFO's phase at the piece's start and its step a frame: v > 0 mHz (I->ph runs), < 0 ticks (the beat) */
static BF u32 lfo(struct fxi *I, s32 v, u32 n, u32 *inc)
{
    u32 p;
    if (v < 0) {
        u32 q = (4608u << 16) / (u32)-v;
        *inc = cf_umulsh(binc, q, 16);
        return cf_umulsh(mfxr_w[MFX_W_BEAT], q, 16);
    }
    *inc = (u32)v * KHZ_INC >> 8;
    p = I->ph;
    I->ph += *inc * n;
    return p;
}
/* A pitch shifter: two taps half a window apart, each fading in and out as its distance runs through the window (win
 * frames, from d on, Q15), read at r while the time moves at base (Q16, 1.0 = as played); added to o (every second
 * word).  A tap's reading is one piece until its phase wraps, where it is silent */
static BF void shift(const struct fxi *I, int ch, u32 d, u32 *php, s32 r, s32 base, u32 win_, s32 *o, u32 n)
{
    u32 ph = *php, dph = (u32)cf_smulsh(base - r, (s32)(0xffffffffu / win_), 16);
    s32 dd = (65536 - base) >> 1;
    int k;
    *php = ph + dph * n;
    if (((d + (u32)(dd * (s32)n)) >> 15) + win_ + 2u > I->age) return;
    for (k = 0; k < 2; k++, ph += 0x80000000u) {
        u32 q = ph, i = 0;
        while (i < n) {
            u32 m = n - i, t;
            if ((s32)dph > 0) { t = (0u - q - 1u) / dph + 1u; if (t < m) m = t; }
            else if (dph) { t = q / (0u - dph) + 1u; if (t < m) m = t; }
            seg_tri(I, ch, ((I->wp + i) << 15) - d - (u32)(dd * (s32)i) - (cf_umulh(q, win_ << 16) >> 1), r >> 1, q, dph, o + 2 * i, m);
            q += dph * m;
            i += m;
        }
    }
}

/* a value towards its target, a quarter of the way a piece; from 0: at once */
static BF s32 glide(s32 *s, s32 to)
{
    if (!*s) *s = to;
    else *s += (to - *s) >> 2;
    if (iab(to - *s) < 4) *s = to;
    return *s;
}
INL void gains(s32 *x, s32 g0, s32 g1, u32 n)       /* x g, g0 -> g1, Q15 (0 .. 32768) */
{
    s32 d = ((g1 - g0) << 15) / (s32)n, g = g0 << 15;
    for (; n; n--) {
        s32 l = x[0], r = x[1];
        cf_q31p(l << 1, g, r << 1, g, &x[0], &x[1]);
        x += 2;
        g += d;
    }
}

/* ------------------------------------------------------------------ the algorithms: 1 = the lines wait (not moved on) */
typedef int (*alg)(struct fxi *I, s32 *x, u32 n, int var);

/* CUTOFF Hz, RESONANCE, DRIVE, 0 HPF / 1 LPF, LOW FREQ, LOW GAIN dB */
static BF int a_filt(struct fxi *I, s32 *x, u32 n, int var)
{
    s32 c = glide(&I->s[0], (hzc(I->a[0]) << 8) + 1);
    u32 i;
    (void)var;
    shelf(I, 1, x, n, I->a[4], I->a[5] * 10, 0);
    if (I->a[2]) {
        struct gain g = gain_of((u32)(65536 + I->a[2] * 9830));
        s32 mk = (65536 - I->a[2] * 380) << 14;
        for (i = 0; i < 2 * n; i++) x[i] = mul(clip(GAIN(x[i], g)), mk) << 1;
    }
    flt2(I, 0, x, n, c >> 8, kres(I->a[1]), I->a[3] ? FSVF_LPF : FSVF_HPF);
    return 0;
}

/* Super Filter (24 dB) and Wah (12 dB): CUTOFF Hz, RESONANCE, type 0 LPF 1 BPF 2 HPF, DEPTH, RATE */
static BF int a_super(struct fxi *I, s32 *x, u32 n, int var)
{
    u32 inc, ph = lfo(I, I->a[4], n, &inc);
    s32 c = glide(&I->s[0], (hzc(I->a[0]) << 8) + 1) >> 8, o = cf_q15(I->a[3] * 1966, pl_sin(ph));   /* octaves, Q16 */
    struct flt_svf q;
    c += ((o >> 4) * 1656) >> 16;
    svf_set(&q, c, kres(I->a[1]));
    run2(I, 0, x, n, &q, I->a[2] == 0 ? FSVF_LPF : I->a[2] == 1 ? FSVF_BPF : FSVF_HPF);
    if (!var) flt2(I, 1, x, n, c, K12_FLAT, I->a[2] == 0 ? FSVF_LPF : I->a[2] == 1 ? FSVF_BPF : FSVF_HPF);
    return 0;
}

/* LOW, MID, HIGH, Q12: mid x + (low - mid) lows + (high - mid) highs */
static BF int a_iso(struct fxi *I, s32 *x, u32 n, int var)
{
    s32 *lo = T(0), *hi = T(1), gl, gm, gh;
    u32 i;
    (void)var;
    for (i = 0; i < 2 * n; i++) lo[i] = hi[i] = x[i];
    flt4(I, 0, lo, n, hzc(250), K12_FLAT, FSVF_LPF);
    flt4(I, 1, hi, n, hzc(2800), K12_FLAT, FSVF_HPF);
    gm = glide(&I->s[1], I->a[1] * 256 + 1) << 8;                        /* / 8, Q31 */
    gl = (glide(&I->s[0], I->a[0] * 256 + 1) << 8) - gm;
    gh = (glide(&I->s[2], I->a[2] * 256 + 1) << 8) - gm;
    for (i = 0; i < 2 * n; i++) x[i] = cf_q31x2(x[i] << 3, gm, lo[i] << 5, gl) + mul(hi[i] << 5, gh);
    return 0;
}

static BF int a_eq(struct fxi *I, s32 *x, u32 n, int var)        /* gains dB x 3, Hz x 3 */
{
    (void)var;
    shelf(I, 0, x, n, I->a[3], I->a[0] * 10, 0);
    bell(I, 1, x, n, I->a[4], I->a[1] * 10);
    shelf(I, 2, x, n, I->a[5], I->a[2] * 10, 1);
    return 0;
}

/* INTERVAL, WIDTH, TYPE 0..5: four bands */
static BF int a_sbf(struct fxi *I, s32 *x, u32 n, int var)
{
    static const uint16_t B0[6] = { 110, 220, 440, 90, 180, 700 };
    s32 k = (s32)(ex2(-I->a[1] * 3277) >> 4), hz = B0[I->a[2]], *y = T(0), *o = T(1);
    u32 i;
    int b;
    (void)var;
    for (i = 0; i < 2 * n; i++) o[i] = 0;
    for (b = 0; b < 4; b++) {
        s32 f = I->a[2] >= 3 ? hz * (2 * b + 1) + hz * I->a[0] * b / 12
                             : (s32)((u32)hz * (ex2(b * (26000 + I->a[0] * 1100)) >> 4) >> 12);
        for (i = 0; i < 2 * n; i++) y[i] = x[i];
        flt4(I, b, y, n, hzc(f), k < 181 ? 181 : k, FSVF_BPF);
        for (i = 0; i < 2 * n; i++) o[i] += y[i] << 2;
    }
    for (i = 0; i < 2 * n; i++) x[i] = o[i];
    return 0;
}

/* saturation: DRIVE dB x 10, low, high shelf dB, mid dB, a low pass after (Hz, 0 none), var 0 warm 1 soft 2 hard 3 amp */
static BF int a_sat(struct fxi *I, s32 *x, u32 n, int var)
{
    struct gain g = gain_of(db(I->a[0]) < 65536u ? 65536u : db(I->a[0]));
    s32 bias = var == 0 || var == 3 ? FS1 / 8 : 0, d0 = I->s[0], d1 = I->s[1];
    u32 i;
    if (var) flt2(I, 0, x, n, hzc(var == 3 ? 110 : 60), K12_FLAT, FSVF_HPF);
    else eq2(I, 1, I->a[1], I->a[2], x, n);
    if (var == 2)
        for (i = 0; i < 2 * n; i++) x[i] = lim(GAIN(x[i], g), -FS1 * 6 / 10, FS1 * 6 / 10);
    else
        for (i = 0; i < n; i++) {
            s32 a = clip(lim(GAIN(x[2 * i], g), -FS1 * 4, FS1 * 4) + bias), b = clip(lim(GAIN(x[2 * i + 1], g), -FS1 * 4, FS1 * 4) + bias);
            d0 += (a - d0) >> 11;              /* (the bias's DC, under 4 Hz) */
            d1 += (b - d1) >> 11;
            x[2 * i] = a - d0;
            x[2 * i + 1] = b - d1;
        }
    I->s[0] = d0;
    I->s[1] = d1;
    if (var) eq2(I, 1, I->a[1], I->a[2], x, n);
    bell(I, 3, x, n, 800, I->a[3] * 10);
    if (I->a[4]) flt2(I, 4, x, n, hzc(I->a[4]), K12_FLAT, FSVF_LPF);
    return 0;
}

/* peak compressor: threshold -sus x 0.4 dB, attack, ratio, make-up in the gain; s: envelope, gain */
static BF void comp(s32 *x, s32 sus, s32 att, s32 rat, s32 *s, u32 n)
{
    s32 e = s[0], ka = (s32)((ex2(-att * 5200) << 15) - 1u), g = s[1] ? s[1] : ONE / 8, g1, o, d;
    u32 i;
    if (ka < 0) ka = ONE;
    for (i = 0; i < 2 * n; i += 2) {
        s32 a = iab(x[i]), b = iab(x[i + 1]);
        if (b > a) a = b;
        e += a > e ? mul(a - e, ka) : -(e >> 13);
    }
    s[0] = e;
    o = lg2((u32)e + 1u) - (23 << 16) + sus * 4400;                     /* over the threshold, octaves */
    o = o > 0 ? cf_smulsh(o, rat * 655, 16) : 0;
    o = sus * rat * 26 - o;
    g1 = o >= 196600 ? ONE : lim((s32)(ex2(o) << 12), 1 << 14, ONE);    /* / 8, with a part of it made up */
    d = (g1 - g) / (s32)n;
    for (i = 0; i < 2 * n; i += 2) {
        cf_q31p(x[i] << 3, g, x[i + 1] << 3, g, &x[i], &x[i + 1]);
        g += d;
    }
    s[1] = g1;
}
static BF int a_comp(struct fxi *I, s32 *x, u32 n, int var)
{
    (void)var;
    comp(x, I->a[0], I->a[1], I->a[2], I->s, n);
    return 0;
}

/* 303 (0), 404 (1) vinyl, cassette (2): COMP / DRIVE, NOISE, WOW FLUT, low cut, high cut, Catch */
static BF int a_vinyl(struct fxi *I, s32 *x, u32 n, int var)
{
    u32 inc, ph = lfo(I, var == 2 ? 900 : 555, n, &inc), i;
    s32 *s = I->s, dep = I->a[2] * 30000, w, nz = I->a[1] * I->a[1] * (var == 2 ? 3 : 2);
    if (I->a[0]) {
        if (var == 2) {
            struct gain g = gain_of((u32)(65536 + I->a[0] * 5000));
            for (i = 0; i < 2 * n; i++) x[i] = clip(GAIN(x[i], g));
        } else comp(x, I->a[0] * 2 / 3, 30, 75, &s[4], n);
    }
    wr(I, x, n);
    if (I->a[5] && (rnd() >> 21) < (u32)I->a[5]) s[2] = I->a[5] * 26000;       /* Catch: the tape sticks */
    s[2] -= s[2] >> 7;
    w = dep + mul(dep, (pl_sin(ph) << 15) + (pl_sin(ph * 9u) << 13) + (pl_sin(ph * 17u) << 12)) + s[2] + (4 << 15);
    if (!s[1]) s[1] = w;
    w = s[1] + ((w - s[1]) >> 4);
    rd(I, (u32)s[1], (u32)w, x, n);
    s[1] = w;
    if (nz)
        for (i = 0; i < 2 * n; i += 2) {
            if (var < 2) {                     /* crackle: a few impulses a second over a little hiss */
                s32 h;
                if ((rnd() >> 12) < 90u + (u32)I->a[1]) s[3] = (s32)(rnd() >> 3) - (1 << 28);
                h = (mul((s32)rnd(), nz << 7) >> 3) + (mul(s[3], nz << 14) >> 3);
                s[3] -= s[3] >> 3;
                x[i] += h;
                x[i + 1] += h;
            } else {
                x[i] += mul((s32)rnd(), nz << 9) >> 4;
                x[i + 1] += mul((s32)rnd(), nz << 9) >> 4;
            }
        }
    cuts(I, 0, I->a[3], I->a[4], x, n);
    return 0;
}

/* Lo-fi, Crusher: pre low pass Hz, the rate's divider Q8, bits, TONE dB, post low pass Hz (0 none), pre high pass */
static BF int a_lofi(struct fxi *I, s32 *x, u32 n, int var)
{
    s32 *s = I->s, sh = 24 - I->a[2], half = sh > 0 ? 1 << (sh - 1) : 0, a = s[1], b = s[2], m = -(1 << (sh > 0 ? sh : 0));
    u32 i, st = (1u << 24) / (u32)(I->a[1] < 256 ? 256 : I->a[1]), p = (u32)s[0];
    (void)var;
    cuts(I, 0, I->a[5], I->a[0], x, n);
    for (i = 0; i < 2 * n; i += 2) {
        p += st;
        if (p >= 65536u) {
            p &= 65535u;
            a = (x[i] + half) & m;
            b = (x[i + 1] + half) & m;
        }
        x[i] = a;
        x[i + 1] = b;
    }
    s[0] = (s32)p;
    s[1] = a;
    s[2] = b;
    eq2(I, 2, -I->a[3], I->a[3], x, n);
    if (I->a[4]) flt2(I, 4, x, n, hzc(I->a[4]), K12_FLAT, FSVF_LPF);
    return 0;
}

/* Chorus (0), Flanger (1), JUNO (2): DEPTH, RATE, the delay (x 10 us), low, high dB, feedback / noise.  8 frames at a
 * time: the flanger's delay goes down to 9 */
static BF int a_cho(struct fxi *I, s32 *x, u32 n, int var)
{
    u32 inc, ph = lfo(I, I->a[1], n, &inc), k, i, wp = I->wp, base = (u32)I->a[2] * (PL_SR / 100u) / 1000u << 15;
    s32 a = var == 1 ? (s32)((base >> 16) * (u32)(I->a[0] * 620)) : (s32)((u32)I->a[0] * PL_SR / 28000u << 15);
    s32 fb = var == 1 ? I->a[5] * 20000000 : 0, *y = T(0), *z = x;
    if (var != 1) base += (u32)a;
    for (k = 0; k < n; k += 8, z += 16, I->wp += 8, ph += inc * 8u) {
        int ch;
        for (ch = 0; ch < 2; ch++) {
            u32 p = ph + (ch ? var == 1 ? 0x20000000u : 0x80000000u : 0), q = p + inc * 8u, d0, d1, w;
            s32 u = mul(a, var == 2 ? (tri(p) - (1 << 30)) << 1 : pl_sin(p) << 16);
            s32 v = mul(a, var == 2 ? (tri(q) - (1 << 30)) << 1 : pl_sin(q) << 16);
            const int16_t *t;
            d0 = (u32)lim((s32)base + u, 9 << 15, 1000 << 15);
            d1 = (u32)lim((s32)base + v, 9 << 15, 1000 << 15);
            if ((d0 > d1 ? d0 : d1) >> 15 >= I->age + k) { for (i = ch; i < 16; i += 2) y[i] = 0; continue; }
            d1 = (u32)(32768 - ((s32)(d1 - d0) >> 3));
            t = seg_win(I, (I->wp << 15) - d0, (s32)d1, 8, &w) + ch;
            for (i = ch; i < 16; i += 2) {
                const int16_t *r = t + 2 * (w >> 15);
                y[i] = (r[0] << 8) + (((r[2] - r[0]) * (s32)(w & 32767u)) >> 7);
                w += d1;
            }
        }
        if (fb) for (i = 0; i < 16; i++) z[i] += mul(y[i], fb);
        wr(I, z, 8);
        for (i = 0; i < 16; i++) z[i] = y[i];
    }
    I->wp = wp;
    if (var == 2 && I->a[5])
        for (i = 0; i < 2 * n; i++) x[i] += mul((s32)rnd(), I->a[5] * 2500);
    if (!var) eq2(I, 0, I->a[3], I->a[4], x, n);
    return 0;
}

/* DEPTH, RATE, MANUAL, RESONANCE: four first-order all-passes */
static BF int a_pha(struct fxi *I, s32 *x, u32 n, int var)
{
    u32 inc, ph = lfo(I, I->a[1], n, &inc);
    s32 fb = I->a[3] * 19000000;
    int ch;
    (void)var;
    for (ch = 0; ch < 2; ch++) {
        s32 *z = &I->s[ch * 8], *p = x + ch, z0 = z[0], z1 = z[1], z2 = z[2], z3 = z[3], v = z[4], a, g, h, c;
        s32 o = I->a[2] * 3900 + cf_q15(I->a[0] * 1300, pl_sin(ph + (ch ? 0x30000000u : 0)));
        u32 i, hz = 110u * (ex2(o) >> 4) >> 12, q;
        hz = hz > 15000u ? 15000u : hz < 40u ? 40u : hz;
        if (PL_SR_HZ == 22050 && hz > 9000u) hz = 9000u;
        /* (tan - 1) / (tan + 1) = (sin - cos) / (sin + cos), at half the angle */
        q = hz * (0x80000000u / PL_SR);
        g = pl_sin(q);
        h = pl_sin(q + 0x40000000u);
        a = ((g - h) << 14) / (g + h) << 17;
        if (!z[5]) { z[5] = 1; z[6] = a; }
        c = z[6];
        a = (a - c) / (s32)n;
        for (i = n; i; i--) {
            s32 y;
            c += a;
            v = *p + mul(v, fb);
            y = mul(c, v) + z0; z0 = v - mul(c, y);
            v = mul(c, y) + z1; z1 = y - mul(c, v);
            y = mul(c, v) + z2; z2 = v - mul(c, y);
            v = mul(c, y) + z3; z3 = y - mul(c, v);
            *p = v;
            p += 2;
        }
        z[0] = z0; z[1] = z1; z[2] = z2; z[3] = z3; z[4] = v; z[6] = c;
    }
    return 0;
}

/* the pattern's 16 steps, SPEED (its period), DEPTH, SHUFFLE, 0 LEGATO 1 SLASH */
static BF int a_slice(struct fxi *I, s32 *x, u32 n, int var)
{
    u32 inc, ph = lfo(I, I->a[1], n, &inc), sh = (u32)I->a[3] * 1789569u, pat = (u32)I->a[0];   /* up to 2/3 of a step */
    s32 g = I->s[0], lo = ONE - I->a[2] * 21474836;
    (void)var;
    for (; n; n--, ph += inc, x += 2) {
        u32 k = ph >> 28, q = ph & 0x0fffffffu, len;
        s32 t;
        if (k & 1u) {
            if (q < sh) { k--; q += 0x10000000u; }
            else q -= sh;
        }
        t = (pat >> (15u - k)) & 1u ? ONE : lo;
        len = k & 1u ? 0x10000000u - sh : 0x10000000u + sh;
        if (I->a[4] && q > len - (len >> 3)) t = lo;
        g += (t >> 6) - (g >> 6);
        cf_q31p(x[0], g, x[1], g, &x[0], &x[1]);
    }
    I->s[0] = g;
    return 0;
}

/* DEPTH, RATE, PAN, WAVE (TRI SQR SIN SAW1 SAW2 TRP) */
static BF s32 wave(int w, u32 p)               /* 0 .. ONE */
{
    s32 t;
    switch (w) {
    case 0: return tri(p + 0x40000000u);
    case 1: return p < 0x80000000u ? ONE : 0;
    case 2: return (pl_sin(p) << 15) + (1 << 30);
    case 3: return (s32)(p >> 1);
    case 4: return (s32)(~p >> 1);
    }
    t = tri(p + 0x40000000u) - (1 << 30);
    return lim(t, -(1 << 29), (1 << 29) - 1) * 2 + (1 << 30);
}
static BF int a_trem(struct fxi *I, s32 *x, u32 n, int var)
{
    u32 inc, ph = lfo(I, I->a[1], n, &inc), k;
    s32 d = I->a[0] * 21474836, w = I->s[0], pan = I->a[2];
    (void)var;
    for (; n; n -= 4) {                        /* the wave every 4 frames, smoothed at each */
        s32 t = wave(I->a[3], ph) >> 5;
        ph += inc * 4u;
        for (k = 4; k; k--, x += 2) {
            s32 gl, gr;
            w += t - (w >> 5);
            cf_q31p(d, ONE - w, d, pan ? w : ONE - w, &gl, &gr);
            cf_q31p(x[0], ONE - gl, x[1], ONE - gr, &x[0], &x[1]);
        }
    }
    I->s[0] = w;
    return 0;
}

/* FREQUENCY mHz / 100, SENS, POLARITY, low, high dB */
static BF int a_ring(struct fxi *I, s32 *x, u32 n, int var)
{
    s32 e = I->s[0], oct = (e >> 4) * (I->a[1] * 3) >> 10;
    u32 f = (u32)I->a[0] * (ex2(lim(I->a[2] ? -oct : oct, -(6 << 16), 6 << 16)) >> 8) >> 8, inc, i, ph = I->ph;
    (void)var;
    inc = ((f > 90000u ? 90000u : f) * KHZ_INC >> 8) * 100u;
    for (i = 0; i < 2 * n; i += 2, ph += inc) {
        s32 c = pl_sin(ph) << 16, a = iab(x[i] + x[i + 1]) >> 1;
        e += a > e ? (a - e) >> 5 : (a - e) >> 11;
        cf_q31p(x[i], c, x[i + 1], c, &x[i], &x[i + 1]);
    }
    I->ph = ph;
    I->s[0] = e;
    eq2(I, 0, I->a[3], I->a[4], x, n);
    return 0;
}

/* two voices: cents, cents, pan, pan (-50..50) */
static BF int a_ps(struct fxi *I, s32 *x, u32 n, int var)
{
    s32 *y = T(0);
    u32 i;
    int k;
    (void)var;
    for (i = 0; i < 2 * n; i += 2) x[i] = x[i + 1] = (x[i] + x[i + 1]) >> 1;
    wr(I, x, n);
    for (i = 0; i < 2 * n; i++) { x[i] = 0; y[i] = 0; }
    for (k = 0; k < 2; k++)
        shift(I, 0, 2u << 15, (u32 *)&I->s[k], (s32)ex2(I->a[k] * 5461 / 100), 65536, 2205, y + k, n);
    {
        s32 l0 = (50 - I->a[2]) * 21000000, l1 = (50 - I->a[3]) * 21000000, r0 = (50 + I->a[2]) * 21000000, r1 = (50 + I->a[3]) * 21000000;
        for (i = 0; i < 2 * n; i += 2) {
            x[i] = cf_q31x2(y[i], l0, y[i + 1], l1);
            x[i + 1] = cf_q31x2(y[i], r0, y[i + 1], r1);
        }
    }
    return 0;
}

/* TIME, FEEDBACK, low / high damp Hz, PAN (Zan-Zou: taps 2..4), SEND; var 0 cross-fades to a new time, 1 glides,
 * 2 Zan-Zou */
static BF int a_dly(struct fxi *I, s32 *x, u32 n, int var)
{
    s32 *e = T(0), *w = T(1), g = I->a[1] * 21474836, s = I->a[5] * 21474836;
    u32 d = frames(I, I->a[0]), o = (u32)I->s[0], i;
    if (!o) o = d;
    if (var == 2)
        for (i = 0; i < 2 * n; i += 2) {       /* the sides, each against the other */
            s32 q = (x[i] - x[i + 1]) >> 1;
            x[i] = q;
            x[i + 1] = -q;
        }
    if (var == 1 && o != d) {
        s32 q = lim((s32)(d - o) >> 5, -(s32)(n << 14), (s32)(n << 14)) & ~31;
        if (iab((s32)(d - o)) < 4096) q = (s32)(d - o);
        rd(I, o, o + (u32)q, e, n);
        o += (u32)q;
    } else {
        rd(I, d, d, e, n);
        if (o != d) {                          /* (over a piece) */
            s32 *q = T(2);
            rd(I, o, o, q, n);
            for (i = 0; i < 2 * n; i++) e[i] = q[i] + mul(e[i] - q[i], (s32)((i >> 1) << 26));
            o = d;
        }
    }
    I->s[0] = (s32)o;
    cuts(I, 0, I->a[2], I->a[3], e, n);
    if (var != 2 && I->a[4])                   /* PAN: the input into the left only, the echo from side to side */
        for (i = 0; i < 2 * n; i += 2) {
            w[i] = cf_q31x2(e[i + 1], g, (x[i] + x[i + 1]) >> 1, s);
            w[i + 1] = mul(e[i], g);
        }
    else
        for (i = 0; i < 2 * n; i++) w[i] = cf_q31x2(e[i], g, x[i], s);
    wr(I, w, n);
    for (i = 0; i < 2 * n; i++) x[i] = e[i];
    if (var == 2) {                            /* the afterimage's other taps */
        s32 k;
        for (k = 2; k <= I->a[4]; k++) {
            u32 t = (d >> 15) * (u32)(k * 2 - 1) / (u32)(k * 2);
            t = (t < F + 2u ? F + 2u : t) << 15;
            rd(I, t, t, w, n);
            for (i = 0; i < 2 * n; i += 2) {
                x[i] += w[i + (k & 1 ? 0u : 1u)] >> 1;
                x[i + 1] += w[i + (k & 1 ? 1u : 0u)] >> 1;
            }
        }
    }
    return 0;
}

/* Tape Echo: TIME ms, FEEDBACK, heads (bits S M L), W/F RATE, W/F DEPTH */
static BF int a_tape(struct fxi *I, s32 *x, u32 n, int var)
{
    u32 inc, ph = lfo(I, 300 + I->a[3] * 60, n, &inc), d = (u32)I->s[0], t = frames(I, I->a[0]), i, e;
    s32 w, step, *y = T(0), *z = T(1), fb = I->a[1] * 21474836;
    struct flt_svf q;
    int k;
    (void)var;
    if (!d) d = t;
    step = lim((s32)(t - d) >> 6, -(s32)(n << 14), (s32)(n << 14));     /* the motor follows */
    e = d + (u32)step;
    w = mul(I->a[4] * 60 << 8, (pl_sin(ph) << 15) + (pl_sin(ph * 5u + 12345u) << 14));
    for (i = 0; i < 2 * n; i++) y[i] = 0;
    for (k = 0; k < 3; k++) {                  /* the heads: 1, 2, 3 times the first's distance */
        u32 a = d / 3u * (u32)(k + 1) + (u32)(I->s[1] * (k + 1)), b = e / 3u * (u32)(k + 1) + (u32)(w * (k + 1));
        if (!(I->a[2] >> k & 1)) continue;
        if (a < (F + 2u) << 15) a = (F + 2u) << 15;
        if (b < (F + 2u) << 15) b = (F + 2u) << 15;
        rd(I, a, b, z, n);
        for (i = 0; i < 2 * n; i += 2) y[i] += z[i];
    }
    I->s[0] = (s32)e;
    I->s[1] = w;
    svf_set(&q, hzc(120), K12_FLAT);
    flt_svf(y, n, I->f[0], &q, FSVF_HPF);
    svf_set(&q, hzc(4200), K12_FLAT);
    flt_svf(y, n, I->f[1], &q, FSVF_LPF);
    for (i = 0; i < 2 * n; i += 2) {
        s32 v = y[i] << 4;                 /* (two filters: a sixteenth) */
        z[i] = z[i + 1] = clip(((x[i] + x[i + 1]) >> 1) + mul(v, fb));
        x[i] = x[i + 1] = v;
    }
    wr(I, z, n);
    return 0;
}

/* DJFX Looper: LENGTH (0.1 ms), SPEED -100..100, LOOP SW; var 1 + a delay behind it: TIME, FEEDBACK, LEVEL.  The lines
 * wait while it loops */
static BF int a_loop(struct fxi *I, s32 *x, u32 n, int var)
{
    s32 *s = I->s, *q = T(0);                  /* 0 on, 1 where the loop starts (frame), 2 the position (Q15), 4 the speed */
    u32 len = (u32)I->a[0] * (PL_SR / 100u) / 100u, i;
    int on = I->a[2] != 0, was = s[0] != 0;
    if (on && !was && I->age < len + 8u) on = 0;            /* (not enough heard yet) */
    if (!on && !was) {
        s[8] = 0;
        wr(I, x, n);
        return 0;
    }
    if (!was) {
        s[1] = (s32)((I->wp - len - 1u) & I->mask);
        s[2] = 0;
    }
    s[0] = on;
    {
        s32 L = (s32)(len << 15), p = s[2], v;
        s[4] += (I->a[1] * 32768 / 100 - s[4]) >> 3;        /* (the platter does not jump) */
        v = s[4];
        for (i = 0; i < n;) {                  /* a piece to the seam */
            u32 m = n - i, t, j;
            s32 *o = q + 2 * i;
            p += v;
            if (p >= L) p -= L;
            if (p < 0) p += L;
            if (v > 0) { t = (u32)(L - 1 - p) / (u32)v + 1u; if (t < m) m = t; }
            else if (v < 0) { t = (u32)p / (u32)-v + 1u; if (t < m) m = t; }
            seg(I, ((u32)s[1] << 15) + (u32)p, v, o, m);
            for (j = 0; j < m; j++, o += 2) {  /* the seam: 64 frames down and up */
                s32 at = p + v * (s32)j, e = at < L - at ? at : L - at;
                if (e < 64 << 15) cf_q31p(o[0], e << 10, o[1], e << 10, &o[0], &o[1]);
            }
            p += v * (s32)(m - 1u);
            i += m;
        }
        s[2] = p;
    }
    if (!on) {                                 /* in and out of it: cross-faded with the sound itself */
        wr(I, x, n);
        gains(q, 32768, 0, n);
        gains(x, 0, 32767, n);
        for (i = 0; i < 2 * n; i++) x[i] += q[i];
        return 0;
    }
    if (!was) { gains(x, 32767, 0, n); for (i = 0; i < 2 * n; i++) x[i] += q[i]; }
    else for (i = 0; i < 2 * n; i++) x[i] = q[i];
    if (var) {                                 /* the delay: in its own memory, 16384 stereo frames */
        struct fxi D;
        u32 d = frames(I, I->a[3]) >> 15;
        s32 fb = I->a[4] * 21474836, lv = I->a[5] * 21474836;
        while (d > 16000u) d >>= 1;
        D.ln = I->rv;
        D.mask = 16383u;
        D.wp = (u32)s[8];
        D.age = (u32)s[8] > 16256u ? 16256u : (u32)s[8];
        rd(&D, d << 15, d << 15, q, n);
        for (i = 0; i < 2 * n; i++) {
            s32 e = q[i];
            q[i] = x[i] + mul(e, fb);
            x[i] += mul(e, lv);
        }
        wr(&D, q, n);
        s[8] += (s32)n;
    }
    return 1;
}

/* Scatter: TYPE 0..9, DEPTH 1..10, on, DOUBLE. A bar of 16 steps; each: what it plays: 0 as it comes, 1..7 the sound
 * that many steps back, + 8 backwards; the gate, 0 all of the step .. 3 a quarter. DEPTH: how many of them it takes */
static const uint8_t SC_STEP[10][8] = {
    { 0x00, 0x10, 0x00, 0x32, 0x00, 0x10, 0x20, 0x43 }, { 0x00, 0x00, 0x99, 0x00, 0x11, 0x00, 0x99, 0x21 },
    { 0x10, 0x32, 0x10, 0x32, 0x10, 0x32, 0x54, 0x76 }, { 0x80, 0x08, 0x90, 0x09, 0x80, 0x1a, 0x90, 0x2b },
    { 0x00, 0x21, 0x43, 0x00, 0x00, 0x21, 0x65, 0x07 }, { 0x90, 0xb2, 0x90, 0x10, 0xd4, 0x90, 0x21, 0xba },
    { 0x11, 0x11, 0x00, 0x22, 0x33, 0x00, 0x44, 0x55 }, { 0x00, 0x98, 0x20, 0x00, 0xa9, 0x00, 0xcb, 0x98 },
    { 0x40, 0x04, 0x40, 0x33, 0x62, 0x06, 0x51, 0x73 }, { 0x99, 0x32, 0xb1, 0x54, 0x9a, 0x76, 0xd3, 0xfe } };
static const uint8_t SC_GATE[10][4] = {
    { 0x40, 0x04, 0x40, 0xe4 }, { 0x00, 0x20, 0x08, 0xa0 }, { 0x88, 0x88, 0x88, 0xff }, { 0x11, 0x00, 0x44, 0x05 },
    { 0x00, 0x55, 0x00, 0xfa }, { 0x20, 0x82, 0x08, 0x20 }, { 0xaa, 0x0a, 0xff, 0x50 }, { 0x00, 0x30, 0xc0, 0x0c },
    { 0x5a, 0xa5, 0x5a, 0xff }, { 0x66, 0x99, 0xbb, 0xee } };
static const uint8_t SC_ORD[16] = { 15, 7, 11, 3, 14, 6, 10, 2, 13, 5, 9, 1, 12, 4, 8, 0 };
static BF int a_scat(struct fxi *I, s32 *x, u32 n, int var)
{
    u32 inc, ph, i = 0, sf = (mfxr_w[MFX_W_FPT] >> 4) * 24u >> (I->a[3] ? 13 : 12);    /* a step, frames */
    s32 *s = I->s, g = s[4];                   /* 0 the step + 1, 1 its code, 2 its gate, 3 frames into it, 4 the gain */
    (void)var;
    wr(I, x, n);
    ph = lfo(I, I->a[3] ? -192 : -384, n, &inc);
    if (!I->a[2]) { s[0] = 0; s[4] = ONE; return 0; }
    while (i < n) {                            /* a piece to the step's end */
        s32 k = (s32)(ph >> 28) + 1, t, *o = x + 2 * i;
        u32 m = n - i, c, back;
        if (k != s[0]) {
            int q = k - 1, take = 0, z, y = I->a[0];
            s[0] = k;
            for (z = 0; z < I->a[1] * 16 / 10; z++) take |= SC_ORD[z] == q;
            s[1] = take ? (SC_STEP[y][q >> 1] >> (q & 1 ? 4 : 0)) & 15 : 0;
            s[2] = take ? (SC_GATE[y][q >> 2] >> (q & 3) * 2) & 3 : 0;
            s[3] = 0;
            g = 0;
        }
        c = (0x0fffffffu - (ph & 0x0fffffffu)) / inc + 1u;
        if (c < m) m = c;
        t = s[3];
        back = (u32)(s[1] & 7) * sf + (s[1] & 8 ? (u32)t * 2u : 0);
        while (back + 2u * m + 2u > I->mask) back -= sf ? sf : 1u;      /* (a slow tempo: what the line holds) */
        if (s[1] && back + m <= I->age && back >= m)                    /* (else as it comes) */
            seg(I, (I->wp + i - back) << 15, s[1] & 8 ? -32768 : 32768, o, m);
        for (c = m; c; c--, o += 2, t++) {     /* the gate and the edges */
            s32 to = s[2] && (u32)t * 4u > sf * (u32)(4 - s[2]) ? 0 : ONE;
            g += (to >> 5) - (g >> 5);
            cf_q31p(o[0], g, o[1], g, &o[0], &o[1]);
        }
        s[3] = t;
        ph += inc * m;
        i += m;
    }
    s[4] = g;
    return 0;
}

/* Downer (var 0), To-Gu-Ro (1), Stopper (2): DEPTH, RATE, RESONANCE, FLT, AMP, PITCH */
static BF int a_down(struct fxi *I, s32 *x, u32 n, int var)
{
    u32 inc, ph = lfo(I, I->a[1], n, &inc), D = (u32)I->s[0], y = ph + inc * n, p0, i;
    s32 dep = I->a[0] * 655, sp, *s = I->s;    /* 0 the lag Q15, 1 the last phase + 1, 2 the cross-fade, 3 its lag */
    s32 *q = T(0);
    wr(I, x, n);
    if (var == 1) {                            /* the speed 1 - depth cos: the lag depth x sin's integral, back to 0 */
        s32 v = (pl_sin(ph + 0xc0000000u) << 14) + (1 << 29), w = (pl_sin(y + 0xc0000000u) << 14) + (1 << 29), a, q0 = pl_sin(y);
        u32 per = 0xffffffffu / (inc | 1u);
        if (per > 40000u) per = 40000u;
        a = (s32)(per * 20u >> 6) * (dep >> 1);             /* the lag, Q15: the period / pi at full depth */
        p0 = (u32)mul(a, v) << 1;
        D = (u32)mul(a, w) << 1;
        sp = 65536 - (q0 > 0 ? dep * (q0 >> 4) >> 12 : 0);
        rd(I, p0 + 32768u * 2u, D + 32768u * 2u, x, n);
    } else {
        s32 t = (s32)(y >> 16);                /* the speed falls over the period; a new one: the sound as it comes again */
        if ((u32)s[1] > (y | 1u)) { s[3] = (s32)D; s[2] = 1; D = 0; }
        s[1] = (s32)(y | 1u);
        if (var == 2) t = t * 2 > 65535 ? 65535 : t * 2;    /* (Stopper: stopped for the second half) */
        sp = 65536 - ((dep >> 4) * (t >> 4) >> 8);
        if (sp < 0) sp = 0;
        p0 = D;
        if ((D >> 15) + F * 2u < I->age && (D >> 15) + F * 4u + 1764u < I->mask) D += ((u32)(65536 - sp) >> 1) * n;
        else sp = 65536;
        if (I->a[5]) {
            u32 h = (u32)s[4], h2 = h;
            for (i = 0; i < 2 * n; i++) x[i] = 0;
            shift(I, 0, p0 + 65536u, &h, 65536, sp, 1764, x, n);
            shift(I, 1, p0 + 65536u, &h2, 65536, sp, 1764, x + 1, n);
            s[4] = (s32)h;
        } else rd(I, p0 + 65536u, D + 65536u, x, n);
        if (s[2]) {
            rd(I, (u32)s[3] + 65536u, (u32)s[3] + 65536u, q, n);
            gains(x, 0, 32767, n);
            gains(q, 32767, 0, n);
            for (i = 0; i < 2 * n; i++) x[i] += q[i];
        }
        s[2] = 0;
    }
    s[0] = (s32)D;
    if (I->a[3] || I->a[2]) {
        s32 oct = -I->a[3] * ((65536 - sp) * 5 >> 6) - (var ? 0 : I->a[3] * 1500);          /* octaves, Q16 */
        flt2(I, 0, x, n, hzc((s32)(17000u * (ex2(oct) >> 4) >> 12)), kres(I->a[2]), FSVF_LPF);
    }
    if (I->a[4]) {
        s32 g = lim(32768 - (65536 - sp) / 2 * I->a[4] / 100, 1, 32767);
        gains(x, s[5] ? s[5] : 32767, g, n);
        s[5] = g;
    }
    return 0;
}

/* Back Spin: LENGTH ticks, SPEED, BACK SW */
static BF int a_spin(struct fxi *I, s32 *x, u32 n, int var)
{
    s32 *s = I->s;                             /* 0 on, 1 frames left, 2 the position Q15, 3 the length, 4 it sounds */
    (void)var;
    if (!I->a[2]) s[0] = 0;
    else if (!s[0]) {
        s[0] = 1;
        s[1] = s[3] = (s32)(frames(I, I->a[0]) >> 15);
        s[2] = (s32)((I->wp - 2u) << 15);
    }
    if (s[0] && s[1] > 0) {
        s32 sp0 = 32768 + I->a[1] * 983;       /* 1 .. 4 x, slowing down to a stop */
        u32 p = (u32)s[2], i, j;
        for (i = 0; i < n; i += 8, x += 16) {  /* its speed every 8 frames */
            s32 left = s[1] > 0 ? s[1] : 0, sp = (sp0 >> 3) * ((left >> 2) * 1024 / (s[3] / 4 + 1)) >> 7;
            u32 used = (I->wp - (p >> 15)) & I->mask;
            if (used + 36u > I->age || !left || !sp) { for (j = 0; j < 16; j++) x[j] = 0; }
            else {
                p -= (u32)sp;
                seg(I, p, -sp, x, 8);
                p -= (u32)(sp * 7);
                if (left < 256) for (j = 0; j < 16; j++) x[j] = mul(x[j], lim(left - (s32)(j >> 1), 0, 255) << 23);
            }
            s[1] -= 8;
        }
        s[2] = (s32)p;
        s[4] = 1;
        return 1;                              /* (the lines wait) */
    }
    wr(I, x, n);
    if (s[4]) { s[4] = 0; gains(x, 0, 32767, n); }
    return 0;
}

/* ---- the reverb: four all-passes into an 8-line feedback delay network.  size Q16, t60 ms, damp Q31 ---- */
static const uint16_t RV_LEN[8] = { 1553, 1789, 2053, 2341, 2677, 3001, 3413, 3967 };
static const uint16_t RV_AP[4] = { 241, 557, 197, 613 };
/* n int16 from frame p of a ring of len (a power of 2): in the stage */
static BF const int16_t *ring_rd(const int16_t *b, u32 len, u32 p, u32 n)
{
    u32 off, a, l, m;
    p &= len - 1u;
    off = p & 7u;
    a = p - off;
    l = (off + n + 7u) >> 3;
    m = (len - a) >> 3;
    if (m > l) m = l;
    cf_lines(LS, b + a, m);
    if (l > m) cf_lines(LS + 8 * m, b, l - m);
    return LS + off;
}
static BF void reverb(struct fxi *I, s32 *x, u32 size, u32 t60, s32 damp, s32 *lp, u32 n)
{
    s32 *q[8];
    u32 i, wp = I->wp;
    int k;
    for (k = 0; k < 4; k++) {
        int16_t *b = I->rv + 8u * RVL + (u32)k * RVA, *w = LS + 32;     /* (the stage: read below 32 + 8, written above) */
        s32 *y = x + (k >> 1);
        u32 d = RV_AP[k];
        const int16_t *r = ring_rd(b, RVA, wp - d, n);
        int ok = I->age > d;
        w = LS + 48;
        for (i = 0; i < n; i++, y += 2) {
            s32 p = ok ? r[i] << 8 : 0, v = *y - mul(p, 1288490188);
            w[i] = (int16_t)sat16(v >> 8);
            *y = p + mul(v, 1288490188);
        }
        cf_lines(b + (wp & (RVA - 1u)), w, n >> 3);
    }
    for (k = 0; k < 8; k++) {
        const int16_t *r;
        u32 d = (u32)lim((s32)((u32)RV_LEN[k] * (size >> 4) >> 12), 70, 4030);
        /* (its gain for T60: 2^(-9.966 d / (SR t60)), Q31; times the damping) */
        s32 g = (s32)((ex2(-(s32)(d * 14810u / (t60 ? t60 : 1u) * (44100u / PL_SR_HZ))) << 15) - 1u), z = lp[k], c;
        if (g < 0) g = ONE;
        c = mul(g, damp);
        q[k] = T(0) + k * (int)F;
        if (I->age <= d) { for (i = 0; i < n; i++) q[k][i] = 0; continue; }
        r = ring_rd(I->rv + (u32)k * RVL, RVL, wp - d, n);
        for (i = 0; i < n; i++) q[k][i] = z = cf_q31x2(r[i] << 8, c, z, ONE - damp);
        lp[k] = z;
    }
    for (k = 0; k < 8; k++) {                  /* Householder: x - sum / 4 (the sums: once, in the input's place) */
        int16_t *w = LS;
        s32 *y = q[k];
        if (!k)
            for (i = 0; i < n; i++) {
                s32 a = q[0][i] + q[4][i], b = q[2][i] + q[6][i], c = q[1][i] + q[5][i], d = q[3][i] + q[7][i];
                s32 h = (a + b + c + d) >> 2, l = x[2 * i] >> 1, r = x[2 * i + 1] >> 1;
                x[2 * i] = (a - b) >> 1;
                x[2 * i + 1] = (c - d) >> 1;
                T(5)[2 * i] = l - h;
                T(5)[2 * i + 1] = r - h;
            }
        for (i = 0; i < n; i++) w[i] = (int16_t)sat16((y[i] + T(5)[2 * i + (k & 1u)]) >> 8);
        cf_lines(I->rv + (u32)k * RVL + (wp & (RVL - 1u)), w, n >> 3);
    }
}
/* a one-pole low pass's factor for hz: 1 - 2^(-9.0647 hz / SR), Q31 */
static BF s32 pole(s32 hz)
{
    return (s32)(0x7fffffffu - (ex2(-(s32)((u32)hz * (594066u / (PL_SR / 100u)) / 100u)) << 15) + 1u);
}
/* size 0..100, T60 ms, LOW CUT, HIGH CUT, PRE DELAY ms, modulation (Ha-Dou) */
static BF int a_rev(struct fxi *I, s32 *x, u32 n, int var)
{
    u32 d = frames(I, I->a[4]), inc, ph = 0;
    (void)var;
    if (I->a[2]) flt2(I, 0, x, n, hzc(I->a[2]), K12_FLAT, FSVF_HPF);
    wr(I, x, n);
    if (I->a[5]) {                             /* waves: the delay swings, one side against the other */
        s32 a = I->a[5] * 3 << 15, *y = T(0), u, v;
        u32 i;
        ph = lfo(I, 550, n, &inc);
        u = mul(a, pl_sin(ph) << 16);
        v = mul(a, pl_sin(ph + inc * n) << 16);
        d += (u32)a;
        rd(I, d + (u32)u, d + (u32)v, x, n);
        rd(I, d - (u32)u, d - (u32)v, y, n);
        for (i = 1; i < 2 * n; i += 2) x[i] = y[i];
    } else rd(I, d, d, x, n);
    reverb(I, x, (u32)(9000 + I->a[0] * 560), (u32)I->a[1], pole(I->a[3] ? I->a[3] : 15000), &I->s[8], n);
    if (I->a[5]) {
        s32 g0 = 32767 - (I->a[5] * (tri(ph * 3u) >> 16) >> 7), g1 = 32767 - (I->a[5] * (tri((ph + inc * n) * 3u) >> 16) >> 7);
        s32 d0 = (g1 - g0) / (s32)n;
        u32 i;
        for (i = 0; i < 2 * n; i += 2, g0 += d0) {
            x[i] = cf_q15(x[i], g0);
            x[i + 1] = cf_q15(x[i + 1], g1 - (g0 - g1));
        }
    }
    return 0;
}

/* resonators: BRIGHT | FEEDBACK << 8, PANNING | ENV MOD << 8, six notes a byte each (255 none), detune (cents) */
static BF int a_reso(struct fxi *I, s32 *x, u32 n, int var)
{
    s32 *in = T(0), *o = T(1), *y = T(2);
    s32 br = I->a[0] & 255, fb = (I->a[0] >> 8) & 255, gi = (120 - fb) * 17895697, pan = I->a[1] & 255, em = (I->a[1] >> 8) & 255, pk = 0, al, g;
    u32 i;
    int k;
    (void)var;
    for (i = 0; i < n; i++) {
        s32 v = (x[2 * i] + x[2 * i + 1]) >> 1;
        in[i] = mul(v, gi);
        if (iab(v) > pk) pk = iab(v);
        o[2 * i] = o[2 * i + 1] = 0;
    }
    I->s[0] = pk > I->s[0] ? pk : I->s[0] - (I->s[0] >> 7);
    al = pole(600 + br * br * 18 / 10);
    fb = fb * 100 + 80 + (em * 60 * (lim(I->s[0], 0, FS1 / 4) >> 9) >> 12);
    g = lim(fb, 0, 9960) * 214748;
    for (k = 0; k < 6; k++) {
        s32 nt = (I->a[2 + k / 2] >> (k & 1 ? 8 : 0)) & 255, lp = I->s[8 + k], w = (k & 1 ? 1 : -1) * pan * 5368709;
        int16_t *b = I->rv + (u32)k * RVL;
        u32 d, wp = I->wp, at = 0;
        if (nt == 255) continue;
        while (nt > 96) nt -= 12;              /* (a period of 21 frames or more) */
        /* the period, Q12 frames: SR / (440 2^((n - 69) / 12)), less the low pass's own delay (1 - a) / a */
        d = (ex2((69 - nt) * 5461 + (k & 1 ? I->a[5] : -I->a[5]) * 55) >> 6) * (PL_SR_HZ / 50u) / 550u * 25u / 40u * 4u / 4u;
        d -= (u32)lim((s32)((ONE - al) / (al >> 12)), 0, (s32)d / 2);
        d = (u32)lim((s32)d, 10 << 12, (s32)((RVL - 40u) << 12));
        while (at < n) {                       /* pieces no longer than the period: 8 frames at a time, a line */
            u32 m = (d >> 12) - 1u, q, j;
            const int16_t *r;
            int16_t *z = LS + 48;
            m = m > n - at ? n - at : m & ~7u;
            q = ((wp + at) << 12) - d;
            r = ring_rd(b, RVL, q >> 12, m + 1u);
            q = (q & 4095u) << 3;              /* the fraction, the same all along */
            if ((d >> 12) + 2u >= I->age + at) { for (j = 0; j < m; j++) { y[j] = in[at + j]; z[j] = (int16_t)sat16(in[at + j] >> 8); } }
            else
                for (j = 0; j < m; j++) {
                    s32 u = (r[j] << 8) + (((r[j + 1] - r[j]) * (s32)q) >> 7), v;
                    lp += mul(u - lp, al);
                    v = in[at + j] + mul(lp, g);
                    z[j] = (int16_t)sat16(v >> 10);     /* (two bits of head room: a resonance's) */
                    y[j] = v;
                }
            cf_lines(b + ((wp + at) & (RVL - 1u)), z, m >> 3);
            for (j = 0; j < m; j++) {
                s32 a, c;
                cf_q31p(y[j], (1 << 30) - w, y[j], (1 << 30) + w, &a, &c);
                o[2 * (at + j)] += a;
                o[2 * (at + j) + 1] += c;
            }
            at += m;
        }
        I->s[8 + k] = lp;
    }
    for (i = 0; i < 2 * n; i++) x[i] = clip(o[i]);
    return 0;
}

/* Cloud Delay: WINDOW, PITCH x 10, FEEDBACK -100..100, CLOUDY, LOFI */
static BF int a_cloud(struct fxi *I, s32 *x, u32 n, int var)
{
    s32 *s = I->s, *e = T(0), rt = (s32)ex2(I->a[1] * 546), g = I->a[2] * 19000000;
    u32 wn = 1500u + (u32)I->a[0] * 200u, d = (2u + F) << 15, i;
    (void)var;
    for (i = 0; i < 2 * n; i++) e[i] = 0;
    shift(I, 0, d, (u32 *)&s[0], rt + (rt >> 9), 65536, wn, e, n);      /* the grains, fed back */
    shift(I, 1, d + (wn << 13), (u32 *)&s[1], rt - (rt >> 9), 65536, wn, e + 1, n);
    for (i = 0; i < 2 * n; i++) x[i] = clip(x[i] + mul(e[i], g));
    wr(I, x, n);
    if (I->a[4])
        for (i = 0; i < 2 * n; i += 2) {
            if (!(i & 15u)) { s[2] = e[i] >> 15 << 15; s[3] = e[i + 1] >> 15 << 15; }
            e[i] = s[2];
            e[i + 1] = s[3];
        }
    if (I->a[3]) {
        s32 c = I->a[3] * 21474836;
        for (i = 0; i < 2 * n; i++) { x[i] = e[i]; T(3)[i] = 0; }
        for (i = 0; i < 2 * n; i++) LS[272 - 2 * F + i] = (int16_t)sat16(e[i] >> 8);   /* (the stage's end: the reverb leaves it) */
        reverb(I, x, 30000, 2500, 900000000, &s[8], n);
        for (i = 0; i < 2 * n; i++) x[i] = cf_q31x2(x[i], c, LS[272 - 2 * F + i] << 8, ONE - c / 2);
    } else
        for (i = 0; i < 2 * n; i++) x[i] = e[i];
    return 0;
}

/* ------------------------------------------------------------------ the voice */
/* The pitch, looked for at SR / 4 (a ring of 512 in the effect's memory): the mean difference with itself at each lag,
 * the first dip well under the mean so far.  First every second sample and every second lag, a part of the lags a
 * block (they go over a copy of the ring's last PW samples), then the lags around the dip with all of them */
#define DEC   4
#define DW    220                              /* the samples compared */
#define LAG0  14
#define LAG1  140
#define PW    (DW + LAG1 + 8)                  /* = 368 */
#define NLAG  ((LAG1 - LAG0) / 2 + 3)          /* the lags LAG0 - 2, LAG0 .. LAG1 + 2, by two */
static BF u32 amdf(const int16_t *b, int k, int by)     /* b: the last sample */
{
    const int16_t *p = b, *q = b - k;
    u32 a = 0;
    int i;
    for (i = DW / by; i; i--) {
        s32 e = *p - *q;
        p -= by;
        q -= by;
        a += (u32)(e < 0 ? -e : e);
    }
    return a * (u32)by >> 2;
}
static BF void pitch(struct fxi *I)            /* s[0]: the period, frames Q8 (0: none); s[2]: how far the search is */
{
    int16_t *ring = I->rv, *cp = I->rv + 512, *dv = I->rv + 1024, *b = (int16_t *)(void *)T(0);
    s32 *s = I->s;
    int k;
    if (!s[2]) {                               /* a new search: the ring's last PW samples, in a row */
        u32 e = (u32)s[1] & 511u, a = (e + 512u - PW) & 511u, i;
        if (I->age < 2600u) return;
        for (i = 0; i < PW; i++) cp[i] = ring[(a + i) & 511u];
        s[4] = 0;
    }
    cf_lines(b, cp, (PW + 7) / 8);
    b += PW - 1;
    if (s[2] < NLAG) {
        for (k = 0; k < 6 && s[2] < NLAG; k++, s[2]++) {
            u32 a = amdf(b, LAG0 - 2 + 2 * s[2], 2) >> 4;
            dv[s[2]] = (int16_t)(a > 32767u ? 32767u : a);
        }
        return;
    }
    s[2] = 0;
    {
        int best = 0, found = 0;
        u32 sum = 0, last = 0xffffffffu, d[5];
        for (k = 1; k < NLAG - 1; k++) {
            u32 v = (u32)dv[k];
            sum += v;
            if (k > 2 && v * (u32)k * 16u / (sum + 1u) < 6u) found = 1;
            if (found) {
                if (v >= last) break;
                best = LAG0 - 2 + 2 * k;
            }
            last = v;
        }
        if (best <= LAG0 || best >= LAG1) { s[0] = 0; return; }
        for (k = 0; k < 5; k++) d[k] = amdf(b, best - 2 + k, 1);
        for (k = 2, found = 1; found <= 3; found++) if (d[found] < d[k]) k = found;
        {                                      /* the dip's bottom between the lags */
            s32 y0 = (s32)d[k - 1], y1 = (s32)d[k], y2 = (s32)d[k + 1], den = 2 * (y0 - 2 * y1 + y2), o = 0;
            if (den > 0) o = ((y0 - y2) << 6) / ((den >> 2) + 1);
            s[0] = ((best - 2 + k) * 256 + lim(o, -128, 128)) * DEC;
        }
    }
}
/* a voice of grains: every period / ratio one of twice that length, read at `form` (Q15): z: 0 the phase, 1-2 the
 * grains' positions, 3 the last one's start; added to every second word of o */
static BF void grains(const struct fxi *I, s32 *z, s32 per, s32 ratio, s32 form, s32 *o, u32 n)
{
    u32 ph = (u32)z[0], P = (u32)lim((s32)cf_udiv64((u32)per >> 16, (u32)per << 16, (u32)ratio, 0), 30 << 8, 1500 << 8), i = 0;
    u32 inc = cf_udiv64(128u, 0, P, 0);        /* half a turn a grain */
    u32 ahead = form > 32768 ? (P >> 7) * (u32)(form - 32768) : 0;      /* (read faster: it starts further back) */
    if (I->age < 9000u) return;
    while (i < n) {
        u32 m = n - i, t = (0x7fffffffu - (ph & 0x7fffffffu)) / inc + 1u;    /* frames until the next grain */
        int k;
        if (t - 1u < m) m = t - 1u;            /* (the frame it starts at is the next piece's first) */
        if (!m) {                              /* a new grain, a whole number of periods from the last */
            u32 to = ((I->wp + i) << 15) - ((u32)per << 7) * 3u - ahead, a = (u32)z[3], gap = to - a;
            k = ph + inc < ph ? 0 : 1;
            if (gap > 0x7fffffffu || gap > (u32)per << 11) a = to;
            else while (to - a >= (u32)per << 7) a += (u32)per << 7;
            z[3] = (s32)a;
            z[1 + k] = (s32)a;
            m = 1;
        }
        for (k = 0; k < 2; k++) {
            seg_tri(I, 0, (u32)z[1 + k], form, ph + inc + (k ? 0x80000000u : 0), inc, o + 2 * i, m);
            z[1 + k] = (s32)((u32)z[1 + k] + (u32)form * m);
        }
        ph += inc * m;
        i += m;
    }
    z[0] = (s32)ph;
}
static const int8_t MAJ[7] = { 0, 2, 4, 5, 7, 9, 11 };
/* note (cents) -> the nearest of the key's scale, then `deg` of its steps up */
static BF s32 in_key(s32 c, int key, int deg)
{
    s32 n = (c + 50) / 100, best = n, k, o, i, bd = 9999, bi = 0;
    if (!key) return (best + deg * 12 / 7) * 100;
    for (o = n / 12 - 1; o <= n / 12 + 1; o++)
        for (i = 0; i < 7; i++) {
            k = o * 12 + (key - 1) + MAJ[i];
            if (iab(k * 100 - c) < bd) { bd = iab(k * 100 - c); best = k; bi = o * 7 + i; }
        }
    if (deg) {
        bi += deg;
        best = bi / 7 * 12 + MAJ[bi % 7] + key - 1;
    }
    return best * 100;
}
/* Auto Pitch, Harmony: PITCH cents, FORMANT cents, AT PITCH, KEY (0 chromatic, 1.. C..), ROBOT, two harmony voices
 * (a byte each: 0 none, 1..127 semitones + 64, 128.. steps of the scale + 192) */
static BF int a_voice(struct fxi *I, s32 *x, u32 n, int var)
{
    s32 *s = I->s, *y = T(3), per, c, tgt, form = (s32)ex2(I->a[1] * 5461 / 100) >> 1;
    u32 i;
    int k;
    (void)var;
    for (i = 0; i < 2 * n; i += 2) x[i] = x[i + 1] = (x[i] + x[i + 1]) >> 1;
    wr(I, x, n);
    for (i = 0; i < 2 * n; i += 2 * DEC)
        I->rv[s[1]++ & 511] = (int16_t)sat16((x[i] + x[i + 2] + x[i + 4] + x[i + 6]) >> 10);
    pitch(I);
    if (s[0]) s[3] = s[0];
    per = s[3] ? s[3] : 256 * 300;
    /* the note, cents: 6900 + 1200 log2(SR 256 / per / 440) */
    c = 6900 + (((lg2(PL_SR * 256u / 11u) - lg2((u32)per * 40u)) >> 4) * 1200 >> 12);
    for (i = 0; i < 2 * n; i++) y[i] = 0;
    for (k = 0; k < 2; k++) {
        s32 h = (I->a[5] >> (k ? 8 : 0)) & 255, q;
        if (!h && (k || I->a[5])) continue;
        q = in_key(c, I->a[3], h >= 128 ? h - 192 : 0);
        if (h && h < 128) q += (h - 64) * 100;
        tgt = I->a[4] ? 4800 + (I->a[3] ? I->a[3] - 1 : 0) * 100 : s[0] || h ? c + (q - c) * (h ? 100 : I->a[2]) / 100 : c;
        tgt += I->a[0] - c;
        grains(I, &s[8 + k * 4], per, (s32)ex2(lim(tgt, -3600, 3600) * 5461 / 100), form, y + k, n);
    }
    if (I->a[5] >> 8 & 255)                    /* two voices: one a side, a part of it on the other */
        for (i = 0; i < 2 * n; i += 2) {
            x[i] = y[i] + (y[i + 1] >> 2) + (y[i + 1] >> 3);
            x[i + 1] = y[i + 1] + (y[i] >> 2) + (y[i] >> 3);
        }
    else
        for (i = 0; i < 2 * n; i += 2) x[i] = x[i + 1] = y[i];
    return 0;
}

/* Vocoder: four notes a byte each (255 none), FORMANT, TONE */
#define VB 8
static BF int a_voco(struct fxi *I, s32 *x, u32 n, int var)
{
    s32 *s = I->s, *y = T(0), *u = T(1);       /* s: 0-3 the saws, 4.. the levels, 4 + VB.. each band's two filters */
    u32 i;
    int k;
    (void)var;
    for (i = 0; i < 2 * n; i += 2) {           /* the voice in the even words, the carrier in the odd ones */
        y[i] = (x[i] + x[i + 1]) >> 1;
        y[i + 1] = (s32)rnd() >> 13;           /* (a breath of noise) */
        x[i] = 0;
    }
    for (k = 0; k < 4; k++) {
        s32 nt = (I->a[k / 2] >> (k & 1 ? 8 : 0)) & 255;
        u32 p = (u32)s[k], inc;
        if (nt == 255) continue;
        inc = (ex2((nt - 69) * 5461) >> 4) * (u32)(440.0 * 1048576.0 / PL_SR_HZ);          /* 2^32 440 / SR x 2^(..) */
        for (i = 1; i < 2 * n; i += 2) { p += inc; y[i] += (s32)p >> 11; }
        s[k] = (s32)p;
    }
    for (k = 0; k < VB; k++) {
        struct flt_svf q;
        s32 c = hzc((s32)(150u * (ex2(k * 45875) >> 4) >> 12)), e = s[4 + k], g, d, *z = &s[4 + VB + k * 4];   /* 150 Hz .. 4.5 kHz */
        for (i = 0; i < 2 * n; i++) u[i] = y[i];
        svf_set(&q, c, 2000);
        flt_svf(u, n, z, &q, FSVF_BPF);
        svf_set(&q, c + I->a[2] * 103 / 100, 2000);
        flt_svf(u + 1, n, z + 2, &q, FSVF_BPF);
        g = e;
        for (i = 0; i < 2 * n; i += 2) e += ((iab(u[i]) << 2) - e) >> 8;
        s[4 + k] = e;
        g = lim(g, 0, (1 << 24) - 1) << 7;     /* (level x 16 / full scale, a half in Q31 / 16) */
        d = ((lim(e, 0, (1 << 24) - 1) << 7) - g) / (s32)n;
        for (i = 0; i < 2 * n; i += 2, g += d) x[i] += mul(u[i + 1] << 6, g) << 1;
    }
    for (i = 0; i < 2 * n; i += 2) x[i] = x[i + 1] = clip(x[i]);
    eq2(I, 0, -I->a[3] / 8, I->a[3] / 8, x, n);
    return 0;
}
_Static_assert(4 + VB + VB * 4 <= 44, "the vocoder's state");

/* ------------------------------------------------------------------ an effect */
/* its stereo line (frames, a power of 2) and its own memory (bytes) */
static const struct { alg run; uint8_t line; uint32_t own; } ALG[A_N] = {
    [A_FILT] = { a_filt, 0, 0 }, [A_RESO] = { a_reso, 0, 6u * RVL * 2u }, [A_DLY] = { a_dly, 16, 0 }, [A_ISO] = { a_iso, 0, 0 },
    [A_LOOP] = { a_loop, 15, 16384u * 4u }, [A_SCAT] = { a_scat, 16, 0 }, [A_DOWN] = { a_down, 16, 0 },
    [A_REV] = { a_rev, 13, RV_BYTES }, [A_SBF] = { a_sbf, 0, 0 }, [A_TAPE] = { a_tape, 16, 0 }, [A_SUPER] = { a_super, 0, 0 },
    [A_SAT] = { a_sat, 0, 0 }, [A_VINYL] = { a_vinyl, 11, 0 }, [A_LOFI] = { a_lofi, 0, 0 }, [A_CHO] = { a_cho, 11, 0 },
    [A_PHA] = { a_pha, 0, 0 }, [A_SLICE] = { a_slice, 0, 0 }, [A_TREM] = { a_trem, 0, 0 }, [A_PS] = { a_ps, 13, 0 },
    [A_RING] = { a_ring, 0, 0 }, [A_EQ] = { a_eq, 0, 0 }, [A_COMP] = { a_comp, 0, 0 }, [A_CLOUD] = { a_cloud, 15, RV_BYTES },
    [A_SPIN] = { a_spin, 16, 0 }, [A_VOICE] = { a_voice, 14, 4096u }, [A_VOCO] = { a_voco, 0, 0 },
};
static BF u32 need(u32 a)
{
    a &= 255u;
    if (a >= A_N || !ALG[a].run) return 0;
    return (ALG[a].line ? 4u << ALG[a].line : 0) + ALG[a].own;
}
/* (the effect asked for, or the one still fading out if it takes more) */
uint32_t mfxr_need(int k) { return need(mfxr_w[k * MFX_NW]); }
uint32_t mfxr_have(int k) { return fm[k].mem ? fm[k].bytes : 0; }
void mfxr_mem(int k, void *mem, uint32_t bytes)
{
    fm[k].mem = 0;
    __asm volatile("" ::: "memory");
    fm[k].bytes = bytes;
    __asm volatile("" ::: "memory");
    fm[k].mem = mem;
}

void mfxr_init(void *scratch)
{
    memset(FX, 0, sizeof FX);
    memset(mfxr_w, 0, sizeof mfxr_w);
#ifndef MFXR_SECOND
    memcpy(pl_sintab, dsp_sin_tab, sizeof pl_sintab);
#endif
    scr = scratch;
    mfxr_act = 0;
    mfxr_w[MFX_W_FPT] = 230u << 16;
    binc_fpt = 0;
    sc.env = 0;
    sc.g = ONE / 4;
}

BF void mfxr_new(int k)
{
    if (mfxr_w[k * MFX_NW] >> 16 & 1u) mfxr_act |= (uint8_t)(1u << k);
}

BF void mfxr_run(int k, int32_t *x, uint32_t n)
{
    struct fxi *I = &FX[k];
    const u32 *w = &mfxr_w[k * MFX_NW], bt0 = mfxr_w[MFX_W_BEAT];
    u32 a = w[0] & 255u, i, nd;
    int on = (w[0] >> 16 & 1u) && a < A_N && ALG[a].run, same = !((w[0] ^ I->w[0]) >> 24) && !((w[0] ^ I->w[0]) & 255u);
    void *mem = fm[k].mem;
    if (I->up && I->ln != mem && need(I->w[0])) { I->up = 0; I->fade = 0; }     /* (its lines taken away) */
    if (!on && !I->fade) {
        I->up = 0;
        mfxr_act &= (uint8_t)~(1u << k);
        return;
    }
    if (!I->up || (!same && !I->fade)) {       /* at rest: the new effect from zero */
        u32 *z = (u32 *)(void *)&I->ph;
        nd = need(a);
        if (nd && (!mem || fm[k].bytes < nd)) return;       /* (the UI task has not given it its memory yet: dry) */
        for (i = 0; i < (sizeof *I - offsetof(struct fxi, ph)) / 4u; i++) z[i] = 0;
        I->up = 1;
        I->age = I->wp = 0;
        I->ln = mem;
        I->mask = (1u << ALG[a].line) - 1u;
        I->rv = (int16_t *)mem + (ALG[a].line ? 2u << ALG[a].line : 0);
        same = 1;
        I->dry = (s32)(w[1] & 0xffffu);
        I->wet = (s32)(w[1] >> 16);
    }
    if (same)
        for (i = 0; i < MFX_NW; i++) I->w[i] = w[i];
    else on = 0;                               /* another effect: this one fades out first, as it was */
    for (i = 0; i < 6; i++) I->a[i] = (int16_t)(I->w[2 + i / 2] >> (i & 1 ? 16 : 0));
    I->a[0] = (I->w[0] & 255u) == A_SLICE ? (s32)(I->w[2] & 0xffffu) : I->a[0];
    if (binc_fpt != mfxr_w[MFX_W_FPT]) {       /* 2^32 / (4608 frames a tick) = 2^39 / (9 fpt) */
        binc_fpt = mfxr_w[MFX_W_FPT];
        binc = binc_fpt ? cf_udiv64(128u, 0, binc_fpt * 9u, 0) : 0;
    }
    a = I->w[0] & 255u;
    for (; n; n -= F, x += 2 * F) {
        s32 *d = T(4), f0 = I->fade, f1, g0 = I->dry, g1 = (s32)(I->w[1] & 0xffffu), h0 = I->wet, h1 = (s32)(I->w[1] >> 16);
        int mixed;
        f1 = on && I->age > WARM ? lim(f0 + 8192, 0, 32768) : on ? 0 : lim(f0 - 8192, 0, 32768);   /* over four pieces */
        g1 = g0 + (iab(g1 - g0) < 8 ? g1 - g0 : (g1 - g0) / 4);
        h1 = h0 + (iab(h1 - h0) < 8 ? h1 - h0 : (h1 - h0) / 4);
        mixed = f0 != 32768 || f1 != 32768 || g0 || g1;
        if (mixed) for (i = 0; i < 2 * F; i++) d[i] = x[i];
        if (!ALG[a].run(I, x, F, (int)(I->w[0] >> 8 & 255u))) {
            I->wp += F;
            I->age += F;
            if (I->mask && I->age > I->mask - 128u) I->age = I->mask - 128u;
        }
        mfxr_w[MFX_W_BEAT] += binc * F;
        if (mixed) {                           /* dry (1 + f (g - 1)) + effect x f h, the gains / 8 in Q31 */
            s32 u0, u1, v0, v1, du, dv;
            u0 = 4096 - (f0 >> 3) + (g0 * f0 >> 15);
            u1 = 4096 - (f1 >> 3) + (g1 * f1 >> 15);
            v0 = (h0 * f0 >> 15) << 16;
            v1 = (h1 * f1 >> 15) << 16;
            u0 <<= 16;
            u1 <<= 16;
            du = (u1 - u0) / (s32)F;
            dv = (v1 - v0) / (s32)F;
            for (i = 0; i < 2 * F; i += 2) {
                x[i] = cf_q31x2(d[i] << 3, u0, x[i] << 3, v0);
                x[i + 1] = cf_q31x2(d[i + 1] << 3, u0, x[i + 1] << 3, v0);
                u0 += du;
                v0 += dv;
            }
        } else if (h0 != 4096 || h1 != 4096) {
            s32 v0 = h0 << 16, dv = ((h1 - h0) << 16) / (s32)F;
            for (i = 0; i < 2 * F; i += 2, v0 += dv) cf_q31p(x[i] << 3, v0, x[i + 1] << 3, v0, &x[i], &x[i + 1]);
        }
        I->fade = f1;
        I->dry = g1;
        I->wet = h1;
        if (!on && !f1) { I->up = 0; break; }  /* (out: the rest of the block as it came) */
    }
    mfxr_w[MFX_W_BEAT] = bt0;
}

/* ------------------------------------------------------------------ the side chain */
BF void mfxr_side(uint32_t at, uint32_t src, uint32_t tgt, uint32_t w, int32_t *x, uint32_t n)
{
    u32 i;
    if (src == at) {
        s32 e = sc.env, pk = 0;
        for (i = 0; i < 2 * n; i++) if (iab(x[i]) > pk) pk = iab(x[i]);
        /* the release, ~2 ms .. ~400 ms (RELEASE 0..255): its step for 64 frames, taken n / 64 times */
        {
            s32 k = lim((s32)(ex2(-(s32)(w >> 16 & 255u) * 1900 - (6 << 16)) << 15), 1 << 18, 1 << 25) * 32;
            for (i = 0; i < n; i += 64u) e -= mul(e, k);
        }
        sc.env = pk > e ? pk : e;
    }
    if (tgt == at) {
        s32 o = lg2((u32)sc.env + 1u) - (23 << 16) + (s32)(w & 255u) * 2056, g = sc.g, g1, d;   /* 0 .. -48 dB */
        o = o > 0 ? cf_smulsh(o, (s32)(w >> 8 & 255u) * 1028, 16) : 0;
        g1 = lim((s32)(cf_umulsh(db((s32)(w >> 24)), ex2(-o), 16) << 13), 0, ONE);              /* / 4 */
        d = (g1 - g) / (s32)n;
        for (i = 0; i < 2 * n; i += 2, g += d) cf_q31p(x[i] << 2, g, x[i + 1] << 2, g, &x[i], &x[i + 1]);
        sc.g = g1;
    }
}
