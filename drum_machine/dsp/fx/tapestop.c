/*
 * DSP effect module "tapestop" (insert: the whole mix goes through it and
 * the dry output is muted while it is loaded).  Stop on: the "tape" slows
 * down to a halt over Brake ms (pitch and speed fall together), then
 * silence.  Stop off: it spins up again over Start ms (0 = at once) and
 * crossfades back to the live mix (20 ms).  Curve linear or smooth (the
 * speed eases in / out).  The longest Brake / Start is twice the buffer:
 * ~0.8 s at 44.1 kHz, 1.6 s at 22.05 kHz.
 */
#include "fxlib.h"

enum { P_STOP, P_BRAKE, P_START, P_CURVE, P_LEVEL, NP };
enum { S_RUN, S_BRAKE, S_STOPPED, S_START, S_XFADE };

static int init(const struct fx_host *h);
static void set_param(uint32_t id, int32_t v);
static void process(const int32_t *in, int32_t *out, uint32_t n);
extern char _image_end[], _bss_end[];
static const char onoff[] = "off|on";
static const char curves[] = "linear|smooth";

__attribute__((section(".fxhdr"), used))
const struct fx_module fx_module = {
    FX_MAGIC, FX_API, "tapestop", FX_ADDR(_image_end), FX_ADDR(_bss_end), NP, FXH_INSERT | FXH_BLOCK, 1,
    {
        { "Stop",   0, 1, 0, FXU_LIST, 0, onoff },
        { "Brake",  50, 2000, 600, FXU_MS, 0, 0 },
        { "Start",  0, 2000, 300, FXU_MS, 0, 0 },
        { "Curve",  0, 1, 1, FXU_LIST, 0, curves },
        { "Level",  0, 127, 127, FXU_NONE, 0, 0 },
    },
    init, set_param, process,
};

static int16_t *buf;                   /* L R pairs */
static uint32_t len, wp, dv, st, rp, xf, xfn;   /* rp = read point, Q16 frames */
static int32_t par[NP], sp, dsb, dss, gain;     /* speed Q16, steps */
static uint32_t xq, xr, xq1, xr1;      /* the crossfade's gain xf 2^15 / xfn, stepped: quotient, remainder, their steps */
static void (*io)(void);

static uint32_t steps(int32_t ms)
{
    uint32_t n = ms_samples((uint32_t)(ms < 1 ? 1 : ms), dv);
    if (n > 2 * (len - 16)) n = 2 * (len - 16);
    return n ? n : 1;
}

static int init(const struct fx_host *h)
{
    uint32_t i;
    dv = h->div;
    len = h->avail() / 4 - 4;
    buf = (int16_t *)h->alloc(len * 4);
    if (!buf) return -1;
    xfn = ms_samples(20, dv);
    xq1 = udiv(32768u, xfn);
    xr1 = 32768u - xq1 * xfn;
    io = h->io;
    for (i = 0; i < NP; i++) par[i] = fx_module.p[i].def;
    for (i = 0; i < NP; i++) set_param(i, par[i]);
    st = S_RUN;
    return 0;
}

static void set_param(uint32_t id, int32_t v)
{
    if (id >= NP) return;
    if (id == P_STOP && v != par[P_STOP]) {
        if (v) {                           /* brake from here */
            rp = wp << 16;
            sp = 65536;
            st = S_BRAKE;
        } else if (st != S_RUN) {
            if (par[P_START] <= 0) { st = S_XFADE; xf = xq = xr = 0; sp = 65536; rp = wp << 16; }
            else { rp = (wp >= 2 ? wp - 2 : wp + len - 2) << 16; sp = 0; st = S_START; }
        }
    }
    par[id] = v;
    dsb = (int32_t)udiv(65536u, steps(par[P_BRAKE]));
    dss = (int32_t)udiv(65536u, steps(par[P_START] < 1 ? 1 : par[P_START]));
    if (dsb < 1) dsb = 1;
    if (dss < 1) dss = 1;
    gain = par[P_LEVEL] * 258;
}

static inline void rd(uint32_t p16, int32_t *l, int32_t *r)
{
    uint32_t i = p16 >> 16, j = i + 1 >= len ? 0 : i + 1, fr = (p16 >> 8) & 255;
    *l = buf[2 * i] + (((buf[2 * j] - buf[2 * i]) * (int32_t)fr) >> 8);
    *r = buf[2 * i + 1] + (((buf[2 * j + 1] - buf[2 * i + 1]) * (int32_t)fr) >> 8);
}

/* a block (FXH_BLOCK): the tape's write and the gain while it plays straight, else a frame at a time; a look at the
 * link every 16 frames (~200 cycles each) */
static void process(const int32_t *in, int32_t *out, uint32_t n)
{
    uint32_t k = 0;
    while (st == S_RUN && n) {
        uint32_t m = n < 16 ? n : 16, w = wp;
        int16_t *b = buf;
        n -= m;
        do {
            int32_t l = in[0], r = in[1];
            b[2 * w] = (int16_t)sat16(l);
            b[2 * w + 1] = (int16_t)sat16(r);
            if (++w >= len) w = 0;
            out[0] = mq15(l, gain);
            out[1] = mq15(r, gain);
            in += 2;
            out += 2;
        } while (--m);
        wp = w;
        io();
    }
    while (n--) {
        int32_t l = in[0], r = in[1], tl, tr, v;
        buf[2 * wp] = (int16_t)sat16(l);
        buf[2 * wp + 1] = (int16_t)sat16(r);
        if (++wp >= len) wp = 0;
        switch (st) {
        case S_BRAKE:
        case S_START:
            v = par[P_CURVE] ? (int32_t)(((uint32_t)sp >> 1) * ((uint32_t)sp >> 1) >> 14) : sp;   /* smooth: s^2 */
            if (st == S_START && par[P_CURVE]) v = 65536 - (int32_t)((((uint32_t)(65536 - sp) >> 1) * ((uint32_t)(65536 - sp) >> 1)) >> 14);
            rd(rp, &tl, &tr);
            rp += (uint32_t)v;
            if ((rp >> 16) >= len) rp -= len << 16;
            l = tl; r = tr;
            if (st == S_BRAKE) {
                if (sp < 16384) { l = (l * sp) >> 14; r = (r * sp) >> 14; }   /* no thump at the end */
                sp -= dsb;
                if (sp <= 0) { sp = 0; st = S_STOPPED; }
            } else {
                sp += dss;
                if (sp >= 65536) { sp = 65536; st = S_XFADE; xf = xq = xr = 0; }
            }
            break;
        case S_STOPPED:
            l = r = 0;
            break;
        case S_XFADE: {                    /* back to the live mix */
            int32_t g = (int32_t)xq;            /* = xf 2^15 / xfn */
            xr += xr1;
            xq += xq1;
            if (xr >= xfn) { xr -= xfn; xq++; }
            rd(rp, &tl, &tr);
            rp += 65536;
            if ((rp >> 16) >= len) rp -= len << 16;
            l = (l * g + tl * (32768 - g)) >> 15;
            r = (r * g + tr * (32768 - g)) >> 15;
            if (++xf >= xfn) st = S_RUN;
            break;
        }
        default:
            break;
        }
        out[0] = mq15(l, gain);
        out[1] = mq15(r, gain);
        in += 2;
        out += 2;
        if ((++k & 15) == 0) io();
    }
}
