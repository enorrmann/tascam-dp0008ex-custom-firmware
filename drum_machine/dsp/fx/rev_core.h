/*
 * Reverb core (included by reverb.c and revdly.c): Schroeder / Moorer
 * reverb in the Freeverb layout (8 damped combs + 4 allpasses per channel,
 * the right channel's lines 23 samples longer), mono in, stereo out, plus
 * a pre-delay and a fixed input low-pass.  Integer: lines int16, Q15.
 * Line lengths scale with the processing rate (44100 / div).
 *
 * Types (the lines are allocated for the longest, "hall"; the others use
 * a part of each line, switched live):
 *   room      lines x0.55, feedback 0.70..0.92, normal damping
 *   hall      lines x1.00, feedback 0.80..0.98, normal damping
 *   plate     lines x0.42, feedback 0.75..0.97, bright, dense (allpass 0.7)
 *   ambience  lines x0.28, feedback 0.55..0.80, dark, short
 *   chamber   lines x0.75, feedback 0.72..0.95, dense (allpass 0.62)
 *   spring    lines x0.33, feedback 0.85..0.97, bright, allpass 0.8 (boingy)
 *   reverse   hall lines; the tail swells up over "Gate" ms (300 if off)
 *             after each hit and stops dead
 * Shimmer: the tail, an octave up (pitch shifter), fed back into the input:
 *   every pass one octave higher (0..100, at most 0.35 of the tail).
 * Gate: 0 off, else the 80s gated reverb: after each hit the tail sounds
 *   for Gate ms and is cut (10 ms release); silent between hits.
 * Mod: a slow chorus on the tail (L / R opposite), 0..100.
 * LPF: one pole (6 dB/oct, no resonance) on the input, 500 Hz .. 20 kHz
 * (20 kHz = off).  Feedback products are truncated towards zero, so the
 * tail decays to silence (no limit cycle).
 */
#include "fxlib.h"
#include "cfint.h"
#include "ps.h"
enum { RV_TYPE, RV_SIZE, RV_DAMP, RV_WIDTH, RV_PRE, RV_LEVEL, RV_LPF, RV_SHIM, RV_GATE, RV_MOD, RV_NP };
enum { RVT_ROOM, RVT_HALL, RVT_PLATE, RVT_AMB, RVT_CHAMBER, RVT_SPRING, RVT_REVERSE, RVT_N };
#define RV_PRE_MAX_MS 200
#define RV_TYPES "room|hall|plate|ambience|chamber|spring|reverse"
/* parameter descriptions, names given by the module */
#define RV_P_TYPE(n)  { n, 0, RVT_N - 1, RVT_HALL, FXU_LIST, 0, rv_types }
#define RV_P_SIZE(n)  { n, 0, 100, 70, FXU_PCT, 0, 0 }
#define RV_P_DAMP(n)  { n, 0, 100, 50, FXU_PCT, 0, 0 }
#define RV_P_WIDTH(n) { n, 0, 100, 100, FXU_PCT, 0, 0 }
#define RV_P_PRE(n)   { n, 0, RV_PRE_MAX_MS, 0, FXU_MS, 0, 0 }
#define RV_P_LEVEL(n) { n, 0, 127, 64, FXU_NONE, 0, 0 }
#define RV_P_LPF(n)   { n, 500, 20000, 20000, FXU_HZ, 0, 0 }
#define RV_P_SHIM(n)  { n, 0, 100, 0, FXU_PCT, 0, 0 }
#define RV_P_GATE(n)  { n, 0, 1000, 0, FXU_MS, 0, 0 }
#define RV_P_MOD(n)   { n, 0, 100, 0, FXU_PCT, 0, 0 }
#define RV_PARAMS(T, SZ, DA, WI, PR, LE, LP, SH, GA, MO) \
    RV_P_TYPE(T), RV_P_SIZE(SZ), RV_P_DAMP(DA), RV_P_WIDTH(WI), RV_P_PRE(PR), RV_P_LEVEL(LE), \
    RV_P_LPF(LP), RV_P_SHIM(SH), RV_P_GATE(GA), RV_P_MOD(MO)
static const char rv_types[] = RV_TYPES;

/* per type: line scale, feedback base / range, damping scale, allpass gain (Q15) */
static const struct { int16_t len, fb0, fbr, damp, ap; } rv_ty[RVT_N] = {
    { 18022, 22938, 7209, 13107, 16384 },   /* room */
    { 32767, 26214, 5898, 13107, 16384 },   /* hall */
    { 13763, 24576, 7209, 4915, 22938 },    /* plate */
    { 9175, 18022, 8192, 19661, 16384 },    /* ambience */
    { 24576, 23593, 7537, 11469, 20316 },   /* chamber */
    { 10813, 27853, 3932, 3277, 26214 },    /* spring */
    { 32767, 26214, 5898, 13107, 16384 },   /* reverse (hall) */
};

