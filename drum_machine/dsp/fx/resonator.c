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
    FX_MAGIC, FX_API, "resonator", (uint32_t)_image_end, (uint32_t)_bss_end, NP, FXH_SEND_A, 1,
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

static void process(const int32_t *in, int32_t *out, uint32_t n)
{
    while (n--) {
        int32_t x = (in[0] + in[1]) >> 3, ol = 0, orr = 0, i;
        for (i = 0; i < NV; i++) {
            struct comb *c = &cv[i];
            uint32_t ip, fr, r0, r1;
            int32_t y;
            if (!c->on) continue;
            ip = c->p8 >> 8; fr = c->p8 & 255;
            r0 = c->w >= ip ? c->w - ip : c->w + CL - ip;
            r1 = r0 ? r0 - 1 : CL - 1;
            {
                int32_t d = (c->b[r1] - c->b[r0]) * (int32_t)fr;
                y = c->b[r0] + (d >= 0 ? d >> 8 : -((-d) >> 8));
            }
            {
                c->lp += ((y - c->lp) * k + 16384) >> 15;   /* to nearest: follows y down to 0 */
            }
            {   /* feedback rounded towards zero: rings out to silence */
                int32_t f = c->lp * fb;
                f = f >= 0 ? f >> 15 : -((-f) >> 15);
                f += x;
                if (f < 3 && f > -3) f = 0;            /* dead band: no limit cycle at low rates */
                c->b[c->w] = (int16_t)sat16(f);
            }
            if (++c->w >= CL) c->w = 0;
            ol += mq15(y, c->gl);
            orr += mq15(y, c->gr);
        }
        dcl += ((ol - dcl) * dck) >> 15;   /* DC blocker (a comb rings at 0 Hz too) */
        dcr += ((orr - dcr) * dck) >> 15;
        out[0] = mq15(sat16(ol - dcl), gain);
        out[1] = mq15(sat16(orr - dcr), gain);
        in += 2;
        out += 2;
    }
}
