/* SPDX-License-Identifier: MIT
 * LOOPER's voice tuner (tune.h). */
#include <string.h>
#include "tune.h"
#include "lp.h"
#include "lpsec.h"
#include "cfint.h"
#include "rsdot.h"
#include "rstab.h"

#define RN    1024u                       /* the delay line, frames */
#define TAPS  8u
#define PH    128u
#define FADE  128                         /* frames of a jump */
#define D0    ((int32_t)TN_DELAY << 16)
#define HOP   256u
#define W5    128u                        /* the window at 5.5 kHz; twice that at 11 */
#define L0    4u                          /* lags at 5.5 kHz: 1378 Hz .. */
#define L1    84u                         /* .. 66 Hz */
#define N11   428u                        /* the window and the longest lag, at 11 kHz */
#define M11   512u
#define PAIRS 10u                         /* of lags, a piece */
#define GLIDE 4                           /* pieces: a hop */

static uint32_t ring[RN + TAPS] LP_S1;    /* L << 16 | R; the first TAPS again after the last */
static int16_t tab[PH * TAPS] LP_S1;      /* Q14 */
static int16_t x11[M11] LP_S1;
/* the window backwards (0: the newest).  A frame and the next one: two lags a dot product */
static uint32_t p11[N11] LP_S1H, p5[N11 / 2u] LP_S1H;
static int16_t c11[2u * W5] LP_S1H, c5[W5] LP_S1H, nd[L1 + 2u] LP_S1H;
static struct {
    tn_par_t par;
    uint16_t mask;                         /* the scale's semitones from C */
    /* the delay line */
    uint32_t w;
    int32_t d, d2, step, dstep, goal;      /* Q16: the delay; the one it goes to; speed - 1, its change a piece, its end */
    int32_t fade;                          /* frames left */
    uint8_t ramp;
    uint32_t per;                          /* the period, Q16 frames */
    /* the pitch */
    uint32_t xw, since;
    int32_t acc, prev;
    uint8_t acn, go, st, unv, held, leap, quiet;
    uint32_t e0, e;
    int32_t lag;                           /* Q8, at 11 kHz: the period followed (held) */
    int32_t cur, corr;                     /* the note it goes to (semitones, -1 none); the correction, cents Q8 */
    volatile int32_t v_cents, v_note;
    volatile uint8_t v_voiced;
} T LP_S1H;

static const uint16_t SCALE[TN_SCALES] = { 0xfff, 0xab5, 0x5ad, 0x9ad, 0x295, 0x4a9, 0x4e9 };   /* bit s: s semitones over the key */

void tn_set(const tn_par_t *p)
{
    uint32_t m = SCALE[p->scale < TN_SCALES ? p->scale : 0], k = p->key % 12u;
    T.par = *p;
    T.mask = (uint16_t)((m << k | m >> (12u - k)) & 0xfffu);
}

void tn_start(void)
{
    memset(ring, 0, sizeof ring);
    memset(x11, 0, sizeof x11);
    T.w = 0, T.d = T.d2 = D0, T.step = T.dstep = T.goal = 0, T.fade = 0, T.ramp = 0;
    T.per = 200u << 16;
    T.xw = T.since = 0, T.acc = T.prev = 0, T.acn = T.go = T.st = 0, T.unv = 2, T.held = T.leap = 0, T.quiet = 1;
    T.cur = -1, T.corr = 0;
    T.v_voiced = 0;
}

