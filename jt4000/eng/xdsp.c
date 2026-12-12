/* The SDK's sound building blocks in fixed point; see xdsp.h.  Each block
 * follows engines/sdk/src/dsp.c line by line. */
#include <string.h>
#include "xdsp.h"

uint32_t xd_seed XD_DATA = 0x1234ABCD;              /* SRAM0: noise draws it every sample */

/* ---- maths ---- */
uint32_t xd_exp2u(int32_t x16, int q)
{
    int32_t n = x16 >> 16, s;
    uint32_t m = dsp_exp2_frac((uint32_t)x16 & 0xffff);          /* 2^frac x 2^31 */
    s = 31 - q - n;
    if (s <= 0) return 0xffffffffu;
    if (s >= 32) return 0;
    return m >> s;
}

int32_t xd_exp2(int32_t x)
{
    uint32_t r;
    if (x > 7 * X1) x = 7 * X1;
    if (x < -30 * X1) return 0;
    r = xd_exp2u(x >> 8, 24);
    return r > 0x7fffffffu ? 0x7fffffff : (int32_t)r;
}

/* 2^32 x 440 / 32000 x 2^((note - 69) / 12) */
uint32_t xd_note_inc(int32_t note)
{
    int32_t e = ((note - 69 * X1) / 12) >> 8;                       /* octaves, Q16 */
    return xd_exp2u(e + 1691850, 0);                                 /* log2(59055800.3) = 25.8156 */
}

int32_t xd_note_hz(int32_t note)                                     /* Hz, Q16 */
{
    int32_t e = ((note - 69 * X1) / 12) >> 8;
    uint32_t r = xd_exp2u(e + (int32_t)(8.78135971 * 65536), 16);   /* log2(440) */
    return r > 0x7fffffffu ? 0x7fffffff : (int32_t)r;
}

uint32_t xd_hz_inc(int32_t hz16)                                     /* x 2^32 / 32000 / 2^16 = x 2.048 */
{
    return (uint32_t)hz16 * 2u + (uint32_t)m31(hz16, C31(0.048));
}

/* (hi:lo) / d, hi < d: two hardware 32 / 32 divides (Hacker's Delight
 * divlu, 16-bit digits) in place of dsplib's 32-step bit loop */
static uint32_t udiv64(uint32_t u1, uint32_t u0, uint32_t v)
{
    uint32_t vn1, vn0, q1, q0, un32, un21, un10, un1, un0, rhat;
    int s = 0;
    if (!(v >> 16)) { s += 16; v <<= 16; }
    if (!(v >> 24)) { s += 8; v <<= 8; }
    if (!(v >> 28)) { s += 4; v <<= 4; }
    if (!(v >> 30)) { s += 2; v <<= 2; }
    if (!(v >> 31)) { s += 1; v <<= 1; }
    vn1 = v >> 16;
    vn0 = v & 0xffff;
    un32 = s ? (u1 << s) | (u0 >> (32 - s)) : u1;
    un10 = u0 << s;
    un1 = un10 >> 16;
    un0 = un10 & 0xffff;
    q1 = un32 / vn1;
    rhat = un32 - q1 * vn1;
    while (q1 >= 65536 || q1 * vn0 > (rhat << 16) + un1) {
        q1--;
        rhat += vn1;
        if (rhat >= 65536) break;
    }
    un21 = (un32 << 16) + un1 - q1 * v;
    q0 = un21 / vn1;
    rhat = un21 - q0 * vn1;
    while (q0 >= 65536 || q0 * vn0 > (rhat << 16) + un0) {
        q0--;
        rhat += vn1;
        if (rhat >= 65536) break;
    }
    return (q1 << 16) + q0;
}

int32_t xd_div(int32_t a, int32_t b, int q)
{
    uint32_t ua = a < 0 ? 0u - (uint32_t)a : (uint32_t)a, ub = b < 0 ? 0u - (uint32_t)b : (uint32_t)b, r;
    if (!ub) return (a < 0) ? -0x7fffffff : 0x7fffffff;
    if (q && (ua >> (32 - q)) >= ub) r = 0x7fffffffu;               /* overflow: saturate */
    else r = udiv64(q ? ua >> (32 - q) : 0, ua << q, ub);
    if (r > 0x7fffffffu) r = 0x7fffffffu;
    return (a < 0) != (b < 0) ? -(int32_t)r : (int32_t)r;
}

