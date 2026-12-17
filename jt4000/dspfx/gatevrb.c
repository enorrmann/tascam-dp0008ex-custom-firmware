/*
 * DSP effect module "gatevrb": GATEHOUSE's gated reverb (the SDK's
 * jt_reverb, 4 lines + 2 all-passes, and jt_gate), as eng/xdsp.c runs it
 * at 16 kHz, here at any rate (the line lengths, LFO and filter scaled).
 *
 * The send link carries (FXH_SEND_A | FXH_SEND_B, eng/xhost.c "keyed"):
 *   L = the engine's reverb send (its drum mix x 0.25, x master / 2),
 *   R = the gate key: high (16384) through the block where a hit (or the
 *       follower over its threshold) opens the gate, else 0.
 * Output: the gated tail x Mix, both channels.
 */
#include "jtfx.h"

enum { P_DECAY, P_DAMP, P_MIX, P_HOLD, P_REL, P_DEPTH, P_SHAPE, NP };
enum { SH_FLAT, SH_NONLIN, SH_REVERSE };

static int init(const struct fx_host *h);
static void set_param(uint32_t id, int32_t v);
static void process(const int32_t *in, int32_t *out, uint32_t n);
extern char _image_end[], _bss_end[];
static const char shapes[] = "flat|nonlin|reverse";

__attribute__((section(".fxhdr"), used))
const struct fx_module fx_module = {
    FX_MAGIC, FX_API, "gatevrb", FX_ADDR(_image_end), FX_ADDR(_bss_end), NP, FXH_SEND_A | FXH_SEND_B | FXH_BLOCK, 1,
    {
        { "Decay", 0, 100, 60, FXU_PCT, 0, 0 },
        { "Damp", 0, 100, 40, FXU_PCT, 0, 0 },
        { "Mix", 0, 100, 60, FXU_PCT, 0, 0 },
        { "Hold", 1, 4000, 150, FXU_MS, 0, 0 },
        { "Release", 1, 500, 40, FXU_MS, 0, 0 },
        { "Depth", 0, 100, 100, FXU_PCT, 0, 0 },
        { "Shape", 0, 2, 0, FXU_LIST, 0, shapes },
    },
    init, set_param, process,
};

static const uint16_t LINE16[4] = { 443, 577, 691, 809 }, AP16[2] = { 89, 131 };
/* the damping low-pass cutoff (Hz) for Damp 0, 10 .. 100: keep = 1 - 0.85 damp
 * at 16 kHz (0: none) */
static const uint16_t DAMP_HZ[11] = { 22050, 6277, 4512, 3480, 2747, 2179, 1715, 1322, 982, 682, 414 };
static const int16_t ENV_C[4] = { 3977, 7472, 10543, 13240 };   /* the gate's 0.3 a 16 kHz sample */

static int16_t *ln[4], *ap[2];
static uint32_t len[4], alen[2], w[4], aw[2], dv;
static int32_t lp[4], par[NP];
static uint32_t lfo, lfo_inc;
static int32_t c8, a8;                     /* the wobble: centre, depth (samples Q8) */
static int32_t g, keep, mixq, depth, hold, step8, fallk, envc, shape;
static int32_t env, el, timer;             /* env Q24 */
static void (*io)(void);

static uint32_t scaled(uint32_t n16)       /* 16 kHz samples -> this rate */
{
    return FX_DIVD((n16 * 2822u) >> 10, dv);   /* x 44100 / 16000 / div */
}

static void update(void)
{
    int32_t k = (par[P_DAMP] * 6554) >> 16, hz, rel;
    int32_t dq = 9830 + mq15(22938, pctq(par[P_DECAY]));          /* 0.3 + 0.7 decay */
    g = 19661 + mq15(12616, dq);                                   /* 0.6 + 0.385 decay */
    if (k >= 10) hz = DAMP_HZ[10];
    else hz = DAMP_HZ[k] + (((DAMP_HZ[k + 1] - DAMP_HZ[k]) * (par[P_DAMP] - 10 * k) * 6554) >> 16);
    keep = lp1_coef((uint32_t)hz, dv);
    /* 1.8 mix at the output's scale, x 2.25: the engine's two soft clips
     * (its output and xhost's: x 1.5 each on small signals) the SDK's wet
     * went through and the DSP's return does not (measured: the same level) */
    mixq = par[P_MIX] * 365;
    depth = pctq(par[P_DEPTH]);
    if (depth > 32768) depth = 32768;
    hold = (int32_t)ms_samples((uint32_t)par[P_HOLD], dv) + 1;
    step8 = (int32_t)udiv(32768u << 8, (uint32_t)hold);
    rel = (int32_t)ms_samples((uint32_t)par[P_REL], dv) + 1;
    fallk = (int32_t)udiv(227130u, (uint32_t)rel);                 /* 1 - 2^(-10 / rel) ~ 6.93 / rel */
    if (fallk > 32767) fallk = 32767;
    shape = par[P_SHAPE];
}