void tn_init(void)
{
    static const tn_par_t P = { 0, TN_CHROMATIC, 20, 100, 4400 };
    uint32_t f, j;
    memset(&T, 0, sizeof T);
    for (f = 0; f < PH; f++) {             /* the resamplers' kernel, four crossings a side under (1 - (x / 4)^2)^2 */
        int32_t c[TAPS], sum = 0, q = 0;
        for (j = 0; j < TAPS; j++) {
            int32_t u = ((int32_t)j - 3) * (int32_t)PH - (int32_t)f, k;
            if (u < 0) u = -u;
            k = 32768 - (u * u >> 3);
            c[j] = k <= 0 ? 0 : rs_kernel[u * (RS_NPC / (int32_t)PH)] * (k * (k >> 1) >> 14) >> 15;
            sum += c[j];
        }
        for (j = 0; j < TAPS; j++) q += tab[f * TAPS + j] = (int16_t)(c[j] * 16384 / sum);
        tab[f * TAPS + (f < PH / 2u ? 3u : 4u)] += (int16_t)(16384 - q);
    }
    tn_set(&P);
    tn_start();
}

/* ---------------------------------------------------------------- the pitch */
static LP_COOL uint32_t log2q(uint32_t v)  /* log2(v), Q16 */
{
    uint32_t e = 31, r, i;
    while (!(v & 0x80000000u)) v <<= 1, e--;
    for (r = e, i = 0; i < 16u; i++) {
        v = cf_umulh(v, v);                /* [1, 2) squared: Q30 now */
        r <<= 1;
        if (v & 0x80000000u) r |= 1u; else v <<= 1;
    }
    return r;
}
static LP_COOL int32_t pow2(int32_t c8)    /* 2^(cents / 1200) - 1, Q16; cents Q8, up to +-600 */
{
    int32_t x = cf_smulsh(c8, 1240435, 9), y;     /* ln 2 / 1200 / 256, Q30, by 2^9 */
    y = (1 << 28) + (x >> 4);                     /* 1 + x (1 + x/2 (1 + x/3 (1 + x/4))), Q28 */
    y = (1 << 28) + cf_smulsh(x / 3, y, 30);
    y = (1 << 28) + cf_smulsh(x >> 1, y, 30);
    return (cf_smulsh(x, y, 30) + (1 << 11)) >> 12;
}

static LP_HOT void take11(const int16_t *s, uint32_t n)   /* the pair at 11 kHz: two boxcars of four */
{
    int32_t a = T.acc;
    uint32_t c = T.acn;
    for (; n; n--, s += 2) {
        a += s[0] + s[1];
        if (++c < 4u) continue;
        x11[T.xw++ & (M11 - 1u)] = (int16_t)((a + T.prev) >> 4);
        T.prev = a;
        a = 0;
        c = 0;
    }
    T.acc = a;
    T.acn = (uint8_t)c;
}

