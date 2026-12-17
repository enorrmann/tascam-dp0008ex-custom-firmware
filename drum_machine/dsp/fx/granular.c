/*
 * DSP effect module "granular": a cloud of grains cut from the last
 * ~0.7 s (44.1 kHz) / 1.5 s (22 kHz) of the send: random start within
 * Spread, length Size, Density grains a second (up to 8 at once), pitch
 * Pitch + random up to PRand (semitones, or only octaves / fifths: Quant),
 * a share of them backwards (Reverse), random pan (Width), parabolic
 * window.  Freeze: the buffer stops recording (the cloud keeps playing
 * what it has); Fback: the cloud goes back into the buffer.  Takes
 * "Rev send".
 */
#include "fxlib.h"

enum { P_SIZE, P_DENS, P_SPREAD, P_PITCH, P_PRAND, P_QUANT, P_REV, P_WIDTH, P_FREEZE, P_FB, P_LEVEL, NP };
#define NG 8

static int init(const struct fx_host *h);
static void set_param(uint32_t id, int32_t v);
static void process(const int32_t *in, int32_t *out, uint32_t n);
extern char _image_end[], _bss_end[];
static const char quants[] = "semis|oct+5th|octaves";
static const char onoff[] = "off|on";

__attribute__((section(".fxhdr"), used))
const struct fx_module fx_module = {
    FX_MAGIC, FX_API, "granular", FX_ADDR(_image_end), FX_ADDR(_bss_end), NP, FXH_SEND_A | FXH_BLOCK, 1,
    {
        { "Size",    10, 500, 90, FXU_MS, 0, 0 },
        { "Density", 1, 50, 14, FXU_NONE, 0, 0 },
        { "Spread",  0, 1000, 300, FXU_MS, 0, 0 },
        { "Pitch",   -12, 12, 0, FXU_ST, 0, 0 },
        { "PRand",   0, 12, 0, FXU_NONE, 0, 0 },
        { "Quant",   0, 2, 0, FXU_LIST, 0, quants },
        { "Reverse", 0, 100, 0, FXU_PCT, 0, 0 },
        { "Width",   0, 100, 80, FXU_PCT, 0, 0 },
        { "Freeze",  0, 1, 0, FXU_LIST, 0, onoff },
        { "Fback",   0, 80, 0, FXU_PCT, 0, 0 },
        { "Level",   0, 127, 100, FXU_NONE, 0, 0 },
    },
    init, set_param, process,
};

struct grain { uint32_t pos; int32_t step; uint32_t n, t, inv, ti; int32_t gl, gr; int on; };   /* ti = t inv */
static struct grain g[NG];
static int16_t *buf;
static uint32_t fs, mask, wp, dv, rng = 0x9e3779b9u, len_s, spread_s, interval, cnt;
static int32_t par[NP], fbq, gain, lastm;
static void (*io)(void);

static void update(void)
{
    uint32_t d = (uint32_t)(par[P_DENS] < 1 ? 1 : par[P_DENS]);
    len_s = ms_samples((uint32_t)par[P_SIZE], dv);
    if (len_s < 16) len_s = 16;
    spread_s = ms_samples((uint32_t)par[P_SPREAD], dv);
    interval = udiv(fs, d);                     /* samples between grains */
    if (interval < 1) interval = 1;
    fbq = (pctq(par[P_FB]) * 26214) >> 15;      /* at most 0.64 */
    gain = par[P_LEVEL] * 258;
}

