/*
 * JT-4000 voice engine: 2 oscillators (+ ring mod, balance), 4-pole
 * ladder VCF with its envelope, VCA envelope, 2 global LFOs, portamento /
 * glissando, poly / mono / unison, stereo spread, DSP effect sends.
 *
 * Fixed point, no 64-bit arithmetic.  Signals: 24-bit range (+-2^23) in
 * int32.  Control rate: sub-blocks of at most JT_SUB (16) frames;
 * envelopes, LFOs, pitch and filter coefficients once per sub-block, the
 * VCA gain ramps linearly across it.
 *
 * Oscillators: saw and pulse band-limited with polyBLEP (one divide at
 * each edge sample), triangle naive, supersaw = 7 naive saws, FM = sine
 * phase-modulated by OSC2 (or by itself = feedback when OSC2 is off).
 * Filter: kernel dsplib ladder (EMAC loop when the boot check passed).
 *
 * Hot path in on-chip SRAM0 (JT_FAST_CODE / JT_FAST_DATA), as the drum
 * machine's rules: no per-sample SDRAM access, no calls in sample loops
 * except the filter's.
 */
#include <string.h>
#include "jt.h"
#include "dsplib.h"
#include "silence.h"

#define ENV_ONE  (1 << 30)
#define A_FS     (1 << 23)
enum { ES_OFF, ES_ATT, ES_DEC, ES_SUS, ES_REL };

struct env { int32_t lvl; uint8_t st; };

struct voice {
    struct vaflt flt;
    uint32_t ph1, ph2, ss[7];
    uint32_t ss_inc[7];             /* supersaw increments for ss_p1 / ss_spread (ss_ok) */
    int32_t ss_p1, ss_spread;
    int32_t pc1, pc2;               /* pitches of ic1 / ic2 (pc_ok) */
    uint32_t ic1, ic2;
    uint8_t ss_ok, pc_ok;
    int32_t pitch, target;          /* MIDI note Q16 */
    int32_t fb1, fb2;               /* FM feedback history */
    int32_t drift, dtarget;         /* Q16 semitones */
    int32_t det;                    /* unison offset, Q16 */
    int32_t gl, gr;                 /* last VCA x pan gains, Q15 */
    int32_t pan;                    /* -32767..32767 */
    uint32_t nz;
    uint32_t age;
    struct env ae, fe;
    uint8_t note, gate, active, accent, fast;   /* fast: released by the CPU guard */
};

static struct {
    struct voice v[JT_MAXV];
    int32_t mix[2 * JT_SUB];
    int32_t o1[JT_SUB], o2[JT_SUB];
    int32_t vb[2 * JT_SUB];
    const jt_patch *p;
    const struct jt_global *g;
    uint32_t l1ph, l2ph, rng, fnz, age;
    int32_t l1, l2, sh1, sh2;       /* LFO outputs Q15 */
    int32_t last_pitch;
    int32_t master;                 /* Q15 */
    int send_mode;
    uint8_t held[16], nheld;        /* mono / unison note stack */
    uint8_t peak, nvoices, cap;     /* cap: polyphony limit of the CPU guard */
    uint32_t blocks, overloads, calm;
    uint32_t (*clock)(void);        /* microseconds, 0 = no guard */
} S JT_FAST_DATA;

/* control tables (SDRAM, read once per sub-block) */
static int32_t att_inc[100];        /* attack: level step per 16 frames */
static int32_t exp_k[100];          /* decay / release: Q15 fraction per 16 frames */
static int32_t porta_k[100];        /* glide: Q15 fraction per 16 frames */
static uint32_t lfo_k8;             /* mHz -> phase step per frame, Q8 */

void jt_engine_init(uint32_t rate)
{
    int i;
    memset(&S, 0, sizeof S);
    dsp_pitch_init(rate);
    for (i = 0; i < 100; i++) {
        uint32_t ms = dsp_time_ms[i];
        uint32_t fr = dsp_ms_to_frames(ms);          /* frames for the stage */
        uint32_t steps = fr / JT_SUB;
        att_inc[i] = (int32_t)(ENV_ONE / (steps ? steps : 1));
        /* -60 dB in ms: k = 1 - 1000^(-16 / frames) ~ 16 ln(1000) / frames */
        exp_k[i] = fr ? (int32_t)(3621672u / fr) : 32767;   /* 32768 x 16 x ln(1000) / frames */
        if (exp_k[i] > 32767) exp_k[i] = 32767;
        if (exp_k[i] < 1) exp_k[i] = 1;
        /* portamento 1..99: 4 ms .. 3 s (time constant) */
        if (i == 0) porta_k[i] = 32767;
        else {
            uint32_t pms = 4 + (uint32_t)i * i * 3000 / 9801;
            uint32_t pf = dsp_ms_to_frames(pms);
            porta_k[i] = (int32_t)(32768u * JT_SUB / (pf ? pf : 1));
            if (porta_k[i] > 32767) porta_k[i] = 32767;
            if (porta_k[i] < 1) porta_k[i] = 1;
        }
    }
    lfo_k8 = dsp_udiv64(256, 0, 1000 * dsp_rate());  /* 2^32 * 256 / (1000 rate) */
    S.rng = 0x1234567;
    S.fnz = 0x2545f491;
    S.master = 100 * 258;
    S.send_mode = 1;
    S.last_pitch = 60 << 16;
    S.cap = JT_MAXV;
    for (i = 0; i < JT_MAXV; i++) S.v[i].nz = 0x9e3779b9u * (i + 1);
}