/* 2^(-10 / (seconds x 32000)), Q31, as the SDK's jt_exp2 gives it: for
 * -1 < x < 0 its series at f = 1 + x, halved.  That series reaches 1.99983,
 * not 2, at f = 1: its long decays are shorter than written (twice as fast
 * at 2.5 s), and the examples were voiced with them, so the same here. */
uint32_t xd_fall(int32_t sec) { return xd_fall_n(m31(sec, C31(0.48828125))); }   /* samples, Q8 */

uint32_t xd_fall_n(int32_t smp8)                                     /* 2^(-10 / samples), samples Q8 */
{
    int32_t f, r;
    if (smp8 <= 10 * 256) return xd_exp2u(-xd_div(10, smp8 < 256 ? 256 : smp8, 24), 31);
    f = 0x7fffffff - (int32_t)dsp_udiv64(0x500, 0, (uint32_t)smp8);   /* 1 - 10 / samples, Q31 */
    r = C30(0.00133336);                                             /* Horner in Q30 */
    r = C30(0.00961813) + m31(f, r);
    r = C30(0.05550411) + m31(f, r);
    r = C30(0.24022651) + m31(f, r);
    r = C30(0.69314718) + m31(f, r);
    r = C30(1.0) + m31(f, r);                                        /* Q30 = the half, Q31 */
    return (uint32_t)r;
}

int32_t xd_glide(int32_t ms_q8)                                      /* 1 / (1 + ms 32000 / 3000) */
{
    int32_t den = 256 + ms_q8 * 32 / 3;                              /* Q8 */
    return xd_div(256, den, 31);
}

/* ---- oscillator ---- */
XD_INLINE int32_t blep(uint32_t t, uint32_t dt)                      /* the SDK's blep(), Q24 */
{
    uint32_t d = dt >> 15, u;
    if (!d) return 0;
    if (t < dt) {
        u = t / d;
        u = u > 32768 ? 0 : 32768 - u;
        return -(int32_t)(((u * u) >> 15) << 9);
    }
    if (0u - t < dt) {
        u = (0u - t) / d;
        u = u > 32768 ? 0 : 32768 - u;
        return (int32_t)(((u * u) >> 15) << 9);
    }
    return 0;
}

XD_CODE int32_t xd_osc_next(struct xd_osc *o)
{
    uint32_t p = o->ph, dt = o->inc;
    int32_t y;
    switch (o->wave) {
    case XW_SAW:
        y = ((int32_t)(p ^ 0x80000000u) >> 7) - blep(p, dt);
        break;
    case XW_SQUARE:
        y = (p < 0x80000000u ? X1 : -X1) + blep(p, dt) - blep(p + 0x80000000u, dt);
        break;
    case XW_TRIANGLE:
        y = p < 0x80000000u ? (int32_t)(p >> 6) - X1 : 3 * X1 - (int32_t)(p >> 6);
        break;
    case XW_SINE:
        y = xd_sin(p);
        break;
    default:
        y = xd_rand();
    }
    o->ph = p + dt;
    return y;
}

/* n samples of xd_osc_next into out (add: onto it), the wave chosen once and
 * the BLEP only next to an edge: the same numbers, a third of the time */
/* one loop per wave, and per add / write (no test of either each sample) */
#define OSC_LOOP(EXPR) do {                                                      \
        if (add) for (i = 0; i < n; i++) { int32_t y; EXPR; out[i] += y; p += dt; } \
        else for (i = 0; i < n; i++) { int32_t y; EXPR; out[i] = y; p += dt; }      \
    } while (0)