#define RV_NC 8
#define RV_NA 4
#define RV_SPREAD 23
static const uint16_t rv_comb_len[RV_NC] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
static const uint16_t rv_ap_len[RV_NA] = { 556, 441, 341, 225 };

struct rv_comb { int16_t *b; uint32_t len, max, pos; int32_t st; };
struct rv_ap   { int16_t *b; uint32_t len, max, pos; };

static struct rv_comb rv_cl[RV_NC], rv_cr[RV_NC];
static struct rv_ap rv_al[RV_NA], rv_ar[RV_NA];
static int16_t *rv_pre;
static uint32_t rv_pre_len, rv_pre_pos, rv_pre_d, rv_dv;
static int32_t rv_par[RV_NP];
static int32_t rv_fb, rv_d1, rv_d2, rv_w1, rv_w2, rv_gain, rv_apg, rv_lpa, rv_lps;
static struct ps rv_ps;                    /* shimmer */
static int32_t rv_shq, rv_shy, rv_shk, rv_shl, rv_shk2, rv_shh;   /* shimmer amount Q15, last tail (mono), high-pass */
static int32_t rv_genv, rv_gopen, rv_gt, rv_ghold, rv_gg, rv_ga, rv_grel, rv_gstep, rv_grev;   /* gate */
#define RV_MN 512                          /* mod: stereo chorus line, frames */
static int16_t *rv_mb;
static uint32_t rv_mw, rv_mph, rv_mphinc;
static int32_t rv_mq8, rv_mc8;
static int32_t *rv_x, *rv_s;               /* host->work: the mono send (the caller fills it), the comb sums / the input */
static uint32_t rv_nmax;                   /* the shortest comb: the most frames a block can take at once */
static void (*rv_io)(void);

FX_COLD static int rv_line(const struct fx_host *h, int16_t **b, uint32_t len)
{
    *b = (int16_t *)h->alloc((len ? len : 1) * 2);
    return *b != 0;
}

FX_COLD static uint32_t rv_scaled(uint32_t max, int32_t s)
{
    uint32_t l = (max * (uint32_t)s) >> 15;
    return l ? l : 1;
}

FX_COLD static void rv_update(void)
{
    int t = rv_par[RV_TYPE], i;
    int32_t q;
    if (t < 0 || t >= RVT_N) t = RVT_HALL;
    for (i = 0; i < RV_NC; i++) {
        rv_cl[i].len = rv_scaled(rv_cl[i].max, rv_ty[t].len);
        rv_cr[i].len = rv_scaled(rv_cr[i].max, rv_ty[t].len);
        if (rv_cl[i].pos >= rv_cl[i].len) rv_cl[i].pos = 0;
        if (rv_cr[i].pos >= rv_cr[i].len) rv_cr[i].pos = 0;
    }
    rv_nmax = FX_BLOCK;
    for (i = 0; i < RV_NC; i++) {
        if (rv_cl[i].len < rv_nmax) rv_nmax = rv_cl[i].len;
        if (rv_cr[i].len < rv_nmax) rv_nmax = rv_cr[i].len;
    }
    for (i = 0; i < RV_NA; i++) {
        rv_al[i].len = rv_scaled(rv_al[i].max, rv_ty[t].len);
        rv_ar[i].len = rv_scaled(rv_ar[i].max, rv_ty[t].len);
        if (rv_al[i].pos >= rv_al[i].len) rv_al[i].pos = 0;
        if (rv_ar[i].pos >= rv_ar[i].len) rv_ar[i].pos = 0;
    }
    q = pctq(rv_par[RV_SIZE]);
    rv_fb = rv_ty[t].fb0 + ((rv_ty[t].fbr * q) >> 15);
    q = pctq(rv_par[RV_DAMP]);
    rv_d1 = (q * rv_ty[t].damp) >> 15;
    rv_d2 = 32768 - rv_d1;
    q = pctq(rv_par[RV_WIDTH]);
    rv_w1 = (q >> 1) + 16384;
    rv_w2 = (32768 - q) >> 1;
    rv_pre_d = ms_samples((uint32_t)(rv_par[RV_PRE] < 0 ? 0 : rv_par[RV_PRE]), rv_dv);
    if (rv_pre_d >= rv_pre_len) rv_pre_d = rv_pre_len - 1;
    rv_gain = rv_par[RV_LEVEL] * 120;      /* 64 = 0.23 (combs are fed x1/16) */
    rv_apg = rv_ty[t].ap;
    rv_lpa = rv_par[RV_LPF] >= 20000 ? 32768 : lp1_coef((uint32_t)rv_par[RV_LPF], rv_dv);
    rv_shq = (pctq(rv_par[RV_SHIM]) * 11469) >> 15;      /* at most 0.35, */
    if (rv_shq > (32768 - rv_fb) * 5) rv_shq = (32768 - rv_fb) * 5;   /* less near Size 100: always decays */
    if (t == RVT_SPRING) rv_shq >>= 2;                    /* bright and dense: a quarter */
    rv_shk = lp1_coef(300, rv_dv);                       /* shimmer path: 300 Hz .. 5 kHz */
    rv_shk2 = lp1_coef(rv_dv >= 3 ? 2200 : 5000, rv_dv);   /* lower at 14.7 / 11 kHz */
    rv_grev = t == RVT_REVERSE;
    {
        int32_t g = rv_par[RV_GATE];
        if (rv_grev && g <= 0) g = 300;
        rv_ghold = g > 0 ? (int32_t)ms_samples((uint32_t)g, rv_dv) : 0;
        rv_gstep = rv_ghold ? (int32_t)udiv(32768u << 8, (uint32_t)rv_ghold) : 0;   /* swell, Q8 */
        rv_grel = (int32_t)udiv(32768u, ms_samples(10, rv_dv) + 1);                  /* 10 ms */
    }
    rv_mq8 = (int32_t)((ms_samples(3, rv_dv) * (uint32_t)pctq(rv_par[RV_MOD])) >> 7);
    rv_mc8 = (int32_t)(ms_samples(7, rv_dv) << 8);
}

