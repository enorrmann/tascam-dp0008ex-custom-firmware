/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Philip Bos (ECHOFIELD), DP-008EX port.
 *
 * DSP effect module "echofx": ECHOFIELD's half-rate section (FM-1
 * app/dsp/engine.c half_rate) on the effects DSP: the echo (filtered,
 * saturated feedback, ping-pong), four diffusers into an 8-line FDN
 * (Householder) with damping and two modulated lines, the +12 st shimmer
 * fed back into it; then the dry factor on the echo and the width (M / S)
 * on all of it, as the FM-1 applied them after.  The FM-1 ran it at
 * 22 050 Hz; here the runtime's rate divider does the same (min_div 2).
 *
 * The send (FXH_SEND_A, stereo) is the engine's filtered signal at the
 * output's level, at half (the 16-bit link's headroom: doubled here); the
 * return, added to the dry output, makes the FM-1's output.  The
 * parameters are the engine's (core/ef.h FXP_*), already mapped: the main
 * CPU computes the curves (pow, exp) at control rate.
 *
 * Memory (pools A 72 KB + B 17 KB, fxapi.h): the echo line at the full
 * processing rate, 1 s stereo packed 12 + 12 bits in 3 bytes (66 KB; 1.0 =
 * 1024, +-2 as the FM-1's int16 line); the FDN lines int16 (1.0 = 8192),
 * one allocation each, the longest first (they share B and A's rest); the
 * shimmer line in the module's bss.  The feedback paths round (products)
 * and truncate toward zero (the lines): no DC, a tail that reaches zero.
 * Rules (fxapi.h): no libc, no divide instruction, no 64-bit.
 *
 * By blocks (FXH_BLOCK, kernel 1.58): process() runs each stage over the
 * block (24 frames at 22 050 Hz), with few values alive in each, its
 * products on the EMAC in pairs (cfint.h, PORTING.md rules 2, 17, 20), and
 * looks at the link between stages.  The words are those of the frame by
 * frame version, host/echofx_ref.c, the model (host/blktest.c, every block
 * size): every loop of the effect is longer than a block, and where one can
 * be shorter (the echo at a few ms) the block is cut to it.
 */
#include "fxlib.h"
#include "cfint.h"

enum { P_TIME, P_FB, P_ECHO, P_PING, P_REV, P_T60, P_DAMP, P_SHIM, P_DRY, P_WIDTH, NP };

static int init(const struct fx_host *h);
static void set_param(uint32_t id, int32_t v);
static void process(const int32_t *in, int32_t *out, uint32_t n);
extern char _image_end[], _bss_end[];
static const char onoff[] = "off|on";


__attribute__((section(".fxhdr"), used))
const struct fx_module fx_module = {
    FX_MAGIC, FX_API, "echofx", FX_ADDR(_image_end), FX_ADDR(_bss_end), NP, FXH_SEND_A | FXH_BLOCK, 2,
    {
        { "Time", 20, 1000, 520, FXU_MS, FXF_TIMECOMP, 0 },
        { "Feedback", 0, 920, 441, FXU_NONE, 0, 0 },
        { "Echo", 0, 1000, 180, FXU_NONE, 0, 0 },
        { "PingPong", 0, 1, 1, FXU_LIST, 0, onoff },
        { "Reverb", 0, 1000, 540, FXU_NONE, 0, 0 },
        { "T60", 100, 20000, 7000, FXU_MS, 0, 0 },
        { "Damp", 200, 10000, 4157, FXU_HZ, 0, 0 },
        { "Shimmer", 0, 1000, 220, FXU_NONE, 0, 0 },
        { "Dry", 0, 1000, 772, FXU_NONE, 0, 0 },
        { "Width", 0, 1200, 1080, FXU_NONE, 0, 0 },
    },
    init, set_param, process,
};

#define NFDN 8
#define FDN_ROOM 16
#define SHIM_LEN 2048u
#define SHIM_W 1024

static const uint16_t FDN_BASE[NFDN] = {1499, 1889, 2381, 2803, 3191, 3607, 4027, 4513};   /* at 48 kHz */
static const uint16_t AP_BASE[4] = {142, 107, 379, 277};

static uint8_t *dly;                      /* 3 bytes a frame: L 12 bits, R 12 bits */
static int16_t *fdn[NFDN], *ap[4], shim[SHIM_LEN];
static uint32_t dlen, dw, fs, dv, kms;  /* kms: ms x 64 -> Q8 samples, x 2^-8 */
static int32_t dlp[2], dts;               /* echo: low-pass Q15, smoothed time Q16 ms */
static uint32_t flen[NFDN], fcap[NFDN], fw[NFDN], alen[4], aw[4];
static int32_t flp[NFDN], g[NFDN], fe[NFDN], ae[4];   /* damping states Q23, line gains Q15, store residuals */
static uint32_t ph1, ph2, ph1_inc, ph2_inc, modk;
static int32_t mod1, mod5;                /* Q8 samples */
static uint32_t shw, shph;                /* shimmer: write, phase Q16 */
static int32_t sh_lp, sh_dx, sh_dy, sh_fb, sh_leak, sh_lp_a;   /* sh_dy Q23 */
static int32_t par[NP], dlp_a, damp_a, fbq, tleak;
static void (*link_io)(void);             /* the runtime's: the link looked at between stages */
#define NB 24                             /* frames a block at most (FX_BLOCK / min_div) */
static struct wk {
    int32_t el[NB], er[NB];               /* the echo, then x its gain */
    int32_t y[NFDN][NB], sum[NB];         /* the lines out, their sum / 4 */
    int32_t wl[NB], wr[NB];               /* the reverb */
    int32_t sh[NB + 1];                   /* the shimmer fed back: sh[i] goes into frame i */
    int32_t rin[NB];
} *wk;                                    /* 1444 B of the 1804 pool A has left (at 22 050 Hz) */
static struct { int32_t ge[NB], gr[NB], gs[NB], gd[NB], gw[NB]; } gn;   /* the smoothed gains, Q30: in the slot */
/* smoothed gains, Q15 targets / states (x 256) */
static int32_t t_echo, t_rev, t_shim, t_dry, t_width, s_echo, s_rev, s_shim, s_dry, s_width;

/* x * g >> 15 rounded, |x| < 2^29, with g as Q30 (g Q15 << 15): floor(x g / 2^14) on the EMAC, then its rounding */
#define Q30(g) ((int32_t)((uint32_t)(g) << 15))
static inline int32_t mulr(int32_t x, int32_t g30) { return (cf_q31(x << 2, g30) + 1) >> 1; }
static inline void mulr2(int32_t x0, int32_t g0, int32_t x1, int32_t g1, int32_t *y0, int32_t *y1)
{
    int32_t a, b;
    cf_q31p(x0 << 2, g0, x1 << 2, g1, &a, &b);
    *y0 = (a + 1) >> 1;
    *y1 = (b + 1) >> 1;
}
/* x >> s toward zero (a line's store in a feedback loop) */
static inline int32_t tz(int32_t x, int s) { return x >= 0 ? x >> s : -((-x) >> s); }
/* x / 4 into a line, its remainder carried to the next store (error
 * feedback): no bias, no loss at low levels, the tail decays as the FM-1's */
static inline int16_t store4(int32_t x, int32_t *e)
{
    int32_t v = x + *e, q = v >> 2;
    if ((int16_t)q != q) { *e = 0; return q > 0 ? 32767 : -32768; }
    *e = v & 3;
    return (int16_t)q;
}

/* the FM-1's tanh_fast: x - 4/27 x^3 on +-1.5, +-1 beyond; Q15 */
static inline int32_t tanhq(int32_t x)
{
    int32_t x2;
    if (x >= 49152) return 32768;
    if (x <= -49152) return -32768;
    x2 = ((x >> 1) * (x >> 1)) >> 13;
    return x - (((x2 * 4855) >> 15) * x >> 15);
}

/* sine of a 32-bit phase, Q15 (parabola, ~0.1 % off: the reverb's slow wobble) */
static inline int32_t sin_q15(uint32_t ph)
{
    int32_t x = (int32_t)(ph ^ 0x80000000u) >> 16, ax = x < 0 ? -x : x, y, ay;
    y = ((x * (32768 - ax)) >> 15) * 4;
    ay = y < 0 ? -y : y;
    y += (((y * ay) >> 15) - y) * 7373 >> 15;
    return -y;
}

/* 2^(-e / 65536), Q15 */
static int32_t exp2neg(uint32_t e)
{
    static const uint16_t T[17] = { 32768, 31379, 30048, 28774, 27554, 26386, 25268, 24196, 23170,
                                    22188, 21247, 20347, 19484, 18658, 17867, 17109, 16384 };
    uint32_t i = e >> 16, f = e & 0xffff, k = f >> 12, fr = f & 4095;
    int32_t v;
    if (i >= 15) return 0;
    v = T[k] - (((int32_t)(T[k] - T[k + 1]) * (int32_t)fr) >> 12);
    return v >> i;
}

static uint32_t scaled(uint32_t n48)      /* samples at 48 kHz -> at fs */
{
    return FX_DIVD((n48 * 941u) >> 10, dv);   /* x 44100 / 48000 / div */
}

static inline void io(void) { if (link_io) link_io(); }

static void gains(void)                   /* (~1400 cycles a line: the link looked at between them) */
{
    uint32_t q, t = (uint32_t)par[P_T60];
    for (q = 0; q < NFDN; q++) {
        io();
        /* g = 10^(-3 len / (t60 fs)) = 2^(-9.9658 len / (t60 fs)) */
        uint32_t r = udiv(flen[q] * 1000u << 10, t);           /* len / t60_s x 1024 */
        uint32_t r2 = udiv(r << 6, fs);                        /* len / (t60 fs), Q16 */
        uint32_t e = r2 * 9u + ((r2 * 63296u) >> 16);          /* x 9.9658 */
        g[q] = exp2neg(e);
    }
}

static void update(void)
{
    fbq = (par[P_FB] * 33554) >> 10;      /* per mille -> Q15 */
    t_echo = (par[P_ECHO] * 33554) >> 10;
    t_rev = (par[P_REV] * 33554) >> 10;
    t_shim = (par[P_SHIM] * 33554) >> 10;
    t_dry = (par[P_DRY] * 33554) >> 10;
    t_width = (par[P_WIDTH] * 33554) >> 11;   /* Q14: up to 1.2 */
}

static int init(const struct fx_host *h)
{
    uint32_t i, k;
    dv = h->div;
    fs = h->fs;
    kms = udiv(fs * 256u + 125u, 250u);
    dlen = fs + 8;                        /* 1 s */
    dly = (uint8_t *)h->alloc(dlen * 3);
    if (!dly) return -1;
    for (i = 0; i < NFDN; i++) {
        flen[i] = scaled(FDN_BASE[i]);
        fcap[i] = flen[i] + FDN_ROOM;
    }
    for (k = NFDN; k-- > 0;) {            /* the longest first: B, then the rest of A */
        fdn[k] = (int16_t *)h->alloc(fcap[k] * 2);
        if (!fdn[k]) return -1;
    }
    for (i = 0; i < 4; i++) {
        alen[i] = scaled(AP_BASE[i]) + 1;
        ap[i] = (int16_t *)h->alloc(alen[i] * 2);
        if (!ap[i]) return -1;
    }
    wk = (struct wk *)h->alloc(sizeof *wk);
    if (!wk) return -1;
    link_io = h->io;
    for (i = 0; i < SHIM_LEN; i++) shim[i] = 0;
    ph1_inc = 30194u * dv;                /* 0.31 Hz: 2^32 x 0.31 / 44100 x div */
    ph2_inc = 45775u * dv;                /* 0.47 Hz */
    sh_leak = (int32_t)(187u * dv);       /* 20 Hz DC blocker, Q16: 2 pi 20 / fs */
    sh_lp_a = 13107;                      /* 0.4 */
    dlp_a = lp1_coef(5000, dv);
    tleak = dv >= 4 ? 9 : 10;             /* echo time smoothing ~0.001 a sample at 22 kHz */
    for (i = 0; i < NP; i++) par[i] = fx_module.p[i].def;
    dts = par[P_TIME] << 16;
    update();
    damp_a = lp1_coef((uint32_t)par[P_DAMP], dv);
    gains();
    s_echo = t_echo << 8; s_rev = t_rev << 8; s_shim = t_shim << 8; s_dry = t_dry << 8; s_width = t_width << 8;
    return 0;
}

static void set_param(uint32_t id, int32_t v)
{
    if (id >= NP) return;
    par[id] = v;
    if (id == P_DAMP) damp_a = lp1_coef((uint32_t)v, dv);
    else if (id == P_T60) gains();
    else update();
}

/* a smoothed gain toward its target (~10 ms), state x 256: the block's values, Q30 */
static void glide(int32_t *g, int32_t *st, int32_t t, uint32_t n)
{
    int32_t s = *st, d = (t << 8) - s;
    if (d >= 0 && d < 128) {                      /* there: it moves no more */
        int32_t q = Q30(s >> 8);
        do *g++ = q; while (--n);
        return;
    }
    do {
        s += ((t << 8) - s) >> 7;
        *g++ = Q30(s >> 8);
    } while (--n);
    *st = s;
}

/* the echo's delay in Q8 samples */
static inline int32_t dly_q8(int32_t ms16)
{
    int32_t d = (int32_t)(((uint32_t)(ms16 >> 10) * kms) >> 8);
    if (d < 1 << 8) d = 1 << 8;
    if (d > (int32_t)(dlen - 4) << 8) d = (int32_t)(dlen - 4) << 8;
    return d;
}

#define UNPACK_L(p) (((int32_t)(int8_t)(p)[0] << 4) | ((p)[1] >> 4))
#define UNPACK_R(p) (((int32_t)((uint32_t)(p)[1] << 28) >> 20) | (p)[2])

/* ---- ECHO: smoothed time, filtered and saturated feedback, ping-pong.
 * The line read for n frames (n less than the delay): Q15 out */
static void echo_rd(int32_t *el, int32_t *er, uint32_t n)
{
    int32_t t = par[P_TIME] << 16, e = t - dts, q8, fr, l0, r0, l1, r1;
    const uint8_t *p, *end = dly + 3 * dlen;
    uint32_t i, w = dw;
    if (e >= 0 && e < 1 << tleak) {               /* the time still: one fraction, the next frame again and again */
        q8 = (int32_t)(w << 8) - dly_q8(dts);
        if (q8 < 0) q8 += (int32_t)dlen << 8;
        fr = q8 & 255;
        p = dly + 3 * ((uint32_t)q8 >> 8);
        l0 = UNPACK_L(p);
        r0 = UNPACK_R(p);
        do {
            p += 3;
            if (p == end) p = dly;
            l1 = UNPACK_L(p);
            r1 = UNPACK_R(p);
            *el++ = ((l0 << 8) + (l1 - l0) * fr) >> 3;            /* Q10 x 256 -> Q15 */
            *er++ = ((r0 << 8) + (r1 - r0) * fr) >> 3;
            l0 = l1;
            r0 = r1;
        } while (--n);
        return;
    }
    for (i = 0; i < n; i++) {
        dts += (t - dts) >> tleak;
        q8 = (int32_t)(w << 8) - dly_q8(dts);
        if (++w >= dlen) w = 0;
        if (q8 < 0) q8 += (int32_t)dlen << 8;
        fr = q8 & 255;
        p = dly + 3 * ((uint32_t)q8 >> 8);
        l0 = UNPACK_L(p);
        r0 = UNPACK_R(p);
        p += 3;
        if (p == end) p = dly;
        l1 = UNPACK_L(p);
        r1 = UNPACK_R(p);
        *el++ = ((l0 << 8) + (l1 - l0) * fr) >> 3;
        *er++ = ((r0 << 8) + (r1 - r0) * fr) >> 3;
    }
}

static inline int32_t lim2047(int32_t x) { return x > 2047 ? 2047 : x < -2047 ? -2047 : x; }

/* the feedback into the line: low-pass, gain, saturation, the input, 12 + 12 bits */
static void echo_wr(const int32_t *in, const int32_t *el, const int32_t *er, uint32_t n)
{
    const int32_t a = Q30(dlp_a), fb = Q30(fbq);
    int32_t lp = dlp[0], rp = dlp[1];
    uint8_t *p = dly + 3 * dw, *end = dly + 3 * dlen;
    const int ping = par[P_PING];
    dw += n;
    if (dw >= dlen) dw -= dlen;
    do {
        int32_t dl, dr, l, r, il = in[0] << 1, ir = in[1] << 1;
        in += 2;
        mulr2(*el++ - lp, a, *er++ - rp, a, &dl, &dr);
        lp += dl;
        rp += dr;
        mulr2(lp, fb, rp, fb, &l, &r);
        l = tanhq(l);
        r = tanhq(r);
        if (ping) {
            int32_t x = ((il + ir) >> 1) + r;
            r = l;
            l = x;
        } else {
            l += il;
            r += ir;
        }
        l = lim2047((l + 16) >> 5);               /* Q15 -> Q10, rounded, +-2 */
        r = lim2047((r + 16) >> 5);
        p[0] = (uint8_t)(l >> 4);
        p[1] = (uint8_t)(((l & 15) << 4) | ((r >> 8) & 15));
        p[2] = (uint8_t)r;
        p += 3;
        if (p == end) p = dly;
    } while (--n);
    dlp[0] = lp;
    dlp[1] = rp;
}

static void echo(const int32_t *in, uint32_t n)
{
    int32_t *el = wk->el, *er = wk->er;
    while (n) {                                   /* pieces shorter than the delay (all of the block from ~2 ms up) */
        int32_t t = par[P_TIME] << 16;
        uint32_t d = (uint32_t)dly_q8(t < dts ? t : dts) >> 8, m = d > 2 ? d - 1 : 1;
        if (m > 12) m = 12;                       /* (1.59) a look at the link at least every 12 frames of echo_wr */
        if (m > n) m = n;
        echo_rd(el, er, m);
        io();
        echo_wr(in, el, er, m);
        io();
        in += 2 * m;
        el += m;
        er += m;
        n -= m;
    }
}

/* ---- REVERB: n frames of a line through its damping (state Q23) and its gain.  A frame's gain and the next
 * one's damping do not wait for each other: one pair of products. */
static void line_run(int32_t *y, const int16_t *p, uint32_t n, int32_t *st, int32_t a, int32_t gq)
{
    int32_t lp = *st, d;
    lp += mulr((*p++ << 10) - lp, a);
    while (--n) {
        int32_t o;
        mulr2((*p++ << 10) - lp, a, lp >> 8, gq, &d, &o);
        lp += d;
        *y++ = o;
    }
    *y = mulr(lp >> 8, gq);
    *st = lp;
}

static void line_rd(uint32_t q, uint32_t n)
{
    uint32_t cap = fcap[q], r = fw[q] + cap - flen[q], m;
    int32_t *y = wk->y[q];
    if (r >= cap) r -= cap;
    m = cap - r;
    if (m > n) m = n;
    line_run(y, fdn[q] + r, m, &flp[q], Q30(damp_a), Q30(g[q]));
    if (m < n) line_run(y + m, fdn[q], n - m, &flp[q], Q30(damp_a), Q30(g[q]));
}

/* a modulated line: from frame i, n frames with the read mod (Q8) samples further back */
static void line_rd_mod(uint32_t q, uint32_t i, uint32_t n, int32_t mod)
{
    const int16_t *line = fdn[q], *p, *end = line + fcap[q];
    const int32_t a = Q30(damp_a), gq = Q30(g[q]);
    uint32_t cap = fcap[q], w = fw[q] + i, r;
    int32_t rp, fr, v0, v1, lp = flp[q], d, o, *y = wk->y[q] + i;
    if (w >= cap) w -= cap;
    rp = (int32_t)((w + cap - flen[q]) << 8) - mod;
    if (rp < 0) rp += (int32_t)cap << 8;
    r = (uint32_t)rp >> 8;
    if (r >= cap) r -= cap;
    fr = rp & 255;
    p = line + r;
    v0 = *p;
#define NEXT (p = p + 1 == end ? line : p + 1, v1 = *p, d = (v0 + (((v1 - v0) * fr) >> 8)) << 10, v0 = v1, d)
    d = NEXT;
    lp += mulr(d - lp, a);
    while (--n) {
        d = NEXT;
        mulr2(d - lp, a, lp >> 8, gq, &d, &o);
        lp += d;
        *y++ = o;
    }
#undef NEXT
    *y = mulr(lp >> 8, gq);
    flp[q] = lp;
}

/* the sum / 4 the Householder takes off each line, and the reverb out (x 0.6) */
static void mix_lines(uint32_t n)
{
    const int32_t *y = wk->y[0];
    int32_t *s = wk->sum, *wl = wk->wl, *wr = wk->wr;
    do {
        int32_t a = y[0] + y[4 * NB], b = y[2 * NB] + y[6 * NB], c = y[NB] + y[5 * NB], d = y[3 * NB] + y[7 * NB];
        y++;
        *s++ = tz(a + b + c + d, 2);
        mulr2(b - a, Q30(19661), c - d, Q30(19661), &a, &b);
        *wl++ = a;
        *wr++ = b;
    } while (--n);
}

/* the shimmer: the reverb an octave up (two heads half a window apart, read at twice the speed, so always on a
 * sample), low-passed, without DC, saturated, for the next frame's input; off under a gain of 32 / 32768 */
static void shimmer(uint32_t i0, uint32_t n)   /* frames i0 .. i0 + n - 1 (n >= 1): ~170 cycles a frame, in halves */
{
    const int32_t *wl = wk->wl + i0, *wr = wk->wr + i0, *gs = gn.gs + i0;
    int32_t *fb = wk->sh + 1 + i0, lp = sh_lp, dx = sh_dx, dy = sh_dy, leak = sh_leak << 16;
    uint32_t w = shw, ph = shph;
    do {
        uint32_t r;
        int32_t tri, a, b;
        if (*gs++ <= Q30(32)) { *fb++ = 0; wl++; wr++; continue; }
        shim[w] = (int16_t)sat16(tz(*wl++ + *wr++, 4));           /* x 0.25, 1.0 = 8192 */
        ph = (ph + 64) & 0xffff;                                  /* 1 / SHIM_W */
        r = w - 2 - ((65536u - ph) >> 6);
        tri = (int32_t)(ph << 1) - 65536;                         /* 1 - |2 ph - 1|, Q15: the other head has the rest */
        tri = (65536 - (tri < 0 ? -tri : tri)) >> 1;
        /* (the second head: ph + 32768, half a window = 512 samples nearer, or further once it has turned) */
        mulr2(shim[r & (SHIM_LEN - 1)] << 2, Q30(tri),
              shim[(r + (ph < 32768u ? 512u : (uint32_t)-512)) & (SHIM_LEN - 1)] << 2, Q30(32768 - tri), &a, &b);
        w = (w + 1) & (SHIM_LEN - 1);
        lp += mulr(a + b - lp, Q30(13107));                       /* 0.4 (sh_lp_a) */
        /* no DC round the loop (~20 Hz high-pass), its state Q23 */
        dy += ((lp - dx) << 8) - ((cf_q31(dy, leak) + 1) >> 1);
        dx = lp;
        *fb++ = tanhq(mulr(dy >> 8, Q30(29491)));                 /* x 0.9 */
    } while (--n);
    shw = w;
    shph = ph;
    sh_lp = lp;
    sh_dx = dx;
    sh_dy = dy;
}

/* the reverb's input: the send, the echo, 0.16 of the shimmer */
static void reverb_in(const int32_t *in, uint32_t n)
{
    const int32_t *el = wk->el, *er = wk->er, *sh = wk->sh, *gs = gn.gs;
    int32_t *x = wk->rin;
    do {
        int32_t s = *sh++, gg = *gs++;
        if (s) s = mulr(mulr(s, gg), Q30(5243));
        *x++ = ((((in[0] + in[1]) << 1) + *el++ + *er++) >> 1) + s;
        in += 2;
    } while (--n);
}

/* a diffuser (gain 0.6) over the block; longer than it (25 samples and up at 11 kHz) */
static void diffuse(uint32_t a, uint32_t n)
{
    int16_t *b = ap[a] + aw[a], *end = ap[a] + alen[a];
    int32_t *x = wk->rin, e = ae[a], dd = *b << 2, v, m;
    aw[a] += n;
    if (aw[a] >= alen[a]) aw[a] -= alen[a];
    v = *x + mulr(dd, Q30(19661));
    while (--n) {                                 /* this frame's output and the next one's input: a pair */
        int32_t d1;
        int16_t *b1 = b + 1 == end ? ap[a] : b + 1;
        int32_t t;
        d1 = *b1 << 2;
        *b = store4(v, &e);
        mulr2(v, Q30(19661), d1, Q30(19661), &t, &m);
        *x++ = dd - t;
        v = *x + m;
        dd = d1;
        b = b1;
    }
    *b = store4(v, &e);
    *x = dd - mulr(v, Q30(19661));
    ae[a] = e;
}

/* the lines' input: y - sum +- rin / 2 */
static void line_wr(uint32_t q, uint32_t n)
{
    int16_t *p = fdn[q] + fw[q], *end = fdn[q] + fcap[q];
    const int32_t *y = wk->y[q], *s = wk->sum, *x = wk->rin;
    int32_t e = fe[q];
    fw[q] += n;
    if (fw[q] >= fcap[q]) fw[q] -= fcap[q];
    if ((q & 3) == 0 || (q & 3) == 3)
        do {
            *p++ = store4(*y++ - *s++ + (-*x++ >> 1), &e);
            if (p == end) p = fdn[q];
        } while (--n);
    else
        do {
            *p++ = store4(*y++ - *s++ + (*x++ >> 1), &e);
            if (p == end) p = fdn[q];
        } while (--n);
    fe[q] = e;
}

/* ---- out: echo x dry + reverb x wet, then the width (M / S) */
static void mix_out(int32_t *out, uint32_t n)
{
    const struct wk *k = wk;
    uint32_t i;
    for (i = 0; i < n; i++) {
        int32_t a, b, l, r, m, sd, gd = gn.gd[i], gr = gn.gr[i];
        mulr2(k->el[i], gd, k->er[i], gd, &l, &r);
        mulr2(k->wl[i], gr, k->wr[i], gr, &a, &b);
        l += a;
        r += b;
        m = (l + r) >> 1;
        sd = mulr((l - r) >> 1, gn.gw[i]) << 1;
        *out++ = sat16(m + sd);
        *out++ = sat16(m - sd);
    }
}

/* n <= NB frames */
static void block(const int32_t *in, int32_t *out, uint32_t n)
{
    uint32_t a, q, i;
    glide(gn.ge, &s_echo, t_echo, n);
    glide(gn.gr, &s_rev, t_rev, n);
    glide(gn.gs, &s_shim, t_shim, n);
    glide(gn.gd, &s_dry, t_dry, n);
    glide(gn.gw, &s_width, t_width, n);
    io();
    echo(in, n);
    io();
    for (i = 0; i < n; i++) mulr2(wk->el[i], gn.ge[i], wk->er[i], gn.ge[i], &wk->el[i], &wk->er[i]);
    /* the lines first: what they give in this block was written before it */
    for (i = 0; i < n;) {                         /* the two modulated lines' offsets every 16 frames: 6 (1 + sin), Q8 */
        uint32_t m = 16 - (modk & 15);
        if (m == 16) {
            mod1 = 1536 + ((sin_q15(ph1 + ph1_inc) * 1536) >> 15);
            mod5 = 1536 + ((sin_q15(ph2 + ph2_inc) * 1536) >> 15);
        }
        if (m > n - i) m = n - i;
        line_rd_mod(1, i, m, mod1);
        io();
        line_rd_mod(5, i, m, mod5);
        io();
        ph1 += ph1_inc * m;
        ph2 += ph2_inc * m;
        modk += m;
        i += m;
    }
    for (q = 0; q < NFDN; q++) {
        if (q == 1 || q == 5) continue;
        line_rd(q, n);
        io();
    }
    mix_lines(n);
    io();
    wk->sh[0] = sh_fb;
    if (n > 1) {
        shimmer(0, n / 2);
        io();
        shimmer(n / 2, n - n / 2);
    } else
        shimmer(0, n);
    sh_fb = wk->sh[n];
    io();
    reverb_in(in, n);
    for (a = 0; a < 4; a++) {
        diffuse(a, n);
        io();
    }
    for (q = 0; q < NFDN; q++) {
        line_wr(q, n);
        if (q & 1) io();
    }
    mix_out(out, n);
    io();
}

static void process(const int32_t *in, int32_t *out, uint32_t n)
{
    uint32_t mm = cf_emac_frac();
    while (n) {
        uint32_t m = n > NB ? NB : n;
        block(in, out, m);
        in += 2 * m;
        out += 2 * m;
        n -= m;
    }
    cf_emac_restore(mm);
}