XD_CODE void xd_osc_block(struct xd_osc *o, int32_t *out, int n, int add)
{
    uint32_t p = o->ph, dt = o->inc;
    int i;
    switch (o->wave) {
    case XW_SAW:
        OSC_LOOP(y = (int32_t)(p ^ 0x80000000u) >> 7; if (p < dt || 0u - p < dt) y -= blep(p, dt));
        break;
    case XW_SQUARE:
        OSC_LOOP(uint32_t q = p + 0x80000000u; y = p < 0x80000000u ? X1 : -X1;
                 if (p < dt || 0u - p < dt) y += blep(p, dt);
                 if (q < dt || 0u - q < dt) y -= blep(q, dt));
        break;
    case XW_TRIANGLE:
        OSC_LOOP(y = p < 0x80000000u ? (int32_t)(p >> 6) - X1 : 3 * X1 - (int32_t)(p >> 6));
        break;
    case XW_SINE:
        OSC_LOOP(y = xd_sin(p));
        break;
    default:
        OSC_LOOP(y = xd_rand());
    }
    o->ph = p;
}

/* ---- envelope ---- */
void xd_env_set(struct xd_env *e, int32_t a_ms8, int32_t d_ms8, int32_t sustain, int32_t r_ms8)
{
    e->a = xd_glide(a_ms8);
    e->d = xd_glide(d_ms8);
    e->r = xd_glide(r_ms8);
    e->s = sustain * 64;
}

/* ---- LFO ---- */
int32_t xd_lfo_next(struct xd_lfo *l)
{
    uint32_t p = l->ph;
    int32_t y;
    switch (l->wave) {
    case XL_SINE:     y = xd_sin(p); break;
    case XL_TRIANGLE: y = p < 0x80000000u ? (int32_t)(p >> 6) - X1 : 3 * X1 - (int32_t)(p >> 6); break;
    case XL_SQUARE:   y = p < 0x80000000u ? X1 : -X1; break;
    default:          y = l->held;
    }
    l->ph = p + l->inc;
    if (l->ph < p) l->held = xd_rand();
    return y;
}

/* ---- digital filter ---- */
void xd_svf_set(struct xd_svf *f, int32_t hz16, int32_t reso)
{
    int32_t x = m31(hz16, C31(0.402123859659)), x2, g, den;          /* pi hz / 32000, Q28 */
    if (x > C28(1.2)) x = C28(1.2);
    if (x < C28(0.0005)) x = C28(0.0005);
    x2 = m28(x, x);
    g = C28(0.05396825);
    g = C28(0.13333333) + m28(x2, g);
    g = C28(0.33333333) + m28(x2, g);
    g = C28(1.0) + m28(x2, g);
    g = m28(x, g);                                                  /* tan(x), Q28 */
    reso = xclamp(reso, 0, X1);
    f->k = C28(2.0) - mx(reso, XF(1.96)) * 16;
    den = C28(1.0) + m28(g, g + f->k);
    f->a1 = xd_div(C28(1.0), den, 31);
    f->a2 = m31(g, f->a1) * 8;
    f->a3 = m31(g, f->a2) * 8;
}

/* ---- the analog filter (xdsp.h) ---- */
void xd_ana_init(struct xd_ana *a, uint32_t rate, int32_t smooth_q31)
{
    memset(a, 0, sizeof *a);
    a->cut = 1000;
    a->kx = xd_div(C28(3.14159265358979), (int32_t)(rate << 12), 27);   /* pi 2^43 / rate */
    a->smooth = smooth_q31;
}

