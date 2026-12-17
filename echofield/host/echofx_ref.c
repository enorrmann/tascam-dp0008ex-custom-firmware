/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Philip Bos (ECHOFIELD), DP-008EX port.
 *
 * THE MODEL of dspfx/echofx.c: the module as it was before the blocks (kernel 1.57), a frame at a time in plain C.
 * Only for the PC (blktest.c): the module must give these words.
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
 */
#include "fxlib.h"

enum { P_TIME, P_FB, P_ECHO, P_PING, P_REV, P_T60, P_DAMP, P_SHIM, P_DRY, P_WIDTH, NP };

static int init(const struct fx_host *h);
static void set_param(uint32_t id, int32_t v);
static void process(const int32_t *in, int32_t *out, uint32_t n);
extern char _image_end[], _bss_end[];
static const char onoff[] = "off|on";

#ifdef FX_HOST                            /* the PC tests (host/): no DSP addresses */
#define FX_ADDR(x) 0
#else
#define FX_ADDR(x) ((uint32_t)(x))
#endif

__attribute__((section(".fxhdr"), used))
const struct fx_module fx_module_ref = {
    FX_MAGIC, FX_API, "echofx", FX_ADDR(_image_end), FX_ADDR(_bss_end), NP, FXH_SEND_A, 2,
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
/* smoothed gains, Q15 targets / states (x 256) */
static int32_t t_echo, t_rev, t_shim, t_dry, t_width, s_echo, s_rev, s_shim, s_dry, s_width;

/* x * g >> 15 rounded, any x, |g| <= 32768 */
static inline int32_t mulq(int32_t x, int32_t g) { return (x >> 15) * g + ((((x & 0x7fff) * g) + 16384) >> 15); }
/* x >> s toward zero (a line's store in a feedback loop) */
static inline int32_t tz(int32_t x, int s) { return x >= 0 ? x >> s : -((-x) >> s); }
/* x / 4 into a line, its remainder carried to the next store (error
 * feedback): no bias, no loss at low levels, the tail decays as the FM-1's */
static inline int16_t store4(int32_t x, int32_t *e)
{
    int32_t v = x + *e, q = v >> 2;
    if (q > 32767) { *e = 0; return 32767; }
    if (q < -32768) { *e = 0; return -32768; }
    *e = v - (q << 2);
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

static void gains(void)
{
    uint32_t q, t = (uint32_t)par[P_T60];
    for (q = 0; q < NFDN; q++) {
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
    damp_a = lp1_coef((uint32_t)par[P_DAMP], dv);
    gains();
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
    for (i = 0; i < SHIM_LEN; i++) shim[i] = 0;
    ph1_inc = 30194u * dv;                /* 0.31 Hz: 2^32 x 0.31 / 44100 x div */
    ph2_inc = 45775u * dv;                /* 0.47 Hz */
    sh_leak = (int32_t)(187u * dv);       /* 20 Hz DC blocker, Q16: 2 pi 20 / fs */
    sh_lp_a = 13107;                      /* 0.4 */
    dlp_a = lp1_coef(5000, dv);
    tleak = dv >= 4 ? 9 : 10;             /* echo time smoothing ~0.001 a sample at 22 kHz */
    for (i = 0; i < NP; i++) par[i] = fx_module_ref.p[i].def;
    dts = par[P_TIME] << 16;
    update();
    s_echo = t_echo << 8; s_rev = t_rev << 8; s_shim = t_shim << 8; s_dry = t_dry << 8; s_width = t_width << 8;
    return 0;
}

static void set_param(uint32_t id, int32_t v)
{
    if (id >= NP) return;
    par[id] = v;
    update();
}

/* smoothed gain toward its target (~10 ms), state x 256 */
static inline int32_t glide(int32_t *s, int32_t t)
{
    *s += ((t << 8) - *s) >> 7;
    return *s >> 8;
}

static void process(const int32_t *in, int32_t *out, uint32_t n)
{
    uint32_t a, q;
    while (n--) {
        int32_t il = in[0] << 1, ir = in[1] << 1, el, er, fbl, fbr, rin, y[NFDN], sum = 0, wl, wr, ol, orr, m, sd;
        int32_t echo_g = glide(&s_echo, t_echo), rev_g = glide(&s_rev, t_rev), shim_g = glide(&s_shim, t_shim);
        int32_t dry_g = glide(&s_dry, t_dry), wid = glide(&s_width, t_width);
        /* ---- ECHO: smoothed time, filtered and saturated feedback, ping-pong */
        {
            int32_t ds8, q8, fr, l0, r0, l1, r1, wl0, wr0;
            const uint8_t *p0, *p1;
            uint8_t *pw;
            uint32_t i0, i1;
            dts += ((par[P_TIME] << 16) - dts) >> tleak;
            ds8 = (int32_t)(((uint32_t)(dts >> 10) * kms) >> 8);   /* Q8 samples */
            if (ds8 < 1 << 8) ds8 = 1 << 8;
            if (ds8 > (int32_t)(dlen - 4) << 8) ds8 = (int32_t)(dlen - 4) << 8;
            q8 = (int32_t)(dw << 8) - ds8;
            if (q8 < 0) q8 += (int32_t)dlen << 8;
            i0 = (uint32_t)q8 >> 8;
            fr = q8 & 255;
            i1 = i0 + 1 >= dlen ? 0 : i0 + 1;
            p0 = dly + 3 * i0;
            p1 = dly + 3 * i1;
            l0 = ((int32_t)(int8_t)p0[0] << 4) | (p0[1] >> 4);
            r0 = ((int32_t)((uint32_t)p0[1] << 28) >> 20) | p0[2];
            l1 = ((int32_t)(int8_t)p1[0] << 4) | (p1[1] >> 4);
            r1 = ((int32_t)((uint32_t)p1[1] << 28) >> 20) | p1[2];
            el = ((l0 << 8) + (l1 - l0) * fr) >> 3;               /* Q10 x 256 -> Q15 */
            er = ((r0 << 8) + (r1 - r0) * fr) >> 3;
            dlp[0] += mulq(el - dlp[0], dlp_a);
            dlp[1] += mulq(er - dlp[1], dlp_a);
            fbl = tanhq(mulq(dlp[0], fbq));
            fbr = tanhq(mulq(dlp[1], fbq));
            if (par[P_PING]) {
                wl0 = ((il + ir) >> 1) + fbr;
                wr0 = fbl;
            } else {
                wl0 = il + fbl;
                wr0 = ir + fbr;
            }
            wl0 = (wl0 + 16) >> 5;        /* Q15 -> Q10, rounded, +-2 */
            wr0 = (wr0 + 16) >> 5;
            if (wl0 > 2047) wl0 = 2047; else if (wl0 < -2047) wl0 = -2047;
            if (wr0 > 2047) wr0 = 2047; else if (wr0 < -2047) wr0 = -2047;
            pw = dly + 3 * dw;
            pw[0] = (uint8_t)(wl0 >> 4);
            pw[1] = (uint8_t)(((wl0 & 15) << 4) | ((wr0 >> 8) & 15));
            pw[2] = (uint8_t)wr0;
            if (++dw >= dlen) dw = 0;
            el = mulq(el, echo_g);
            er = mulq(er, echo_g);
        }
        /* ---- REVERB: four diffusers, the FDN with damping, the shimmer */
        rin = ((il + ir + el + er) >> 1) + mulq(mulq(sh_fb, shim_g), 5243);   /* + 0.16 shimmer */
        for (a = 0; a < 4; a++) {
            int16_t *b = ap[a];
            int32_t dd = b[aw[a]] << 2, v = rin + mulq(dd, 19661);           /* 0.6 */
            b[aw[a]] = store4(v, &ae[a]);
            rin = dd - mulq(v, 19661);
            if (++aw[a] >= alen[a]) aw[a] = 0;
        }
        ph1 += ph1_inc;
        ph2 += ph2_inc;
        if ((modk++ & 15u) == 0) {        /* the two modulated lines' offsets: 6 (1 + sin), Q8 */
            mod1 = 1536 + ((sin_q15(ph1) * 1536) >> 15);
            mod5 = 1536 + ((sin_q15(ph2) * 1536) >> 15);
        }
        for (q = 0; q < NFDN; q++) {
            const int16_t *line = fdn[q];
            uint32_t cap = fcap[q], r0, r1;
            int32_t v;
            if (q == 1 || q == 5) {
                int32_t rp = (int32_t)((fw[q] + cap - flen[q]) << 8) - (q == 1 ? mod1 : mod5), fr;
                if (rp < 0) rp += (int32_t)cap << 8;
                r0 = (uint32_t)rp >> 8;
                if (r0 >= cap) r0 -= cap;
                fr = rp & 255;
                r1 = r0 + 1 >= cap ? 0 : r0 + 1;
                v = (line[r0] + (((line[r1] - line[r0]) * fr) >> 8)) << 2;
            } else {
                r0 = fw[q] + cap - flen[q];
                if (r0 >= cap) r0 -= cap;
                v = line[r0] << 2;
            }
            flp[q] += mulq((v << 8) - flp[q], damp_a);
            y[q] = mulq(flp[q] >> 8, g[q]);
            sum += y[q];
        }
        sum = tz(sum, 2);
        for (q = 0; q < NFDN; q++) {
            int32_t inj = (q & 1) ? ((q & 2) ? -rin : rin) : ((q & 2) ? rin : -rin);
            int32_t v = y[q] - sum + (inj >> 1);
            fdn[q][fw[q]] = store4(v, &fe[q]);
            if (++fw[q] >= fcap[q]) fw[q] = 0;
        }
        wl = mulq(y[2] - y[0] + y[6] - y[4], 19661);
        wr = mulq(y[1] - y[3] + y[5] - y[7], 19661);
        if (shim_g > 32) {
            int32_t o = 0;
            uint32_t t;
            shim[shw] = (int16_t)sat16(tz(wl + wr, 4));   /* x 0.25, 1.0 = 8192 */
            shph = (shph + 64) & 0xffff;                  /* 1 / SHIM_W */
            for (t = 0; t < 2; t++) {
                uint32_t p = (shph + t * 32768u) & 0xffff, s0, s1;
                int32_t dd8 = (int32_t)(((65536u - p) * SHIM_W) >> 8) + 512, rp = (int32_t)(shw << 8) - dd8, fr, tri;
                if (rp < 0) rp += (int32_t)SHIM_LEN << 8;
                s0 = ((uint32_t)rp >> 8) & (SHIM_LEN - 1);
                s1 = (s0 + 1) & (SHIM_LEN - 1);
                fr = rp & 255;
                tri = (int32_t)(p << 1) - 65536;                  /* 1 - |2 ph - 1|, Q15 */
                tri = (65536 - (tri < 0 ? -tri : tri)) >> 1;
                o += mulq((shim[s0] + (((shim[s1] - shim[s0]) * fr) >> 8)) << 2, tri);
            }
            shw = (shw + 1) & (SHIM_LEN - 1);
            sh_lp += mulq(o - sh_lp, sh_lp_a);
            /* no DC round the loop (~20 Hz high-pass), its state Q23 */
            sh_dy += ((sh_lp - sh_dx) << 8) - ((sh_dy >> 16) * sh_leak + (((sh_dy & 0xffff) * sh_leak + 32768) >> 16));
            sh_dx = sh_lp;
            sh_fb = tanhq(mulq(sh_dy >> 8, 29491));        /* x 0.9 */
        } else
            sh_fb = 0;
        /* ---- out: echo x dry + reverb x wet, then the width */
        ol = mulq(el, dry_g) + mulq(wl, rev_g);
        orr = mulq(er, dry_g) + mulq(wr, rev_g);
        m = (ol + orr) >> 1;
        sd = mulq((ol - orr) >> 1, wid) << 1;
        out[0] = sat16(m + sd);
        out[1] = sat16(m - sd);
        in += 2;
        out += 2;
    }
}
