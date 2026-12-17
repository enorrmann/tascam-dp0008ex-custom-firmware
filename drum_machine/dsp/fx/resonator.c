/*
 * DSP effect module "resonator": the send excites up to four tuned combs
 * (feedback delay lines with a low-pass in the loop), one per note of a
 * chord on Root / Octave: drums and noise ring in the song's key.
 *   Chord   unison, octave, fifth, major, minor, sus4, maj7, min7, dom7
 *   Decay   how long the notes ring (feedback 0.85 .. 0.999)
 *   Damp    darker ringing (loop low-pass)
 *   Spread  notes panned L / R alternately
 * Periods from a table at 44.1 kHz (Q8), divided by the rate divider;
 * the fractional part read with linear interpolation.  Takes "Rev send".
 */
#include "fxlib.h"

enum { P_ROOT, P_OCT, P_CHORD, P_DECAY, P_DAMP, P_SPREAD, P_LEVEL, NP };
#define NV 4
#define CL 1400                        /* comb line, samples (C1 at 44.1 kHz = 1349) */

static int init(const struct fx_host *h);
static void set_param(uint32_t id, int32_t v);
static void process(const int32_t *in, int32_t *out, uint32_t n);
extern char _image_end[], _bss_end[];
static const char roots[] = "C|C#|D|D#|E|F|F#|G|G#|A|A#|B";
static const char chords[] = "unison|octave|fifth|major|minor|sus4|maj7|min7|dom7";

__attribute__((section(".fxhdr"), used))
const struct fx_module fx_module = {
    FX_MAGIC, FX_API, "resonator", FX_ADDR(_image_end), FX_ADDR(_bss_end), NP, FXH_SEND_A | FXH_BLOCK, 1,
    {
        { "Root",   0, 11, 9, FXU_LIST, 0, roots },
        { "Octave", 1, 6, 3, FXU_NONE, 0, 0 },
        { "Chord",  0, 8, 4, FXU_LIST, 0, chords },
        { "Decay",  0, 100, 70, FXU_PCT, 0, 0 },
        { "Damp",   0, 100, 40, FXU_PCT, 0, 0 },
        { "Spread", 0, 100, 70, FXU_PCT, 0, 0 },
        { "Level",  0, 127, 80, FXU_NONE, 0, 0 },
    },
    init, set_param, process,
};

/* MIDI 24..108: period at 44.1 kHz, Q8 */
static const uint32_t per44[85] = {
    345214, 325839, 307551, 290289, 273997, 258618, 244103, 230403, 217471, 205265, 193745, 182871,
    172607, 162919, 153775, 145145, 136998, 129309, 122052, 115201, 108736, 102633, 96872, 91435,
    86303, 81460, 76888, 72572, 68499, 64655, 61026, 57601, 54368, 51316, 48436, 45718, 43152,
    40730, 38444, 36286, 34250, 32327, 30513, 28800, 27184, 25658, 24218, 22859, 21576, 20365,
    19222, 18143, 17125, 16164, 15256, 14400, 13592, 12829, 12109, 11429, 10788, 10182, 9611, 9072,
    8562, 8082, 7628, 7200, 6796, 6415, 6055, 5715, 5394, 5091, 4805, 4536, 4281, 4041, 3814, 3600,
    3398, 3207, 3027, 2857, 2697,
};
static const int8_t chord_iv[9][NV] = {
    { 0, -1, -1, -1 }, { 0, 12, -1, -1 }, { 0, 7, 12, -1 }, { 0, 4, 7, 12 }, { 0, 3, 7, 12 },
    { 0, 5, 7, 12 }, { 0, 4, 7, 11 }, { 0, 3, 7, 10 }, { 0, 4, 7, 10 },
};

struct comb { int16_t *b; uint32_t w, p8; int32_t lp, gl, gr; int on; };
static struct comb cv[NV];
static int32_t par[NP], fb, k, gain, dcl, dcr, dck;
static uint32_t dv;
static int32_t *work;                  /* host->work: the block's mono input */
static void (*io)(void);