void jt_engine_patch(const jt_patch *p) { S.p = p; }
void jt_engine_global(const struct jt_global *g) { S.g = g; }
void jt_engine_send_mode(int m) { S.send_mode = m >= 1 && m <= 4 ? m : 1; }
void jt_engine_master(int v) { S.master = (v < 0 ? 0 : v > 127 ? 127 : v) * 258; }

void jt_engine_set_clock(uint32_t (*us)(void)) { S.clock = us; }

void jt_engine_stats(struct jt_engine_stats *s)
{
    s->cap = S.cap;
    s->overloads = S.overloads;
    s->voices = S.nvoices;
    s->peak = S.peak;
    s->blocks = S.blocks;
    S.peak = 0;
}

int jt_voice_active(int i, int *note, int *level)
{
    const struct voice *v = &S.v[i];
    if (i < 0 || i >= JT_MAXV || !v->active) return 0;
    if (note) *note = v->note;
    if (level) *level = v->ae.lvl >> 23;            /* 0..128 */
    return 1;
}

/* ---------------------------------------------------------------- */
/* voices */
#define P(o) (S.p->b[o])

static int nvoices_mode(void)
{
    const struct jt_global *g = S.g;
    int n = !g ? 4 : g->voice_mode == VM_MONO ? 1 : g->voices;
    return n > S.cap ? S.cap : n;
}

static int porta_amt(void)
{
    int a = P(JO_PORTA_AMT);
    return a > 99 ? 0 : a;
}

static void voice_start(struct voice *v, int note, int accent, int32_t from, int retrig)
{
    int k;
    v->note = (uint8_t)note;
    v->gate = 1;
    v->accent = (uint8_t)accent;
    v->age = ++S.age;
    v->target = note << 16;
    v->pitch = porta_amt() && from ? from : v->target;
    if (!v->active) {
        vaflt_reset(&v->flt);
        v->gl = v->gr = 0;
        v->ae.lvl = v->fe.lvl = 0;
        v->fb1 = v->fb2 = 0;
        v->ph1 = v->ph2 = 0;
        for (k = 0; k < 7; k++) v->ss[k] = dsp_rand(&S.rng);
        retrig = 1;
    }
    if (retrig) v->ae.st = v->fe.st = ES_ATT;
    v->active = 1;
    v->fast = 0;
}

static void voice_release(struct voice *v)
{
    v->gate = 0;
    if (v->ae.st != ES_OFF) v->ae.st = ES_REL;
    if (v->fe.st != ES_OFF) v->fe.st = ES_REL;
}

static int pick_voice(int nv)
{
    int i, best = -1;
    for (i = 0; i < nv; i++)
        if (!S.v[i].active) return i;
    for (i = 0; i < nv; i++)                            /* oldest released */
        if (!S.v[i].gate && (best < 0 || S.v[i].age < S.v[best].age)) best = i;
    if (best >= 0) return best;
    for (i = 0; i < nv; i++)
        if (best < 0 || S.v[i].age < S.v[best].age) best = i;
    return best;
}

/* mono / unison: the voices that play the note, with their detune and pan */
static void mono_play(int note, int accent, int legato)
{
    const struct jt_global *g = S.g;
    int n = nvoices_mode(), i;
    int uni = g && g->voice_mode == VM_UNISON && n > 1;
    int32_t cents = uni ? g->uni_detune * 655 / 2 : 0;    /* +-uni_detune / 2 cents */
    for (i = 0; i < n; i++) {
        struct voice *v = &S.v[i];
        int32_t from = v->active ? v->pitch : S.last_pitch;
        v->det = uni ? (2 * i - (n - 1)) * cents / (n - 1) : 0;
        if (legato && v->active && v->gate) {
            v->target = note << 16;
            v->note = (uint8_t)note;
            if (!porta_amt()) v->pitch = v->target;
        } else {
            voice_start(v, note, accent, from, 1);
        }
    }
    for (i = n; i < JT_MAXV; i++)
        if (S.v[i].gate) voice_release(&S.v[i]);
    S.last_pitch = note << 16;
}