static LP_HOT int frame11(void)            /* the window, 11 bits at its peak.  0: too quiet */
{
    uint32_t i, f = T.xw - 1u;
    int32_t pk = 0, up = 0, dn = 0, a, b;
    for (i = 0; i < N11; i++) {
        a = x11[(f - i) & (M11 - 1u)];
        if (a < 0) a = -a;
        if (a > pk) pk = a;
    }
    if (pk < 48) return 0;                 /* -57 dB */
    while (pk > 2047) pk >>= 1, dn++;
    while (pk < 1024) pk <<= 1, up++;
    a = (int32_t)x11[f & (M11 - 1u)] * (1 << up) >> dn;
    for (i = 0; i < N11; i++) {
        b = i + 1u < N11 ? (int32_t)x11[(f - i - 1u) & (M11 - 1u)] * (1 << up) >> dn : 0;
        p11[i] = cf_pack16(a, b);
        if (i < 2u * W5) c11[i] = (int16_t)a;
        a = b;
    }
    return 1;
}
static LP_HOT void frame5(void)
{
    uint32_t i, e = 0, g = 0;
    int32_t a = ((int32_t)p11[0] >> 16) + (int16_t)p11[0], b;
    a >>= 1;
    for (i = 0; i < N11 / 2u; i++) {
        b = 0;
        if (i + 1u < N11 / 2u) b = (((int32_t)p11[2u * i + 2u] >> 16) + (int16_t)p11[2u * i + 2u]) >> 1;
        p5[i] = cf_pack16(a, b);
        if (i < W5) c5[i] = (int16_t)a, e += (uint32_t)(a * a);
        if (i >= L0 && i < L0 + W5) g += (uint32_t)(a * a);
        a = b;
    }
    T.e0 = e;
    T.e = g;
}
/* 2 r / (e0 + e), Q15 */
INL int32_t norm(int32_t r, uint32_t e)
{
    int32_t d = (int32_t)(e >> 16), y;
    if (!d) return 0;
    y = r / d;
    return y > 32767 ? 32767 : y < -32767 ? -32767 : y;
}
static LP_HOT void lags(uint32_t l)        /* PAIRS pairs from lag l */
{
    uint32_t k, e = T.e;
    for (k = 0; k < PAIRS; k++, l += 2u) {
        int32_t a, b, q;
        rs_dot(p5 + l, c5, W5, &a, &b);
        nd[l] = (int16_t)norm(a, T.e0 + e);
        q = (int32_t)p5[l] >> 16, e -= (uint32_t)(q * q);
        q = (int32_t)p5[l + W5] >> 16, e += (uint32_t)(q * q);
        nd[l + 1u] = (int16_t)norm(b, T.e0 + e);
        q = (int32_t)p5[l + 1u] >> 16, e -= (uint32_t)(q * q);
        q = (int32_t)p5[l + W5 + 1u] >> 16, e += (uint32_t)(q * q);
    }
    T.e = e;
}
/* the parabola through three values round a peak: where, Q8, and how high */
INL int32_t peak(int32_t a, int32_t b, int32_t c, int32_t *h)
{
    int32_t q = a - 2 * b + c, p;
    if (q >= 0) { *h = b; return 0; }
    p = cf_clamp((a - c) * 128 / q, -128, 128);
    *h = b - ((a - c) * p >> 10);
    return p;
}
static LP_HOT int32_t coarse(void)        /* the period, Q8 at 11 kHz; 0: none */
{
    uint32_t i = L0, pass;
    int32_t h, best = 0;
    if (nd[L0 + 1u] <= nd[L0]) {           /* on the way down from lag 0: past it */
        while (i < L1 - 1u && nd[i] >= 0) i++;
        if (i == L1 - 1u) for (i = L0; i < L1 - 1u && nd[i + 1u] <= nd[i]; i++) ;
    }
    for (pass = 0; pass < 2u; pass++) {
        uint32_t k;
        for (k = i > L0 ? i : L0 + 1u; k < L1 - 1u; k++) {
            int32_t p;
            if (nd[k] <= 0 || nd[k] < nd[k - 1u] || nd[k] <= nd[k + 1u]) continue;
            p = peak(nd[k - 1u], nd[k], nd[k + 1u], &h);
            if (!pass) { if (h > best) best = h; continue; }
            if (h < best - (best >> 3)) continue;
            return h > 23000 ? ((int32_t)(k << 8) + p) * 2 : 0;
        }
    }
    return 0;
}
/* the peak at 11 kHz near lag l (Q8), over the newest w frames: where, Q8; its height */
static LP_HOT int32_t fine(int32_t l, uint32_t w, int32_t *h)
{
    int32_t v[6], m = (l + 128) >> 8, k, b;
    uint32_t e = 0, i;
    if (m < 8) m = 8;
    if (m > (int32_t)(N11 - 2u * W5) - 5) m = (int32_t)(N11 - 2u * W5) - 5;
    m -= 2;
    for (i = 0; i < w; i++) {
        int32_t a = c11[i], q = (int32_t)p11[(uint32_t)m + i] >> 16;
        e += (uint32_t)(a * a) + (uint32_t)(q * q);
    }
    for (k = 0; k < 6; k += 2) {
        int32_t x, y, q;
        uint32_t at = (uint32_t)(m + k);
        rs_dot(p11 + at, c11, w, &x, &y);
        v[k] = norm(x, e);
        q = (int32_t)p11[at] >> 16, e -= (uint32_t)(q * q);
        q = (int32_t)p11[at + w] >> 16, e += (uint32_t)(q * q);
        v[k + 1] = norm(y, e);
        q = (int32_t)p11[at + 1u] >> 16, e -= (uint32_t)(q * q);
        q = (int32_t)p11[at + w + 1u] >> 16, e += (uint32_t)(q * q);
    }
    for (b = 1, k = 2; k < 5; k++) if (v[k] > v[b]) b = k;
    return ((m + b) << 8) + peak(v[b - 1], v[b], v[b + 1], h);
}