/* allocate the lines; params from defs[] (the module's descriptions) */
FX_COLD static int rv_init(const struct fx_host *h, const struct fx_param *defs)
{
    uint32_t i;
    rv_dv = h->div;
    for (i = 0; i < RV_NC; i++) {
        rv_cl[i].max = FX_DIVD(rv_comb_len[i], rv_dv);
        rv_cr[i].max = FX_DIVD(rv_comb_len[i] + RV_SPREAD, rv_dv);
        if (!rv_line(h, &rv_cl[i].b, rv_cl[i].max) || !rv_line(h, &rv_cr[i].b, rv_cr[i].max)) return -1;
    }
    for (i = 0; i < RV_NA; i++) {
        rv_al[i].max = FX_DIVD(rv_ap_len[i], rv_dv);
        rv_ar[i].max = FX_DIVD(rv_ap_len[i] + RV_SPREAD, rv_dv);
        if (!rv_line(h, &rv_al[i].b, rv_al[i].max) || !rv_line(h, &rv_ar[i].b, rv_ar[i].max)) return -1;
    }
    rv_pre_len = ms_samples(RV_PRE_MAX_MS, rv_dv) + 1;
    if (!rv_line(h, &rv_pre, rv_pre_len)) return -1;
    if (!rv_line(h, &rv_ps.b, PS_N)) return -1;
    ps_set(&rv_ps, 12);
    if (!rv_line(h, &rv_mb, RV_MN * 2)) return -1;
    rv_mphinc = 31166u * rv_dv;            /* ~0.32 Hz */
    rv_x = h->work;                        /* (FX_WORK: x FX_BLOCK, s 2 FX_BLOCK words; the module may use the rest) */
    rv_s = h->work + FX_BLOCK;
    rv_io = h->io;
    for (i = 0; i < RV_NP; i++) rv_par[i] = defs[i].def;
    rv_update();
    return 0;
}

FX_COLD static void rv_set(uint32_t id, int32_t v)
{
    if (id >= RV_NP) return;
    rv_par[id] = v;
    rv_update();
}

/* >> 15 rounded towards zero: the feedback loses energy at every step (+ 2^15 - 1 when negative, no branch) */
static inline int32_t tz15(int32_t p)
{
    return (p + ((p >> 31) & 0x7fff)) >> 15;
}


/* ---- by blocks (kernel 1.58, PORTING.md rule 27): stage by stage over the block, each line's state in registers.
 * The combs' outputs are their lines' oldest samples, so a block reads them all before it writes any (the block cut
 * to the shortest comb, rv_nmax): their sum and the allpasses give the block's tail first, then the input (the
 * shimmer takes the tail of the frame before), then the combs' writes.  The same words as the frame by frame core
 * (dsp/fx/host/ref/rev_core.h rv_run, dsp/fx/host/blktest.c). */