void jt_voice_on(int note, int accent)
{
    const struct jt_global *g = S.g;
    int i, nv = nvoices_mode();
    if (!S.p || note < 0 || note > 127) return;
    if (g && g->voice_mode != VM_POLY) {
        int had = S.nheld > 0;
        for (i = 0; i < S.nheld; i++)                   /* already in: to the top */
            if (S.held[i] == note) {
                memmove(S.held + i, S.held + i + 1, S.nheld - i - 1);
                S.nheld--;
                break;
            }
        if (S.nheld < sizeof S.held) S.held[S.nheld++] = (uint8_t)note;
        mono_play(note, accent, had && g->legato);
        return;
    }
    for (i = 0; i < nv; i++)                            /* same note held: retrigger it */
        if (S.v[i].active && S.v[i].note == note) break;
    if (i == nv) i = pick_voice(nv);
    S.v[i].det = 0;
    voice_start(&S.v[i], note, accent, S.last_pitch, 1);
    S.last_pitch = note << 16;
}

void jt_voice_off(int note)
{
    const struct jt_global *g = S.g;
    int i;
    if (g && g->voice_mode != VM_POLY) {
        int top = S.nheld ? S.held[S.nheld - 1] : -1;
        for (i = 0; i < S.nheld; i++)
            if (S.held[i] == note) {
                memmove(S.held + i, S.held + i + 1, S.nheld - i - 1);
                S.nheld--;
                break;
            }
        if (note != top) return;
        if (S.nheld) mono_play(S.held[S.nheld - 1], 0, g->legato);   /* back to the key still held */
        else
            for (i = 0; i < JT_MAXV; i++)
                if (S.v[i].gate) voice_release(&S.v[i]);
        return;
    }
    for (i = 0; i < JT_MAXV; i++)
        if (S.v[i].gate && S.v[i].note == note) voice_release(&S.v[i]);
}

void jt_voices_release(void)
{
    int i;
    S.nheld = 0;
    for (i = 0; i < JT_MAXV; i++)
        if (S.v[i].gate) voice_release(&S.v[i]);
}

void jt_voices_kill(void)
{
    int i;
    S.nheld = 0;
    for (i = 0; i < JT_MAXV; i++) {
        S.v[i].active = S.v[i].gate = 0;
        S.v[i].ae.st = S.v[i].fe.st = ES_OFF;
        S.v[i].ae.lvl = S.v[i].fe.lvl = 0;
    }
}

/* ---------------------------------------------------------------- */
/* envelopes: attack linear, decay / release exponential (-60 dB in the time) */
JT_FAST_CODE static void env_step(struct env *e, int a, int d, int s, int r, int n)
{
    int32_t t;
    if (a > 99) a = 0;
    if (d > 99) d = 0;
    if (r > 99) r = 0;
    if (s > 99) s = 99;
    t = s * (ENV_ONE / 99);
    switch (e->st) {
    case ES_ATT:
        e->lvl += (att_inc[a] >> 4) * n;
        if (e->lvl >= ENV_ONE || e->lvl < 0) {
            e->lvl = ENV_ONE;
            e->st = ES_DEC;
        }
        break;
    case ES_DEC: {
        int32_t dd = t - e->lvl, st = dsp_mulq15(dd, (exp_k[d] * n) >> 4);
        if (st == 0) st = dd > 0 ? 1 : dd < 0 ? -1 : 0;
        e->lvl += st;
        if (dd < (ENV_ONE >> 14) && dd > -(ENV_ONE >> 14)) e->st = ES_SUS;
        break;
    }
    case ES_SUS:
        e->lvl = t;                                    /* follows the knob */
        break;
    case ES_REL: {
        int32_t st = dsp_mulq15(e->lvl, (exp_k[r] * n) >> 4);
        e->lvl -= st < 64 ? 64 : st;
        if (e->lvl < (ENV_ONE >> 13)) {
            e->lvl = 0;
            e->st = ES_OFF;
        }
        break;
    }
    default:
        e->lvl = 0;
    }
}

/* ---------------------------------------------------------------- */
/* oscillators: n frames into o, 24-bit range */
JT_INLINE int32_t blepc(uint32_t dist, uint32_t d)     /* (1 - dist / dt)^2 x A, d = inc >> 15 */
{
    uint32_t t = dist / d;
    int32_t u = 32768 - (int32_t)(t > 32768 ? 32768 : t);
    return ((u * u) >> 15) << 8;
}