INL void glide(int32_t to) { T.goal = to; T.dstep = (to - T.step) / GLIDE; T.ramp = GLIDE; }
static LP_COOL void unvoiced(void)
{
    if (T.unv < 255u) T.unv++;
    T.held = T.leap = 0;
    T.v_voiced = 0;
    T.cur = -1;
    T.corr = 0;
    glide(0);
}
/* the period: lag Q8 at 11 kHz is k of them */
static LP_COOL void voiced(int32_t lag, uint32_t k)
{
    /* cents: 6900 + 1200 log2(11025 k 256 / lag / ref) */
    int32_t c8 = 6900 * 256, note, best = -1, d, bd = 1 << 30, i, to, a;
    uint32_t p = (uint32_t)lag * 1024u / k;                /* Q16 frames of 44.1 kHz */
    c8 += (int32_t)(log2q(110250u * k) - log2q((uint32_t)lag) + (8u << 16) - log2q(T.par.ref10)) * 75 >> 4;
    T.v_cents = c8;
    T.per = p;
    note = (c8 + 50 * 256) / 25600;
    for (i = note - 4; i <= note + 4; i++) {
        if (i < 0 || !(T.mask >> (uint32_t)i % 12u & 1u)) continue;
        d = cf_abs(c8 - i * 25600);
        if (i == T.cur) d -= 15 * 256;                     /* (it holds on to its note) */
        if (d < bd) bd = d, best = i;
    }
    T.cur = best;
    to = cf_clamp((best * 25600 - c8) * T.par.amount / 100, -400 * 256, 400 * 256);
    a = T.par.speed ? 32768 * 6 / (6 + T.par.speed) : 32768;   /* (the hop, 5.8 ms) */
    T.corr += (to - T.corr) * (a >> 6) >> 9;
    glide(pow2(T.corr));
    T.unv = 0;
    T.v_note = best;
    T.v_voiced = 1;
}
/* The period followed: at 11 kHz round the last one, over the newest two periods, 12 ms at least; so the correction is
 * a few ms behind the voice (tune.h).  Then over two and more of them */
static LP_HOT void follow(void)
{
    int32_t h = 0, l = T.lag, m;
    uint32_t w, k, i;
    w = (((uint32_t)l >> 7) + 7u) & ~7u;
    w = w < W5 ? W5 : w > 2u * W5 ? 2u * W5 : w;
    for (i = 0; i < 3u; i++) {             /* (a slide: the peak further than two lags away) */
        m = l;
        l = fine(m, w, &h);
        if (cf_abs(l - m) < 384) break;
    }
    if (h < 19000 || i == 3u || l < 9 << 8 || l > 167 << 8) { unvoiced(); return; }
    T.lag = l;
    k = (100u << 8) / (uint32_t)l;
    if (k > 1u) {
        m = fine(l * (int32_t)k, w, &h);
        if (h > 21000 && cf_abs(m - l * (int32_t)k) < 384) { T.lag = m / (int32_t)k; voiced(m, k); return; }
    }
    voiced(l, 1);
}
/* the period looked for, all of them, a slice a piece: where there is none followed, and whether it is still that one */
static LP_HOT void search(void)
{
    int32_t l;
    if (T.st == 1u) frame5();
    else if (T.st < 6u) lags(L0 + (T.st - 2u) * 2u * PAIRS);
    else {
        T.st = 0;
        l = coarse();
        if (!l) return;
        if (T.held && (cf_abs(l - T.lag) < T.lag >> 3 || !T.leap)) { T.leap = cf_abs(l - T.lag) >= T.lag >> 3; return; }   /* (a leap: seen twice) */
        T.lag = l;
        T.held = 1;
        T.leap = 0;
        return;
    }
    T.st++;
}
static LP_HOT void pitch(void)             /* a piece's share */
{
    if (T.xw - T.since >= HOP / 4u) {
        T.since = T.xw;
        T.quiet = (uint8_t)!frame11();
        if (T.quiet) unvoiced(), T.st = 0;
        T.go = 1;
        return;
    }
    if (T.go) {
        T.go = 0;
        if (T.quiet) return;
        if (T.held) follow(); else unvoiced();
        if (!T.st) T.st = 1;               /* (from this window: p5 is its own) */
        else return;
    }
    if (T.st) search();
}