/* the combs' outputs, into s[2 k] (first) or added (the line's oldest samples: no write in between, the block <= the
 * line); by runs up to the line's end, no wrap test a sample */
static inline void rv_comb_sum(const struct rv_comb *c, int32_t *s, uint32_t n, int first)
{
    const int16_t *b = c->b;
    uint32_t p = c->pos, len = c->len;
    while (n) {
        uint32_t m = len - p;
        const int16_t *q = b + p;
        if (m > n) m = n;
        n -= m;
        p += m;
        if (p >= len) p = 0;
        if (first) do { *s = *q++; s += 2; } while (--m);
        else do { *s += *q++; s += 2; } while (--m);
    }
}

/* a comb over the block: the damping and the line's write (x: the line's input, a frame each) */
static void rv_comb_run(struct rv_comb *c, const int32_t *x, uint32_t n)
{
    int16_t *b = c->b;
    uint32_t p = c->pos, len = c->len;
    int32_t st = c->st, d1 = rv_d1, fb = rv_fb;
    while (n) {
        uint32_t m = len - p;
        int16_t *q = b + p;
        if (m > n) m = n;
        n -= m;
        p += m;
        if (p >= len) p = 0;
        do {                           /* y d2 + st d1 = y 2^15 + (st - y) d1 (d1 + d2 = 2^15): one product less */
            int32_t y = *q;
            st = tz15((int32_t)(((uint32_t)y << 15) + (uint32_t)((st - y) * d1)));
            *q++ = (int16_t)sat16(*x++ + tz15(st * fb));
        } while (--m);
    }
    c->pos = p;
    c->st = st;
}

/* an allpass over the block, o[2 k] in place (one channel) */
static void rv_ap_run(struct rv_ap *a, int32_t *o, uint32_t n)
{
    int16_t *b = a->b;
    uint32_t p = a->pos, len = a->len;
    int32_t g = rv_apg;
    while (n) {
        uint32_t m = len - p;
        int16_t *q = b + p;
        if (m > n) m = n;
        n -= m;
        p += m;
        if (p >= len) p = 0;
        do {
            int32_t x = *o, bo = *q;
            *q++ = (int16_t)sat16(x + tz15(bo * g));
            *o = sat16(bo - x);
            o += 2;
        } while (--m);
    }
    a->pos = p;
}

/* the block's input: the shimmer (the tail of the frame before), the pre-delay, the low-pass, / 16; into s[k] */
static void rv_input(const int32_t *x, const int32_t *tail, int32_t *s, uint32_t n)
{
    uint32_t k, pp = rv_pre_pos, pl = rv_pre_len, pd = rv_pre_d;
    int32_t shy = rv_shy, shq = rv_shq, lpa = rv_lpa, lps = rv_lps;
    int16_t *pre = rv_pre;
    for (k = 0; k < n; k++) {
        int32_t v = x[k];
        uint32_t rp = pp >= pd ? pp - pd : pp + pl - pd;
        if (shq) {                         /* shimmer: the tail an octave up, no lows (no DC lock-up) */
            int32_t y = ps_run(&rv_ps, shy);
            rv_shl += ((y - rv_shl) * rv_shk) >> 15;           /* 300 Hz high-pass */
            rv_shh += ((y - rv_shl - rv_shh) * rv_shk2) >> 15;  /* 5 kHz low-pass: the octaves die out */
            v += mq15(rv_shh, shq);
        }
        shy = (tail[2 * k] + tail[2 * k + 1]) >> 1;
        pre[pp] = (int16_t)sat16(v);
        v = pre[rp];
        if (++pp >= pl) pp = 0;
        if (lpa < 32768) {
            lps += ((v - lps) * lpa) >> 15;
            v = lps;
        }
        s[k] = v >> 4;
    }
    rv_shy = shy;
    rv_pre_pos = pp;
    rv_lps = lps;
}