/* The band-limiting corrections only touch the samples next to an edge
 * (or a corner): the oscillators write the naive wave in a tight loop and
 * these add the rest there, visiting each edge once (one divide to find
 * it).  p = the phase relative to the edge, g x the polyBLEP (Q15) is
 * added after it and subtracted before it, as the per-sample tests did. */
JT_FAST_CODE static void blep_edges(int32_t *o, int n, uint32_t p, uint32_t inc, uint32_t d, int32_t g)
{
    int i = 0;
    uint32_t j;
    if (!d) return;
    while (i < n) {
        if (p < inc) {                                  /* just after the edge */
            uint32_t t = p / d;
            int32_t u = 32768 - (int32_t)(t > 32768 ? 32768 : t);
            o[i] += ((u * u) >> 15) * g;
            i++;
            p += inc;
            continue;
        }
        j = (0u - p - 1) / inc;                         /* to the last sample before the next edge */
        if (j >= (uint32_t)(n - i)) break;
        i += (int)j;
        p += j * inc;
        if (0u - p < inc) {
            uint32_t t = (0u - p) / d;
            int32_t u = 32768 - (int32_t)(t > 32768 ? 32768 : t);
            o[i] -= ((u * u) >> 15) * g;
        }
        i++;
        p += inc;
    }
}

/* polyBLAMP at a corner of the triangle (slope change 2 A_FS / 2^31 per
 * phase unit): (1 - |t|)^3 / 6 x the slope change per sample, either side;
 * sign +1 at the bottom (the band-limited corner is rounder: higher) */
JT_FAST_CODE static void blamp_corners(int32_t *o, int n, uint32_t p, uint32_t inc, uint32_t d, int sign)
{
    int i = 0;
    uint32_t j, dist;
    int32_t k = dsp_mulq15((int32_t)(inc >> 6), 5461);         /* inc / 2^6 / 6 */
    if (!d) return;
    while (i < n) {
        if (p < inc) dist = p;                          /* after the corner */
        else if (0u - p < inc) dist = 0u - p;           /* before it */
        else {
            j = (0u - p - 1) / inc;
            if (j >= (uint32_t)(n - i)) break;
            i += (int)j;
            p += j * inc;
            if (0u - p >= inc) { i++; p += inc; }
            continue;
        }
        {
            uint32_t t = dist / d;
            int32_t u = 32768 - (int32_t)(t > 32768 ? 32768 : t);
            int32_t u3 = (((u * u) >> 15) * u) >> 15;
            int32_t c = dsp_mulq15(k, u3);
            o[i] += sign > 0 ? c : -c;
        }
        i++;
        p += inc;
    }
}

JT_FAST_CODE static void osc_saw(uint32_t *php, uint32_t inc, int32_t *o, int n)
{
    uint32_t p = *php, p0 = p;
    int32_t *e = o + n, *q = o;
    while (q < e) { *q++ = ((int32_t)p >> 8) ^ (int32_t)0xff800000; p += inc; }
    *php = p;
    blep_edges(o, n, p0, inc, inc >> 15, 256);
}

JT_FAST_CODE static void osc_pulse(uint32_t *php, uint32_t inc, uint32_t w, int32_t *o, int n)
{
    uint32_t p = *php, p0 = p;
    int32_t *e = o + n, *q = o;
    while (q < e) { *q++ = p < w ? A_FS : -A_FS; p += inc; }
    *php = p;
    blep_edges(o, n, p0, inc, inc >> 15, -256);          /* the rise, at 0 */
    blep_edges(o, n, p0 - w, inc, inc >> 15, 256);       /* the fall, at w */
}

JT_FAST_CODE static void osc_tri(uint32_t *php, uint32_t inc, int32_t *o, int n)
{
    uint32_t p = *php, p0 = p;
    int i;
    for (i = 0; i < n; i++) {
        uint32_t x = p ^ (uint32_t)((int32_t)p >> 31);
        o[i] = (int32_t)(x >> 7) - A_FS;
        p += inc;
    }
    *php = p;
    blamp_corners(o, n, p0, inc, inc >> 15, 1);                    /* bottom, at 0 */
    blamp_corners(o, n, p0 - 0x80000000u, inc, inc >> 15, -1);     /* top */
}

JT_FAST_CODE static void osc_noise(uint32_t *nz, int32_t *o, int n)
{
    int i;
    for (i = 0; i < n; i++) o[i] = (int32_t)dsp_rand(nz) >> 8;
}

/* 7 saws: centre gc, the six others gs (Q8); each band-limited at its
 * edges (as in TRANCE): the naive sum, then the BLEP x its gain there */