/* ---------------------------------------------------------------- the correction */
INL void tapped(uint32_t p, int32_t *l, int32_t *r)   /* the line at p, Q16 frames; Q14 */
{
    p += 256u;
    rs_dot(ring + (((p >> 16) - 3u) & (RN - 1u)), tab + ((p >> 9) & (PH - 1u)) * TAPS, TAPS, l, r);
}
static LP_COOL void jump(void)             /* a new delay, a crossfade away */
{
    int32_t np = (int32_t)T.per;
    while (np < 192 << 16) np += (int32_t)T.per;
    if (T.unv > 1u && !T.step) { if (T.d == D0) return; T.d2 = D0; }
    else if (T.d > D0 + np / 2) T.d2 = T.d - np;
    else if (T.d < D0 - np / 2) T.d2 = T.d + np;
    else return;
    if (T.d2 < 16 << 16 || T.d2 > (int32_t)(RN - 128u) << 16) T.d2 = D0;
    T.fade = FADE;
}
static LP_HOT void shift(int16_t *s, uint32_t n)
{
    uint32_t i, w = T.w, p;
    int32_t st;
    for (i = 0; i < n; i++) {
        uint32_t v = cf_pack16(s[2u * i], s[2u * i + 1u]), at = (w + i) & (RN - 1u);
        ring[at] = v;
        if (at < TAPS) ring[RN + at] = v;
    }
    T.w = w + n;
    if (T.ramp) T.step = --T.ramp ? T.step + T.dstep : T.goal;
    if (!T.fade) jump();
    st = T.step;
    if (!st && !T.fade && !(T.d & 0xffff)) {       /* as it came */
        for (i = 0, w -= (uint32_t)T.d >> 16; i < n; i++) {
            uint32_t v = ring[(w + i) & (RN - 1u)];
            s[2u * i] = (int16_t)(v >> 16);
            s[2u * i + 1u] = (int16_t)v;
        }
        return;
    }
    p = (w << 16) - (uint32_t)T.d;
    for (i = 0; i < n; i++, p += 65536u + (uint32_t)st) {
        int32_t l, r;
        tapped(p, &l, &r);
        if (T.fade) {
            int32_t l2, r2, g = (FADE - T.fade) * (32768 / FADE);
            tapped(p + (uint32_t)(T.d - T.d2), &l2, &r2);
            l = ((l >> 14) * (32768 - g) + (l2 >> 14) * g) >> 1;
            r = ((r >> 14) * (32768 - g) + (r2 >> 14) * g) >> 1;
            if (!--T.fade) p += (uint32_t)(T.d - T.d2), T.d = T.d2;
        }
        s[2u * i] = (int16_t)cf_sat16((l + 8192) >> 14);
        s[2u * i + 1u] = (int16_t)cf_sat16((r + 8192) >> 14);
    }
    T.d -= st * (int32_t)n;
    T.d2 -= st * (int32_t)n;
}

LP_HOT void tn_run(int16_t *lr, uint32_t n, int mode)
{
    take11(lr, n);
    pitch();
    if (mode == TN_CORRECT) shift(lr, n);
}

void tn_view(tn_view_t *v)
{
    v->voiced = T.v_voiced;
    v->cents = (T.v_cents + 128) >> 8;
    v->note = T.v_note;
}