static int init(const struct fx_host *h)
{
    uint32_t i;
    dv = h->div;
    io = h->io;
    for (i = 0; i < 4; i++) {
        len[i] = scaled(LINE16[i]);
        ln[i] = (int16_t *)h->alloc(len[i] * 2);
        if (!ln[i]) return -1;
    }
    for (i = 0; i < 2; i++) {
        alen[i] = scaled(AP16[i]);
        ap[i] = (int16_t *)h->alloc(alen[i] * 2);
        if (!ap[i]) return -1;
    }
    lfo_inc = 62334u * dv;                                         /* 0.64 Hz */
    c8 = (int32_t)scaled(4 * 256);
    a8 = (int32_t)scaled(896);                                     /* 3.5 */
    envc = BY_DIV(ENV_C, dv);
    for (i = 0; i < NP; i++) par[i] = fx_module.p[i].def;
    update();
    return 0;
}

static void set_param(uint32_t id, int32_t v)
{
    if (id >= NP) return;
    par[id] = v;
    update();
}

static inline int32_t allpass(int k, int32_t x)
{
    int32_t z = ap[k][aw[k]], v = x + mq15(z, 19661);
    ap[k][aw[k]] = (int16_t)sat16(v);
    if (++aw[k] >= alen[k]) aw[k] = 0;
    return z - mulqe(v, 19661);
}

/* a block (FXH_BLOCK): a frame at a time (~1000 cycles), a look at the link every 4; the products by gains under
 * 2^15 on the EMAC (mulqe), the others (the sine, gg, mixq: up to 2^15 and past) as before */
static void process(const int32_t *in, int32_t *out, uint32_t n)
{
    uint32_t m = cf_emac_frac(), k = 0;
    while (n--) {
        int32_t x = in[0] * 8, o[4], sum, wob, pre, gg, y;
        int i;
        if (in[1] > 4096) { timer = hold; el = 0; }               /* the key: (re)open */
        x = allpass(0, mulqe(x, 9830));                             /* x 0.3 */
        x = allpass(1, x);
        lfo += lfo_inc;
        wob = c8 + mulq(a8, sin15(lfo));
        for (i = 0; i < 4; i++) {
            if (i & 1) o[i] = ln[i][w[i]];
            else {
                int32_t d = i ? wob : 2 * c8 - wob, fr = d & 255;
                uint32_t a = w[i] + (uint32_t)(d >> 8), b;
                if (a >= len[i]) a -= len[i];
                b = a + 1;
                if (b >= len[i]) b -= len[i];
                o[i] = ln[i][a] + (((ln[i][b] - ln[i][a]) * fr) >> 8);
            }
        }
        sum = (o[0] + o[1] + o[2] + o[3]) >> 1;
        for (i = 0; i < 4; i++) {
            lp[i] += mulqe(o[i] - sum - lp[i], keep);
            ln[i][w[i]] = (int16_t)sat16(x + mulqe(lp[i], g));
            if (++w[i] >= len[i]) w[i] = 0;
        }
        pre = (o[0] - o[1] + o[2] - o[3]) >> 1;
        if (timer > 0) {                                           /* the gate (jt_gate) */
            int32_t u = el >= hold ? 32768 : (el * step8) >> 8, t;   /* (el past a Hold shortened while open: no overflow) */
            if (u > 32768) u = 32768;
            if (shape == SH_NONLIN) t = 32768 - mq15(22938, u);
            else if (shape == SH_REVERSE) t = 4915 + mq15(27853, mq15(u, u));
            else t = 32768;
            timer--;
            el++;
            env += mulqe((t << 9) - env, envc);
        } else env -= mulqe(env, fallk);
        gg = 32768 - mq15(depth, 32768 - (env >> 9));
        y = mulq(mulq(pre, gg), mixq);
        out[0] = out[1] = y;
        in += 2;
        out += 2;
        if ((++k & 3) == 0) io();
    }
    cf_emac_restore(m);
}