JT_FAST_CODE static void osc_supersaw(uint32_t *ph, const uint32_t *inc, int32_t gc, int32_t gs, int32_t *o, int n)
{
    uint32_t p0 = ph[0], p1 = ph[1], p2 = ph[2], p3 = ph[3], p4 = ph[4], p5 = ph[5], p6 = ph[6];
    uint32_t q[7];
    int i, k;
    for (k = 0; k < 7; k++) q[k] = ph[k];
    for (i = 0; i < n; i++) {
        int32_t side = ((int32_t)p0 >> 11) + ((int32_t)p1 >> 11) + ((int32_t)p2 >> 11)
                     + ((int32_t)p4 >> 11) + ((int32_t)p5 >> 11) + ((int32_t)p6 >> 11);
        o[i] = (((int32_t)p3 >> 11) * gc + side * gs) >> 5;
        p0 += inc[0]; p1 += inc[1]; p2 += inc[2]; p3 += inc[3];
        p4 += inc[4]; p5 += inc[5]; p6 += inc[6];
    }
    ph[0] = p0; ph[1] = p1; ph[2] = p2; ph[3] = p3; ph[4] = p4; ph[5] = p5; ph[6] = p6;
    for (k = 0; k < 7; k++)
        if (k == 3 || gs)                                /* (int32_t)p >> 11 drops at p = 2^31 */
            blep_edges(o, n, q[k] - 0x80000000u, inc[k], inc[k] >> 15, k == 3 ? gc : gs);
}

/* sine phase-modulated by m (OSC2) or by its own output (feedback) */
JT_FAST_CODE static void osc_fm(struct voice *v, uint32_t inc, const int32_t *m, uint32_t k, int32_t *o, int n)
{
    uint32_t p = v->ph1;
    int32_t f1 = v->fb1, f2 = v->fb2;
    int i;
    for (i = 0; i < n; i++) {
        int32_t mod = m ? m[i] : (f1 + f2) >> 1;
        int32_t s = dsp_sin(p + (uint32_t)mod * k) * 256;
        f2 = f1;
        f1 = s;
        o[i] = s;
        p += inc;
    }
    v->ph1 = p;
    v->fb1 = f1;
    v->fb2 = f2;
}

/* ---------------------------------------------------------------- */
static int32_t lfo_value(int wave, uint32_t ph, int32_t sh)
{
    uint32_t u = ph >> 16;
    switch (wave) {
    case LW_SQUARE: return ph < 0x80000000u ? 32767 : -32767;
    case LW_SH:     return sh;
    default:        return u < 32768 ? (int32_t)(2 * u) - 32768 : 98303 - (int32_t)(2 * u);
    }
}

static void lfos(int n)
{
    uint32_t i1 = (dsp_lfo_mhz[P(JO_LFO1_SPEED) % 100] * lfo_k8 >> 8) * n;
    uint32_t i2 = (dsp_lfo_mhz[P(JO_LFO2_SPEED) % 100] * lfo_k8 >> 8) * n;
    uint32_t o1 = S.l1ph, o2 = S.l2ph;
    S.l1ph += i1;
    S.l2ph += i2;
    if (S.l1ph < o1) S.sh1 = (int32_t)(dsp_rand(&S.rng) >> 17) - 32768;
    if (S.l2ph < o2) S.sh2 = (int32_t)(dsp_rand(&S.rng) >> 17) - 32768;
    S.l1 = lfo_value(P(JO_LFO1_WAVE), S.l1ph, S.sh1);
    S.l2 = lfo_value(P(JO_LFO2_WAVE), S.l2ph, S.sh2);
}

static const int16_t ss_off[7] = { -32767, -20000, -9600, 0, 9600, 20000, 32767 };   /* supersaw spread, Q15 */