static void update(void)
{
    int i, c = par[P_CHORD] < 0 || par[P_CHORD] > 8 ? 0 : par[P_CHORD];
    int32_t sp = pctq(par[P_SPREAD]);
    for (i = 0; i < NV; i++) {
        int iv = chord_iv[c][i], note;
        uint32_t p;
        cv[i].on = iv >= 0;
        if (!cv[i].on) continue;
        note = 12 * (par[P_OCT] + 1) + par[P_ROOT] + iv;        /* MIDI, C1 = 24 */
        if (note < 24) note = 24;
        while (note > 108) note -= 12;
        p = per44[note - 24];
        if (dv > 1) p = udiv(p, dv);
        if ((p >> 8) > CL - 4) p = (CL - 4) << 8;
        if (p < (3u << 8)) p = 3u << 8;
        cv[i].p8 = p;
        {   /* alternate sides, Spread = how far */
            int32_t side = (i & 1) ? sp : -sp, l = 32768 - (side > 0 ? side : 0) / 2, r = 32768 + (side < 0 ? side : 0) / 2;
            cv[i].gl = l; cv[i].gr = r;
        }
    }
    fb = 27853 + ((4883 * pctq(par[P_DECAY])) >> 15);           /* 0.85 .. 0.999 */
    k = 32768 - ((pctq(par[P_DAMP]) * 29491) >> 15);
    gain = par[P_LEVEL] * 258;
}

static int init(const struct fx_host *h)
{
    int i;
    dv = h->div;
    work = h->work;
    io = h->io;
    dck = lp1_coef(30, dv);
    for (i = 0; i < NV; i++) {
        cv[i].b = (int16_t *)h->alloc(CL * 2);
        if (!cv[i].b) return -1;
    }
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

/* a comb over the block, its state in locals (the combs do not feed each other: the same words as a frame at a
 * time); x[k] the input, o[2 k], o[2 k + 1] summed into */
__attribute__((noinline)) static void comb_run(struct comb *c, const int32_t *x, int32_t *o, uint32_t n)
{
    int16_t *b = c->b, *e = b + CL, *w = b + c->w, *r0;
    const int32_t *xe = x + n;
    uint32_t ip = c->p8 >> 8;
    int32_t fr = (int32_t)(c->p8 & 255), lp = c->lp, kk = k, ff = fb, gl = c->gl, gr = c->gr;
    r0 = c->w >= ip ? w - ip : w + CL - ip;
    do {
        int32_t y = *r0, d, f;
        d = ((r0 == b ? e[-1] : r0[-1]) - y) * fr;
        y += (d + ((d >> 31) & 255)) >> 8;                   /* to zero */
        lp += ((y - lp) * kk + 16384) >> 15;                 /* to nearest: follows y down to 0 */
        f = lp * ff;                                         /* feedback rounded towards zero: rings out to silence */
        f = ((f + ((f >> 31) & 32767)) >> 15) + *x++;
        if ((uint32_t)(f + 2) <= 4u) f = 0;                  /* dead band (|f| < 3): no limit cycle at low rates */
        *w++ = (int16_t)sat16(f);
        if (w == e) w = b;
        if (++r0 == e) r0 = b;
        o[0] += mq15(y, gl);
        o[1] += mq15(y, gr);
        o += 2;
    } while (x != xe);
    c->w = (uint32_t)(w - b);
    c->lp = lp;
}

/* a block (FXH_BLOCK): the combs one after the other, a look at the link after each (~150 cycles a frame each) */
static void process(const int32_t *in, int32_t *out, uint32_t n)
{
    int32_t *x = work, i;
    uint32_t j;
    if (n > 24) {                          /* (44.1 kHz: two halves, the looks at the link closer) */
        process(in, out, 24);
        in += 48, out += 48, n -= 24;
    }
    for (j = 0; j < n; j++) {
        x[j] = (in[2 * j] + in[2 * j + 1]) >> 3;
        out[2 * j] = out[2 * j + 1] = 0;   /* (out may be in: read first) */
    }
    for (i = 0; i < NV; i++) {
        if (!cv[i].on) continue;
        comb_run(&cv[i], x, out, n);
        io();
    }
    for (j = 0; j < n; j++) {
        int32_t ol = out[2 * j], orr = out[2 * j + 1];
        dcl += ((ol - dcl) * dck) >> 15;   /* DC blocker (a comb rings at 0 Hz too) */
        dcr += ((orr - dcr) * dck) >> 15;
        out[2 * j] = mq15(sat16(ol - dcl), gain);
        out[2 * j + 1] = mq15(sat16(orr - dcr), gain);
    }
}