/* the tail's chorus, width and level, the gate (its key from the send x) */
static void rv_output(const int32_t *x, int32_t *o, uint32_t n)
{
    uint32_t k;
    for (k = 0; k < n; k++, o += 2) {
        int32_t ol = o[0], orr = o[1];
        {   /* gate: a hit opens it (envelope of the send, with hysteresis) */
            int32_t ax = x[k] < 0 ? -x[k] : x[k];
            if (ax > rv_genv) rv_genv = ax;
            else rv_genv -= rv_genv >> 9;
            if (rv_ghold) {
                if (!rv_gopen && rv_genv > 2000) { rv_gopen = 1; rv_gt = rv_ghold; if (rv_grev) rv_gg = rv_ga = 0; }
                else if (rv_gopen && rv_genv < 600 && rv_gt <= 0) rv_gopen = 0;
            }
        }
        if (rv_mq8) {                      /* mod: a slow chorus on the tail */
            int32_t t = (int32_t)(rv_mph >> 16) - 32768, mm, a, b;
            uint32_t pl, pr, ip, fr;
            rv_mph += rv_mphinc;
            t = (t < 0 ? -t : t) * 2 - 32768;
            mm = (t * rv_mq8) >> 15;
            rv_mb[2 * rv_mw] = (int16_t)ol;
            rv_mb[2 * rv_mw + 1] = (int16_t)orr;
            pl = (uint32_t)(rv_mc8 + mm);
            pr = (uint32_t)(rv_mc8 - mm);
            ip = pl >> 8; fr = pl & 255;
            a = rv_mb[2 * ((rv_mw - ip) & (RV_MN - 1))]; b = rv_mb[2 * ((rv_mw - ip - 1) & (RV_MN - 1))];
            ol = (ol + a + (((b - a) * (int32_t)fr) >> 8)) >> 1;
            ip = pr >> 8; fr = pr & 255;
            a = rv_mb[2 * ((rv_mw - ip) & (RV_MN - 1)) + 1]; b = rv_mb[2 * ((rv_mw - ip - 1) & (RV_MN - 1)) + 1];
            orr = (orr + a + (((b - a) * (int32_t)fr) >> 8)) >> 1;
            rv_mw = (rv_mw + 1) & (RV_MN - 1);
        }
        {
            int32_t l2 = mq15(mq15(ol, rv_w1) + mq15(orr, rv_w2), rv_gain);
            orr = mq15(mq15(orr, rv_w1) + mq15(ol, rv_w2), rv_gain);
            ol = l2;
        }
        if (rv_ghold) {                    /* gated / reverse envelope */
            if (rv_gt > 0) {
                rv_gt--;
                if (rv_grev) { rv_ga += rv_gstep; rv_gg = rv_ga >> 8; if (rv_gg > 32768) rv_gg = 32768; }
                else rv_gg = 32768;
                if (!rv_gt && rv_grev) rv_gg = 0;      /* reverse: stops dead */
            } else if (rv_gg > 0) {
                rv_gg -= rv_grel;
                if (rv_gg < 0) rv_gg = 0;
            }
            ol = mq15(ol, rv_gg);
            orr = mq15(orr, rv_gg);
        }
        o[0] = ol;
        o[1] = orr;
    }
}

static void rv_part(const int32_t *x, int32_t *o, uint32_t n)
{
    int32_t *s = rv_s;
    uint32_t i, k;
    /* a look at the link about every 2500 cycles: in a part of up to 24 frames after 4 comb sums, 2 allpasses, 2 comb
     * runs; in a longer one (44.1 kHz) twice as often */
    uint32_t big = n > 24;
    for (i = 0; i < RV_NC; i++) {          /* the tail: the combs' oldest samples, summed */
        rv_comb_sum(&rv_cl[i], s, n, i == 0);
        rv_comb_sum(&rv_cr[i], s + 1, n, i == 0);
        if (big || (i & 1)) rv_io();
    }
    for (k = 0; k < 2 * n; k++) o[k] = sat16(s[k]);
    for (i = 0; i < RV_NA; i++) {          /* through the allpasses */
        rv_ap_run(&rv_al[i], o, n);
        if (big) rv_io();
        rv_ap_run(&rv_ar[i], o + 1, n);
        rv_io();
    }
    rv_input(x, o, s, n);                  /* the input (the shimmer from the tail) */
    rv_io();
    for (i = 0; i < RV_NC; i++) {          /* the combs' writes */
        rv_comb_run(&rv_cl[i], s, n);
        if (big) rv_io();
        rv_comb_run(&rv_cr[i], s, n);
        rv_io();
    }
    rv_output(x, o, n);
    rv_io();
}

/* a block: rv_x[k] the mono send (16-bit range, the caller's), o[2 k], o[2 k + 1] the stereo out; n <= FX_BLOCK */
static void rv_block(int32_t *o, uint32_t n)
{
    uint32_t k = 0;
    while (k < n) {
        uint32_t m = n - k < rv_nmax ? n - k : rv_nmax;
        rv_part(rv_x + k, o + 2 * k, m);
        k += m;
    }
}