/* one voice, n frames, added to S.mix */
JT_FAST_CODE static void voice_render(struct voice *v, int n)
{
    const uint8_t *b = S.p->b;
    int w1 = b[JO_OSC1_WAVE] < W1_COUNT ? b[JO_OSC1_WAVE] : 0;
    int w2 = b[JO_OSC2_WAVE] < W2_COUNT ? b[JO_OSC2_WAVE] : 0;
    int l1a = b[JO_LFO1_AMT] % 100, l2a = b[JO_LFO2_AMT] % 100, l2d = b[JO_X_LFO2DST] & 3;
    int i, bal;
    int32_t pitch, p1, p2, lfo_pitch = 0, lfo_cut = 0, pwm = 0, c8, g, gl, gr, dgl, dgr, lvl;
    uint32_t inc1, inc2;
    int32_t *o1 = S.o1, *o2 = S.o2, *vb = S.vb, *mx = S.mix;

    env_step(&v->ae, b[JO_AENV_A], b[JO_AENV_D], b[JO_AENV_S], v->fast ? 8 : b[JO_AENV_R], n);
    env_step(&v->fe, b[JO_FENV_A], b[JO_FENV_D], b[JO_FENV_S], b[JO_FENV_R], n);

    /* glide */
    if (v->pitch != v->target) {
        int32_t d = v->target - v->pitch;
        int32_t st = dsp_mulq15(d, (porta_k[porta_amt()] * n) >> 4);
        if (st == 0 || (d < 256 && d > -256)) v->pitch = v->target;
        else v->pitch += st;
    }
    pitch = v->pitch;
    if (b[JO_PORTA_MODE] == PM_GLIS) pitch = (pitch + 0x8000) & ~0xffff;

    /* modulation */
    if (l1a) {
        if (b[JO_LFO1_DEST] == L1D_VCF) lfo_cut += (S.l1 * (l1a * 404 / 99)) >> 15;
        else lfo_pitch += dsp_mulq15(l1a * l1a * 80, S.l1);       /* 99: +-12 st */
    }
    if (l2a) {
        if (l2d == L2D_PWM) pwm = (S.l2 * l2a) >> 15;               /* +-99 */
        else if (l2d == L2D_PITCH) lfo_pitch += dsp_mulq15(l2a * l2a * 80, S.l2);
        else if (l2d == L2D_VCF) lfo_cut += (S.l2 * (l2a * 404 / 99)) >> 15;
    }
    if (b[JO_X_DRIFT] && b[JO_X_DRIFT] <= 99) {
        if ((dsp_rand(&S.rng) & 0x3fff) < (uint32_t)n)             /* new target ~ 3 per second */
            v->dtarget = ((int32_t)(dsp_rand(&S.rng) >> 16) - 32768) * b[JO_X_DRIFT] / 330;   /* +-15 ct at 99 */
        v->drift += (v->dtarget - v->drift) >> 8;
    } else v->drift = 0;
    pitch += lfo_pitch + v->drift + v->det + (S.g ? S.g->tune * 655 : 0);
    p1 = pitch + jt_coarse_st(b[JO_OSC1_COARSE]) * 65536 + (b[JO_OSC1_FINE] % 101) * 655;
    p2 = pitch + jt_coarse_st(b[JO_OSC2_COARSE]) * 65536 + (b[JO_OSC2_FINE] % 101) * 655;
    if (!v->pc_ok || p1 != v->pc1) { v->pc1 = p1; v->ic1 = dsp_pitch_inc(p1); }     /* same pitch: */
    if (!v->pc_ok || p2 != v->pc2) { v->pc2 = p2; v->ic2 = dsp_pitch_inc(p2); }     /* same increment */
    v->pc_ok = 1;
    inc1 = v->ic1;
    inc2 = v->ic2;

    /* OSC2 first (FM reads it) */
    switch (w2) {
    case W2_TRI:    osc_tri(&v->ph2, inc2, o2, n); break;
    case W2_SQUARE: osc_pulse(&v->ph2, inc2, 0x80000000u, o2, n); break;
    case W2_PWM: {
        int32_t pw = (b[JO_OSC2_PWM] % 100) + pwm;
        pw = pw < 0 ? 0 : pw > 99 ? 99 : pw;
        osc_pulse(&v->ph2, inc2, 0x80000000u - (uint32_t)pw * 19522579u, o2, n);   /* 50 % .. 5 % */
        break;
    }
    case W2_SAW:    osc_saw(&v->ph2, inc2, o2, n); break;
    case W2_NOISE:  osc_noise(&v->nz, o2, n); break;
    default:        memset(o2, 0, n * sizeof *o2);
    }
    {
        int32_t prm = (b[JO_OSC1_PARAM] % 100) + pwm;
        prm = prm < 0 ? 0 : prm > 99 ? 99 : prm;
        switch (w1) {
        case W1_TRI:    osc_tri(&v->ph1, inc1, o1, n); break;
        case W1_SQUARE: osc_pulse(&v->ph1, inc1, 0x80000000u, o1, n); break;
        case W1_PWM:    osc_pulse(&v->ph1, inc1, 0x80000000u - (uint32_t)prm * 19522579u, o1, n); break;
        case W1_SAW:    osc_saw(&v->ph1, inc1, o1, n); break;
        case W1_SUPSAW: {
            int32_t spread = prm * prm * 70 / 99;                  /* cents x 99: 70 ct at 99 */
            int k;
            if (!v->ss_ok || v->ss_p1 != p1 || v->ss_spread != spread) {   /* same pitch: same increments */
                for (k = 0; k < 7; k++)
                    v->ss_inc[k] = k == 3 ? inc1 : dsp_pitch_inc(p1 + (ss_off[k] * (spread * 655 / 99) >> 15));
                v->ss_p1 = p1;
                v->ss_spread = spread;
                v->ss_ok = 1;
            }
            osc_supersaw(v->ss, v->ss_inc, 85, prm ? 20 + prm * 31 / 99 : 0, o1, n);
            break;
        }
        case W1_FM:
            if (w2) osc_fm(v, inc1, o2, (uint32_t)(prm * prm * 768 / 9801), o1, n);
            else osc_fm(v, inc1, 0, (uint32_t)(prm * prm * 256 / 9801), o1, n);
            break;
        case W1_NOISE:  osc_noise(&v->nz, o1, n); break;
        default:        memset(o1, 0, n * sizeof *o1);
        }
    }

    /* ring mod + balance -> vb (stride 2, for the filter) */
    bal = b[JO_BALANCE] >= 0x40 && b[JO_BALANCE] <= 0x7f ? b[JO_BALANCE] - 0x40 : 31;
    {
        int32_t g1 = (63 - bal) * 520, g2 = bal * 520;
        if (b[JO_RING_SW] == 1 && w1 && w2) {
            int32_t ra = (b[JO_RING_AMT] % 100) * 331;
            for (i = 0; i < n; i++) {
                int32_t a = o1[i], r = ((a >> 8) * (o2[i] >> 8)) >> 7;
                a += dsp_mulq15(r - a, ra);
                vb[2 * i] = ((a >> 8) * g1 + (o2[i] >> 8) * g2) >> 7;
            }
        } else {
            for (i = 0; i < n; i++)
                vb[2 * i] = ((o1[i] >> 8) * g1 + (o2[i] >> 8) * g2) >> 7;
        }
    }

    /* VCF */
    {
        int amt = b[JO_FENV_AMT] % 100, kt = b[JO_X_KEYTRK] % 100;
        int32_t fe = (v->fe.lvl >> 15) * (amt * 1016 / 99) >> 15;
        c8 = (b[JO_CUTOFF] % 100) * 1016 / 99;
        c8 += b[JO_X_FENVINV] == 1 ? -fe : fe;
        c8 += lfo_cut;
        if (kt) c8 += ((v->pitch >> 16) - 60) * 87 * kt / 990;
        if (v->accent) c8 += 80;
        vaflt_set(&v->flt, c8, (b[JO_RESO] % 100) * 331, b[JO_X_FTYPE] <= VAF_WARM ? b[JO_X_FTYPE] : 0);
        vaflt_run(&v->flt, vb, (uint32_t)n, &S.fnz);
    }

    /* VCA: envelope x level x pan, ramped over the sub-block */
    lvl = 32767;
    if (b[JO_X_LEVEL] && b[JO_X_LEVEL] <= 24) {                    /* -1 dB per step */
        int k;
        for (k = 0; k < b[JO_X_LEVEL]; k++) lvl = lvl * 29205 >> 15;
    }
    if (v->accent) lvl = lvl * 45000 >> 15;
    g = ((v->ae.lvl >> 15) * lvl) >> 15;
    if (l2a && l2d == L2D_VCA)                                     /* tremolo */
        g = g * (32768 - ((l2a * 331 >> 1) * (S.l2 + 32768) >> 16)) >> 15;
    gl = g * (32767 - (v->pan > 0 ? v->pan : 0)) >> 15;
    gr = g * (32767 + (v->pan < 0 ? v->pan : 0)) >> 15;
    dgl = (gl - v->gl) / n;
    dgr = (gr - v->gr) / n;
    {
        int32_t a = v->gl, c = v->gr;
        for (i = 0; i < n; i++) {
            int32_t s = vb[2 * i];
            a += dgl;
            c += dgr;
            mx[2 * i] += dsp_mulq15(s, a);
            mx[2 * i + 1] += dsp_mulq15(s, c);
        }
    }
    v->gl = gl;
    v->gr = gr;
    if (v->ae.st == ES_OFF) {
        v->active = 0;
        v->gate = 0;
        v->gl = v->gr = 0;
    }
}