void xd_ana_set(struct xd_ana *a)
{
    /* hz = 30 x 2^(cutoff x 0.0095), <= 14 kHz; g = tan(pi hz / rate) (the
     * SDK's series, no clamp); G = g / (1 + g), smoothed */
    int32_t hz16 = (int32_t)xd_exp2u((a->cut * 62259 + 50) / 100, 16), x, x2, g, G, G2, G3, G4, k, n, nk, g1;   /* 0.0095 x 65536 = 622.59 */
    hz16 = hz16 > (14000 << 16) / 30 ? 14000 << 16 : hz16 * 30;
    x = m31(hz16, a->kx);                                    /* pi hz / rate, Q28 */
    x2 = m28(x, x);
    g = C28(0.05397);
    g = C28(0.13333) + m28(x2, g);
    g = C28(0.33333) + m28(x2, g);
    g = C28(1.0) + m28(x2, g);
    g = m28(x, g);
    G = xd_div(g, C28(1.0) + g, 31);
    a->g_now += m31(G - a->g_now, a->smooth);
    G = a->G = a->g_now;
    G2 = m31(G, G);
    G3 = m31(G2, G);
    G4 = m31(G3, G);
    k = a->res * (int32_t)(4.0 * 268435456.0 / 1000);        /* 4 res, Q28 */
    n = xd_div(C28(1.0), C28(1.0) + m31(k, G4), 31);         /* 1 / (1 + k G^4), Q31 */
    a->a = m31(n, C28(1.0) + m31(k, C31(0.4)));             /* (1 + 0.4 k) n, Q28 */
    nk = -m31(n, k);                                         /* -k n, Q28 */
    g1 = 0x7fffffff - G;                                     /* 1 - G, Q31 */
    a->d[3] = m31(nk, g1);
    a->d[2] = m31(nk, m31(g1, G));
    a->d[1] = m31(nk, m31(g1, G2));
    a->d[0] = m31(nk, m31(g1, G3));
}

/* ---- tape ---- */
void xd_tape_init(struct xd_tape *t, int16_t *buf, uint32_t size)
{
    uint32_t i;
    t->buf = buf;
    t->mask = size - 1;
    t->w = 0;
    for (i = 0; i < size; i++) buf[i] = 0;
}

int32_t xd_tape_read(const struct xd_tape *t, int32_t delay)
{
    int32_t max = (int32_t)(t->mask - 1) << 16, a, b;
    uint32_t whole, frac, i;
    if (delay < 65536) delay = 65536;
    if (delay > max) delay = max;
    whole = (uint32_t)delay >> 16;
    frac = (uint32_t)delay & 0xffff;
    i = (t->w - whole) & t->mask;
    a = t->buf[i];
    b = t->buf[(i - 1) & t->mask];
    return a * 512 + (((b - a) * (int32_t)(frac >> 1)) >> 6);       /* / 32767 ~ x 2^9 */
}

/* ---- grains ---- */
int32_t xd_grains_next(struct xd_grains *c, const struct xd_tape *t)
{
    int32_t out = 0;
    int i;
    c->wait -= 65536;
    if (c->wait <= 0) {
        int32_t len = c->size < (32 << 16) ? 32 << 16 : c->size;
        int32_t drift = m31(65536 - c->pitch, len) * 32768;          /* (1 - pitch) len, Q16 */
        int32_t room = (int32_t)(t->mask - 4) * 65536 - xabs(drift);
        int32_t start = 2 * 65536 + (drift < 0 ? -drift : 0);
        int32_t jitter = mx(c->spread, X1 / 2 + xd_rand() / 2);
        if (jitter > room) jitter = room > 0 ? room : 0;
        c->wait = mx(len / (XD_GRAINS - 1), X1 + mx(xd_rand(), XF(0.4)));
        for (i = 0; i < XD_GRAINS; i++) {
            if (c->g[i].len > 0) continue;
            c->g[i].len = len;
            c->g[i].age = 0;
            c->g[i].delay = start + jitter;
            c->g[i].ph = 0;
            c->g[i].inc = (uint32_t)xd_div(65536, len, 31);         /* len >= 32 samples */
            break;
        }
    }
    for (i = 0; i < XD_GRAINS; i++) {
        int32_t s;
        if (c->g[i].len <= 0) continue;
        s = xd_sin(c->g[i].ph);                                      /* 0.5 age / len: half a cycle */
        c->g[i].ph += c->g[i].inc;
        out += mx(mx(s, s), xd_tape_read(t, c->g[i].delay));
        c->g[i].delay += 65536 - c->pitch;
        c->g[i].age += 65536;
        if (c->g[i].age >= c->g[i].len) c->g[i].len = 0;
    }
    return mx(out, XF(0.6));
}

/* ---- reverb ---- */
#define AP1 89
#define AP2 131
static const uint16_t LINE[4] = {443, 577, 691, 809};
static int16_t ap1[AP1], ap2[AP2], line0[443], line1[577], line2[691], line3[809];
static int16_t *const LINES[4] = {line0, line1, line2, line3};