static int init(const struct fx_host *h)
{
    uint32_t sz = 1, av = h->avail() / 2, i;
    dv = h->div;
    fs = h->fs;
    io = h->io;
    while (sz * 2 <= av && sz < 32768) sz *= 2;  /* power of two: 32768 = 0.74 s at 44.1 kHz */
    if (sz < 4096) return -1;
    buf = (int16_t *)h->alloc(sz * 2);
    if (!buf) return -1;
    mask = sz - 1;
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

static int32_t rpitch(void)
{
    int32_t r = par[P_PRAND], s = par[P_PITCH];
    if (r > 0) {
        int32_t q = par[P_QUANT];
        int32_t k = (int32_t)rnd_below(&rng, (uint32_t)(2 * r + 1)) - r;   /* -r..r */
        if (q == 1) { int32_t a = k < 0 ? -k : k; a = a >= 10 ? 12 : a >= 4 ? 7 : 0; k = k < 0 ? -a : a; }
        else if (q == 2) { k = k > 6 ? 12 : k < -6 ? -12 : 0; }
        s += k;
    }
    if (s > 24) s = 24;
    if (s < -24) s = -24;
    return s;
}

static void spawn(void)
{
    int i;
    for (i = 0; i < NG; i++) if (!g[i].on) break;
    if (i == NG) return;
    {
        struct grain *q = &g[i];
        int32_t st = (int32_t)semi_q16[rpitch() + 24];
        uint32_t back = 64 + (spread_s ? rnd_below(&rng, spread_s) : 0), need;
        int rev = (int32_t)rnd_below(&rng, 100) < par[P_REV];
        int32_t pan = (int32_t)(rnd32(&rng) & 0xffff) - 32768;             /* -1..1 */
        pan = (pan * pctq(par[P_WIDTH])) >> 15;
        q->n = len_s;
        q->t = 0;
        q->inv = udiv(1u << 24, q->n);
        q->ti = 0;
        if (!rev && st > 65536) {          /* faster than the writer: start further back */
            need = ((uint32_t)(st - 65536) >> 8) * (q->n >> 8) + 4;
            back += need;
        }
        if (rev) back += (uint32_t)(st >> 8) * (q->n >> 8);              /* reads backwards from there */
        if (back > mask - 8) back = mask - 8;
        q->pos = ((wp - back) & mask) << 16;
        q->step = rev ? -st : st;
        q->gl = ((32768 - pan) * 23170) >> 16;   /* centre = 0.35 each side */
        q->gr = ((32768 + pan) * 23170) >> 16;
        q->on = 1;
    }
}

/* a block (FXH_BLOCK): a frame at a time (the feedback writes the output back to the tape), a look at the link
 * every 8 frames (~500 cycles each with the 8 grains) */
static void process(const int32_t *in, int32_t *out, uint32_t n)
{
    uint32_t k = 0;
    while (n--) {
        int32_t x = (in[0] + in[1]) >> 1, ol = 0, orr = 0, i;
        if (!par[P_FREEZE]) {
            buf[wp] = (int16_t)sat16(x + mq15(lastm, fbq));
            wp = (wp + 1) & mask;
        }
        if (++cnt >= interval) {           /* next grain, +-25 % jitter */
            cnt = rnd_below(&rng, (interval >> 1) + 1);
            spawn();
        }
        for (i = 0; i < NG; i++) {
            struct grain *q = &g[i];
            uint32_t ip, fr, xq;
            int32_t a, b, y, w;
            if (!q->on) continue;
            ip = (q->pos >> 16) & mask;
            fr = (q->pos >> 8) & 255;
            a = buf[ip]; b = buf[(ip + 1) & mask];
            y = a + (((b - a) * (int32_t)fr) >> 8);
            xq = q->ti >> 8;               /* t / n, Q16 (t inv, stepped) */
            w = (int32_t)(((xq >> 1) * ((65536 - xq) >> 1)) >> 13);   /* 4x(1-x), Q15 */
            y = mq15(y, w);
            ol += mq15(y, q->gl);
            orr += mq15(y, q->gr);
            q->pos += (uint32_t)q->step;
            q->ti += q->inv;
            if (++q->t >= q->n) q->on = 0;
        }
        lastm = (ol + orr) >> 1;
        out[0] = mq15(sat16(ol), gain);
        out[1] = mq15(sat16(orr), gain);
        in += 2;
        out += 2;
        if ((++k & 7) == 0) io();
    }
}