/* stereo position of a voice (SETTINGS Spread 0..99, 0 = all centre):
 *   mono    centre
 *   unison  the voices fanned out evenly, symmetric around the centre
 *   poly    by the key: C4 centre, two octaves down / up = full left / right,
 *           so a note always sounds in the same place */
static int32_t voice_pan(const struct voice *v, int k, int32_t spread)
{
    const struct jt_global *g = S.g;
    int32_t p;
    if (!g || !spread || g->voice_mode == VM_MONO) return 0;
    if (g->voice_mode == VM_UNISON) {
        int n = nvoices_mode();
        if (n < 2 || k >= n) return 0;
        p = (2 * k - (n - 1)) * 32767 / (n - 1);
    } else {
        p = ((int32_t)v->note - 60) * 32767 / 24;
        if (p > 32767) p = 32767;
        if (p < -32767) p = -32767;
    }
    return p * spread / 99;
}

/* (k2.1) 0: no voice sounds, nothing written (dsplib/silence.h; the LFOs still run: their phase as before) */
JT_FAST_CODE static int render_sub(int32_t *lr, int32_t *send, int n)
{
    const uint8_t *b = S.p->b;
    int i, k, nv = 0;
    int32_t spread = S.g ? S.g->spread : 0, sa, sb;
    lfos(n);
    for (k = 0; k < JT_MAXV && !S.v[k].active; k++) ;
    if (k == JT_MAXV) {
        S.nvoices = 0;
        return 0;
    }
    memset(S.mix, 0, 2 * n * sizeof S.mix[0]);
    for (k = 0; k < JT_MAXV; k++) {
        struct voice *v = &S.v[k];
        if (!v->active) continue;
        v->pan = voice_pan(v, k, spread);
        voice_render(v, n);
        nv++;
    }
    S.nvoices = (uint8_t)nv;
    for (i = 0; i < 2 * n; i++) {
        int32_t x = dsp_softclip(dsp_mulq15(S.mix[i], S.master), 24);
        if (x > 0x7fffff) x = 0x7fffff;
        if (x < -0x7fffff) x = -0x7fffff;
        lr[i] = x;
        x = x < 0 ? -x : x;
        if ((x >> 16) > S.peak) S.peak = (uint8_t)(x >> 16);
    }
    if (!send) return 1;
    sa = (b[JO_X_REVSEND] % 100) * 331;
    sb = (b[JO_X_DLYSEND] % 100) * 331;
    switch (S.send_mode) {
    case 4:                                             /* insert: all to the effect */
        for (i = 0; i < 2 * n; i++) { send[i] = lr[i]; lr[i] = 0; }
        break;
    case 3:                                             /* L = mono x send A, R = mono x send B */
        for (i = 0; i < 2 * n; i += 2) {
            int32_t m = (lr[i] >> 1) + (lr[i + 1] >> 1);
            send[i] = dsp_mulq15(m, sa);
            send[i + 1] = dsp_mulq15(m, sb);
        }
        break;
    default: {
        int32_t s = S.send_mode == 2 ? sb : sa;
        for (i = 0; i < 2 * n; i++) send[i] = dsp_mulq15(lr[i], s);
    }
    }
    return 1;
}