XD_INLINE int32_t q24_of(int16_t v) { return v * 512; }              /* int16 / 32767 ~ x 2^9 */

static int32_t allpass(int16_t *buf, uint16_t *w, int len, int32_t x)
{
    int32_t z = q24_of(buf[*w]);
    int32_t v = x + mx(z, XF(0.6));
    buf[*w] = xd_i16(v);
    if (++*w >= len) *w = 0;
    return z - mx(v, XF(0.6));
}

int32_t xd_reverb_next(struct xd_reverb *r, int32_t x)
{
    int32_t o[4], sum = 0, wob, g, keep;
    int i;
    x = allpass(ap1, &r->w[4], AP1, mx(x, XF(0.3)));
    x = allpass(ap2, &r->w[5], AP2, x);
    r->lfo += PH(0.00004);
    wob = XF(4.0) + mx(XF(3.5), xd_sin(r->lfo));
    for (i = 0; i < 4; i++) {
        int len = LINE[i], w = r->w[i];
        if (i & 1) o[i] = q24_of(LINES[i][w]);
        else {
            int32_t d = i ? wob : XF(8.0) - wob;
            int whole = d >> 24, a, b;
            int32_t frac = d & (X1 - 1);
            a = w + whole;
            if (a >= len) a -= len;
            b = a + 1;
            if (b >= len) b -= len;
            o[i] = q24_of(LINES[i][a]) + m31((LINES[i][b] - LINES[i][a]) * 512, frac * 128);
        }
        sum += o[i];
    }
    sum /= 2;
    g = XF(0.6) + mx(XF(0.385), r->decay);
    keep = X1 - mx(XF(0.85), r->damp);
    for (i = 0; i < 4; i++) {
        r->lp[i] += mx(o[i] - sum - r->lp[i], keep);
        LINES[i][r->w[i]] = xd_i16(x + mx(r->lp[i], g));
        if (++r->w[i] >= LINE[i]) r->w[i] = 0;
    }
    return (o[0] - o[1] + o[2] - o[3]) / 2;
}

/* ---- gate ---- */
void xd_gate_set(struct xd_gate *g, int rate)
{
    int32_t hs8 = m31(g->hold, rate << 15) + 256;                    /* hold x rate + 1, samples Q8 */
    g->fall = (int32_t)xd_fall_n(m31(g->release, rate << 15) + 256);  /* 2^(-10 / (release x rate + 1)) */
    g->step = xd_div(256, hs8, 24);
}

int32_t xd_gate_next(struct xd_gate *g, int32_t key, int32_t x)
{
    int32_t a = xabs(key);
    g->follow += m31(a - g->follow, a > g->follow ? C31(0.5) : C31(0.002));
    if (g->threshold > 0 && g->follow > g->threshold) g->timer = X1;
    if (g->timer > 0) {
        int32_t u = X1 - g->timer, target;
        if (g->shape == XG_NONLIN) target = X1 - mx(XF(0.7), u);
        else if (g->shape == XG_REVERSE) target = XF(0.15) + mx(XF(0.85), mx(u, u));
        else target = X1;
        g->timer -= g->step;
        g->env += m31(target - g->env, C31(0.3));
    } else {
        g->env = m31(g->env, g->fall);
    }
    return mx(x, X1 - mx(g->depth, X1 - g->env));
}

/* sqrt in Q q (q even), in and out (x >= 0): normalised so the root keeps 15 bits */
int32_t xd_sqrt(int32_t x) { return xd_sqrtq(x, 24); }

int32_t xd_sqrtq(int32_t x, int q)
{
    uint32_t v, r = 0, b;
    int sh = 0;
    if (x <= 0) return 0;
    v = (uint32_t)x;
    while (v < 0x40000000u) { v <<= 2; sh++; }                      /* x 4^sh */
    for (b = 1u << 30; b; b >>= 2) {                                 /* r = isqrt(v): sqrt(x) 2^(12 + sh) */
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; }
        else r >>= 1;
    }
    q /= 2;                                                          /* r = sqrt(x) 2^sh: want sqrt(x) 2^(q / 2) */
    return sh >= q ? (int32_t)(r >> (sh - q)) : (int32_t)(r << (q - sh));
}