/* CPU guard: the audio task runs above everything; a render slower than
 * real time would freeze the unit.  Over 85 % of the block's time: the
 * oldest voice fades out fast and the polyphony drops by one; after ~1 s
 * under 60 % it goes back up one voice. */
static void guard(uint32_t us, uint32_t frames)
{
    uint32_t budget = frames * 1000000u / dsp_rate();
    int i, old = -1;
    if (us * 100 > budget * 85) {
        S.overloads++;
        S.calm = 0;
        for (i = 0; i < JT_MAXV; i++)
            if (S.v[i].active && (old < 0 || S.v[i].age < S.v[old].age)) old = i;
        if (S.nvoices > 1 && S.cap > 1) S.cap = (uint8_t)(S.nvoices - 1);
        if (old >= 0 && S.nvoices > S.cap) {
            S.v[old].gate = 0;
            S.v[old].ae.st = ES_REL;
            S.v[old].fast = 1;
        }
    } else if (us * 100 < budget * 60 && S.cap < JT_MAXV && ++S.calm > dsp_rate() / frames) {
        S.cap++;
        S.calm = 0;
    }
}

JT_FAST_CODE int jt_engine_render(int32_t *lr, int32_t *send, uint32_t frames)
{
    uint32_t pos = 0;
    snd_pieces sp = SND_PIECES;
    if (!S.p) return 0;                                 /* (no patch: silence, nothing written) */
    uint32_t t0 = S.clock ? S.clock() : 0;
    while (pos < frames) {
        int n = frames - pos > JT_SUB ? JT_SUB : (int)(frames - pos);
        snd_piece(&sp, lr, send, pos, (uint32_t)n, render_sub(lr + 2 * pos, send ? send + 2 * pos : 0, n));
        pos += (uint32_t)n;
    }
    S.blocks++;
    if (S.clock) guard(S.clock() - t0, frames);
    return snd_done(&sp);
}
