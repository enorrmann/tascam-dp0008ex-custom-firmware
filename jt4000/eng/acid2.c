/*
 * ACID2: ACID (eng/acid.c) with two bass lines and a 606-style snare.
 *
 * Two TB-303 style basses, each its own line in the pattern (note, accent,
 * slide, octave), its own sound (the 16 of ACID) and filter; line 2 has its
 * own transpose on top of the pattern's (default +12: a line above the
 * first).  The drums: ACID's kick and hats, and a snare as the TR-606's: two
 * tuned tones (the second 1.47 times the first, a short pitch drop) and a
 * noise burst through a high pass, its tone set by "snare tone" (more and
 * brighter noise: the snappy), its length by "snare len".  Kick, snare and
 * hats tune and decay on DRUMS.
 *
 * The panel: BASS1 BASS2 DRUMS STEPS on F1..F4, SEQ on METRO, MIX on EQ.
 * STEPS: the grid of the cursor's group (line 1, line 2 or the drums).
 * Pads 1..5: bass 1, bass 2, kick, snare, hats on / off.  Faders: the five
 * levels, kick duck, the two cutoffs.  REVERB knobs: rev send, dly send,
 * the basses' drive and echo, snare tune and tone.
 *
 * The echo: each bass into the DSP delay at its own "echo" (send B, with the
 * hats' "hat dly"); the rev / dly sends of MIX take both basses (no drums).
 * The render reads P[2][], D[] and the steps; the UI writes them (as ACID).
 */
#include <string.h>
#include "xport.h"

enum { NOTE, ACC, SLD, OCT, NOTE2, ACC2, SLD2, OCT2, KICK, SNARE, HAT, LAYERS };
#define STEPS 16
#define PATTERNS 16

#define GATE 0x10
#define ACCENT 0x20
#define SLIDE 0x40
#define UP 0x01
#define DOWN 0x02
typedef struct { uint8_t note[2], flags[2], octave[2], kick, snare, hat; } step_t;
static step_t pat[PATTERNS][STEPS];

/* ACID's eight patterns, a second line and a snare each (drums: o soft, x, X loud) */
static const struct {
    const char *note, *accent, *slide, *octave, *note2, *accent2, *slide2, *octave2, *kick, *snare, *hat;
} FACTORY[] = {
    {"cc.cDc.ccGc.Acd.", "..x...x..x....x.", "....x....x......", "..^....^..^.....",
     "g..g..A...f.D.c.", "x.........x.....", "...x........x...", "................",
     "x...x...x...x...", "....x.......x...", "..x...x...x...X."},
    {"c.cc.Dcc.cgc.fDc", "x.....x...x....x", "...x.....x..x...", ".^..v......^....",
     ".c..c.D..c..g.f.", "..x.....x.......", ".....x.......x..", "........^.......",
     "x...x...x...x...", "....x..o....x...", "oxoxoxoXoxoxoxoX"},
    {"aaaa.aga.aaC.aea", "...x....x..x....", "..x...x......x..", "....^......^..v.",
     "e...e...g...e.d.", "x.......x.......", "..........x.....", "................",
     "x...x...x...x.o.", "....x.......x.xx", "..X...X...X...X."},
    {"c.D.f.c.c.A.g.D.", "x.......x.x.....", "..x.......x...x.", "......^.....v...",
     "..g...g...A...g.", "..x.......x.....", "......x.........", "................",
     "x..x..x...x..x..", "....x..x....x...", "x.x.x.x.x.x.x.xX"},
    {"ccccDDffggffDDcc", "x...x...x...x...", ".x.x.x.x.x.x.x.x", "........^^......",
     "g.g.g.g.A.A.g.g.", "x...x...x...x...", "................", "........^^......",
     "x...x...x...x...", "....x.......x...", "..x...x...x...x."},
    {"e.eE.eb.e.ed.egA", "..x....x...x...x", "...x......x...x.", ".^....v...^.....",
     "b...b...d...b.A.", "x.......x.......", "....x.......x...", "..........^.....",
     "x.....x...x.....", "....x.o.....x.o.", "x.o.x.o.x.o.x.oX"},
    {"f.ff.fGf.fCf.fDf", "x..x..x..x..x..x", ".....x.....x....", "..^.....^.....v.",
     "C...C...D...C.G.", "x...x...x...x...", "..x.......x.....", "........v.......",
     "x...x...x...x...", "o...x...o...x..x", "oxoXoxoXoxoXoxoX"},
    {"d.d.d.dd.d.dFdad", "......x.....x.x.", "......x.......x.", "..v...^...v.....",
     "a.a...a.F...a...", "x.....x.........", ".........x......", "................",
     "x...x...x...x..x", "....x.......x..o", "..x...x...x.X.x."},
};

static uint8_t lvl_of(char c) { return (uint8_t)(c == 'o' ? 1 : c == 'x' ? 2 : c == 'X' ? 3 : 0); }

static void factory_line(step_t *st, int b, int s, const char *note, const char *acc, const char *sld, const char *oct)
{
    static const char LETTERS[] = "cCdDefFgGaAbx";
    int i;
    for (i = 0; i < 13; i++)
        if (note[s] == LETTERS[i]) { st->note[b] = (uint8_t)i; st->flags[b] = GATE; }
    if (acc[s] == 'x') st->flags[b] |= ACCENT;
    if (sld[s] == 'x') st->flags[b] |= SLIDE;
    st->octave[b] = oct[s] == '^' ? UP : oct[s] == 'v' ? DOWN : 0;
}

static void factory(void)
{
    unsigned p;
    int s;
    memset(pat, 0, sizeof pat);
    for (p = 0; p < sizeof FACTORY / sizeof FACTORY[0]; p++)
        for (s = 0; s < STEPS; s++) {
            step_t *st = &pat[p][s];
            factory_line(st, 0, s, FACTORY[p].note, FACTORY[p].accent, FACTORY[p].slide, FACTORY[p].octave);
            factory_line(st, 1, s, FACTORY[p].note2, FACTORY[p].accent2, FACTORY[p].slide2, FACTORY[p].octave2);
            st->kick = lvl_of(FACTORY[p].kick[s]);
            st->snare = lvl_of(FACTORY[p].snare[s]);
            st->hat = lvl_of(FACTORY[p].hat[s]);
        }
}

/* ---- the values the pages edit ---- */
#define SOUND_V 10
enum {
    V_TUNE, V_WAVE, V_CUT, V_RESO, V_ENV, V_DECAY, V_ACC, V_SLIDE, V_DRIVE, V_ECHO,             /* bass 1's sound */
    V_TUNE2, V_WAVE2, V_CUT2, V_RESO2, V_ENV2, V_DECAY2, V_ACC2, V_SLIDE2, V_DRIVE2, V_ECHO2,    /* bass 2's */
    V_SOUND2,                                                                                  /* bass 2's number */
    V_KTUNE, V_KLEN, V_STUNE, V_SLEN, V_STONE, V_HTONE, V_HLEN, V_KMUTE, V_SMUTE, V_HMUTE,
    V_PLAY, V_PAT, V_BPM, V_SWING, V_TRANS, V_TRANS2,
    V_RSEND, V_DSEND, V_RSYN, V_RSYN2, V_RKICK, V_RSNARE, V_RHAT, V_LSAVE, V_LLOAD,   /* random: 5 in a row */
    V_LBASS, V_LBASS2, V_LKICK, V_LSNARE, V_LHAT, V_DUCK, V_BMUTE, V_BMUTE2, V_HDLY,
    NV
};
static int16_t V[NV + 1];                   /* + bass 1's sound number (the "preset") */
#define PRESET_V NV
#define NRAND 5

/* ACID's 16 bass sounds, the example's bytes 0..255 (tune 128 = as written) */
static const uint8_t SOUND[16][SOUND_V] = {
    {128, 0, 70, 190, 150, 90, 180, 110, 90, 60},   {128, 255, 60, 200, 160, 70, 190, 110, 100, 60},
    {128, 0, 40, 235, 200, 140, 220, 140, 60, 90},  {128, 0, 110, 120, 90, 50, 120, 90, 230, 30},
    {128, 255, 30, 170, 230, 30, 200, 110, 150, 80}, {128, 0, 20, 220, 120, 220, 255, 200, 40, 120},
    {0, 0, 90, 150, 130, 100, 160, 110, 180, 40},    {255, 255, 80, 210, 170, 60, 200, 70, 70, 150},
    {128, 0, 150, 60, 60, 80, 100, 110, 20, 40},     {128, 0, 55, 250, 255, 45, 255, 110, 130, 70},
    {128, 255, 100, 100, 110, 170, 140, 240, 200, 50}, {128, 0, 30, 140, 255, 15, 180, 60, 255, 20},
    {128, 0, 80, 230, 60, 255, 120, 150, 0, 180},    {96, 255, 45, 180, 190, 110, 230, 130, 160, 70},
    {128, 0, 200, 180, 40, 100, 255, 110, 110, 60},  {128, 255, 10, 255, 140, 255, 150, 255, 30, 200},
};
static const char *const SOUND_NAMES[16] = {
    "CLASSIC", "HOLLOW", "SCREAM", "DIRTY", "BLIPS", "SWEEPS", "HEAVY", "ECHOES",
    "MELLOW", "ALL UP", "RUBBER", "FUZZ", "WHISTLE", "GROWL", "BITE", "SINGING",
};

/* per pattern: the two basses' sounds, as the example's bytes */
typedef struct { uint8_t v[2][SOUND_V], number[2]; } sound_t;
static sound_t psound[PATTERNS];

static void choose_sound(int p, int b, int n)
{
    memcpy(psound[p].v[b], SOUND[n], SOUND_V);
    psound[p].number[b] = (uint8_t)n;
}

/* ---- what the render reads, Q24 0..1 ---- */
enum { TUNE, WAVE, CUTOFF, RESO, ENVMOD, DECAY, ACCENT_AMT, SLIDE_TIME, DRIVE, ECHO, BP };
enum { KICK_TUNE, KICK_LEN, SN_TUNE, SN_LEN, SN_TONE, HAT_TONE, HAT_LEN, DP };
static volatile int32_t P[2][BP] XO_DATA;
static volatile int32_t D[DP] XO_DATA;
static volatile uint8_t mute, playing;                             /* mute: 1 2 basses, 16 kick, 32 hat, 64 snare */
static volatile int32_t lv_bass[2] = { X1, XF(0.8) }, lv_kick = X1, lv_snare = X1, lv_hat = X1, duck = XF(0.4);
static volatile int32_t hat_dly;                                   /* the hats' delay send, Q24 */
static volatile int pattern, queued = -1, transpose, transpose2 = 12, shown_pattern = -1;
static volatile int32_t tempo_samples = 3809 << 16, swing;          /* Q16 samples, Q24 0..0.4 */

static void use_sound(int p)
{
    int b, i;
    for (b = 0; b < 2; b++)
        for (i = 0; i < SOUND_V; i++) P[b][i] = psound[p].v[b][i] * (X1 / 255);
}

typedef struct {
    struct xd_osc osc;
    int32_t hz, goal, inc_hz;                /* Q16; inc_hz: the hz osc.inc is for (xd_hz_inc divides: not each sample) */
    int32_t env, amp, level, wow;            /* Q24 */
    uint32_t env_fall;                       /* Q31 */
    int32_t z[4], g, g_goal;                 /* Q24, G Q31 */
    int32_t glide, glide_for;                /* Q31, for that slide time (fall divides: only when it moves) */
    int gate;
    uint8_t tied, accent;
} bass_t;
static bass_t bass[2] XO_DATA;
static struct { uint32_t ph; int32_t bend, amp; uint32_t decay; } kick XO_DATA;
static struct { int32_t amp, last, last2; uint32_t decay; } hat XO_DATA;
static struct {
    uint32_t ph1, ph2;                       /* the two tones */
    int32_t bend, bamp, namp, lp, nz;        /* bend Q31; amps, noise states Q24 */
    uint32_t bdecay, ndecay;                 /* Q31 */
} snare XO_DATA;
static struct { int32_t left; int step; } seq = { 0, -1 };

static uint32_t fall(int32_t sec) { return xd_fall(sec); }

/* a bass's tuning in semitones (Q24): within 6 cents of one, that one */
static int32_t tuning(int b)
{
    int32_t st = mx(P[b][TUNE] - X1 / 2, 24 * X1), n = (st + (st < 0 ? -X1 / 2 : X1 / 2)) / X1 * X1, off = st - n;
    return off > -XF(0.06) && off < XF(0.06) ? n : st;
}

static const int32_t LEVEL[4] = { 0, XF(0.45), XF(0.8), X1 };

static void bass_step(int b, const step_t *st, int32_t len)
{
    bass_t *v = &bass[b];
    int note;
    if (!(st->flags[b] & GATE)) return;
    note = 36 + transpose + (b ? transpose2 : 0) + st->note[b] + (st->octave[b] & UP ? 12 : 0) - (st->octave[b] & DOWN ? 12 : 0);
    v->goal = xd_note_hz(xclamp(note, 12, 108) * X1 + tuning(b));
    v->accent = (st->flags[b] & ACCENT) != 0;
    v->level = v->accent ? X1 : XF(0.62);
    if (!v->tied) {
        int32_t d = P[b][DECAY];
        v->hz = v->goal;
        v->env = X1;
        v->env_fall = fall(v->accent ? XF(0.2) : XF(0.2) + mx(XF(2.3), mx(d, d)));
    }
    if (v->accent) v->wow += mx(X1 - v->wow, XF(0.6));
    v->tied = (st->flags[b] & SLIDE) != 0;
    v->gate = (int)(m31(len, v->tied ? C31(0.7) : C31(0.275)) * 2 >> 16);   /* x 1.4, x 0.55 */
}

static void next_step(void)
{
    const step_t *st;
    int32_t len;
    seq.step = (seq.step + 1) & (STEPS - 1);
    if (seq.step == 0 && queued >= 0) { pattern = queued; queued = -1; use_sound(pattern); }
    len = m31(tempo_samples, (X1 + (seq.step & 1 ? -swing : swing)) * 64) * 2;   /* x (1 -+ swing) */
    seq.left += len;
    st = &pat[pattern][seq.step];
    bass_step(0, st, len);
    bass_step(1, st, len);
    if (st->kick && !(mute & 16)) {
        kick.amp = LEVEL[st->kick & 3];
        kick.bend = 0x7fffffff;
        kick.ph = 0;
        kick.decay = fall(XF(0.06) + mx(XF(0.6), D[KICK_LEN]));
    }
    if (st->snare && !(mute & 64)) {
        snare.bamp = LEVEL[st->snare & 3];
        snare.namp = st->snare == 3 ? XF(1.2) : LEVEL[st->snare & 3];
        snare.bend = C31(0.9);
        snare.ph1 = 0;
        snare.ph2 = 0x20000000;
        snare.bdecay = fall(XF(0.05) + mx(XF(0.25), D[SN_LEN]));
        snare.ndecay = fall(XF(0.07) + mx(XF(0.45), D[SN_LEN]));
    }
    if (st->hat && !(mute & 32)) {
        hat.amp = LEVEL[st->hat & 3];
        hat.decay = fall(st->hat == 3 ? XF(0.1) + mx(XF(0.5), D[HAT_LEN]) : XF(0.015) + mx(XF(0.1), D[HAT_LEN]));
    }
}

static void quiet(void)
{
    int b;
    for (b = 0; b < 2; b++) { bass[b].gate = 0; bass[b].tied = 0; }
}

/* tan(x) for 0..1.1 (x Q28): the example's series */
static int32_t tangent(int32_t x)
{
    int32_t x2 = m28(x, x), p = C28(0.02187);
    p = C28(0.05397) + m28(x2, p);
    p = C28(0.13333) + m28(x2, p);
    p = C28(0.33333) + m28(x2, p);
    p = C28(1.0) + m28(x2, p);
    return m28(x, p);
}

static int16_t synth[64];                                  /* the basses, for the DSP's rev / dly sends */
static int16_t dly_b[64];                                  /* send B: the basses x their echo, the hats x hat dly */

static void a2_fx(struct xeng_fx *o)                       /* the echo, on the DSP */
{
    o->bpm = V[V_BPM];
    o->dly_sync = 6;                                    /* 1/8. = 1.5 steps */
    o->dly_fb = 50;
    o->dly_damp = 20;
    o->rev_size = 60;
    o->rev_damp = 40;
}

/* one bass's per-block values */
typedef struct { int32_t k, norm, gain, g_step, echo; uint32_t glide; } bblk_t;

static void bass_block(int b, int n, bblk_t *k)
{
    bass_t *v = &bass[b];
    const volatile int32_t *p = P[b];
    int32_t open, reso = p[RESO], drive = X1 + mx(XF(7.0), mx(p[DRIVE], p[DRIVE])), gain;
    if (p[SLIDE_TIME] != v->glide_for) {
        v->glide_for = p[SLIDE_TIME];
        v->glide = (int32_t)(0x7fffffff - fall(XF(0.03) + mx(XF(0.25), v->glide_for)));   /* Q31 */
    }
    k->glide = (uint32_t)v->glide;
    k->k = mx(XF(4.1), reso);                                                   /* Q24 */
    k->echo = mx(p[ECHO], XF(0.7));
    v->osc.wave = p[WAVE] < X1 / 2 ? XW_SAW : XW_SQUARE;
    open = mx(mx(v->env, p[ENVMOD]), XF(4.5)) + mx(mx(v->wow, p[ACCENT_AMT]), XF(2.2));
    {   /* hz = 45 x 2^(6.2 cutoff + open), <= 10500; g = tan(pi hz / SR); G = g / (1 + g) */
        int32_t e = (mx(XF(6.2), p[CUTOFF]) + open) >> 8;                          /* octaves, Q16 */
        uint32_t hz16 = xd_exp2u(e + (int32_t)(5.4918530963 * 65536), 16);         /* log2 45 */
        int32_t g;
        if (hz16 > (10500u << 16)) hz16 = 10500u << 16;
        g = tangent(m31((int32_t)hz16, C31(0.402123859659)));                       /* Q28 */
        v->g_goal = xd_div(g, C28(1.0) + g, 31);
    }
    k->g_step = (v->g_goal - v->g) / n;
    {                                                                           /* 1 / (1 + k G^4), this block */
        int32_t G2 = m31(v->g, v->g);
        k->norm = xd_div(X1, X1 + mx(k->k, m31(G2, G2) >> 7), 31);
    }
    gain = v->accent ? X1 + p[ACCENT_AMT] : X1;
    k->gain = mx(drive, gain);                                                  /* drive x (1 + accent) */
}

/* one sample of a bass: the oscillator through its ladder, Q24 */
static inline __attribute__((always_inline)) int32_t bass_tick(bass_t *v, const bblk_t *k, int muted)
{
    int32_t G, G2, G3, x, back, u;
    int s;
    if (v->gate > 0) v->gate--;
    if (v->tied || v->hz != v->goal) v->hz += m31(v->goal - v->hz, (int32_t)k->glide);
    else v->hz = v->goal;
    if (v->hz != v->inc_hz) { v->osc.inc = xd_hz_inc(v->hz); v->inc_hz = v->hz; }
    v->amp += m31((v->gate > 0 ? v->level : 0) - v->amp, v->gate > 0 ? C31(0.02) : C31(0.004));
    v->env = m31(v->env, (int32_t)v->env_fall);
    v->wow = m31(v->wow, C31(0.99994));
    v->g += k->g_step;
    G = v->g;
    G2 = m31(G, G);
    G3 = m31(G2, G);
    x = mx(xd_osc_next(&v->osc), XF(0.6));
    back = m31_3(v->z[0], G3, v->z[1], G2, v->z[2], G) + v->z[3];
    back -= m31(back, G);
    u = x + mx(x, k->k / 2) - mx(back, k->k);
    u = xd_softclip(m31(u, k->norm));
    for (s = 0; s < 4; s++) {
        int32_t w = m31(u - v->z[s], G);
        u = w + v->z[s];
        v->z[s] = u + w;
    }
    return muted ? 0 : mx(xd_softclip(mx(u, k->gain)), v->amp);
}

static inline __attribute__((always_inline)) int16_t to16(int32_t x) { return (int16_t)xclamp(m31(mx(x, XF(0.8)), 30000 << 7), -32768, 32767); }

static void render(int16_t *out, int n)
{
    int i, run = playing;
    bblk_t k0, k1;
    int32_t kick_hz = XF(34.0) + mx(XF(50.0), D[KICK_TUNE]), hat_tone = D[HAT_TONE], tone = D[SN_TONE];
    uint32_t kick_inc0 = xd_hz_inc(kick_hz >> 8);                                   /* Q16 Hz */
    uint32_t sn_inc0 = xd_hz_inc((140 << 16) + mx(260 << 16, D[SN_TUNE]));          /* 140..400 Hz */
    int32_t sn_lp = C31(0.2) + m31(C31(0.75), tone * 128);                         /* the noise's low pass, Q31 */
    int32_t sn_ng = XF(0.45) + mx(XF(0.8), tone), sn_bg = XF(0.85) - mx(XF(0.4), tone);
    bass_block(0, n, &k0);
    bass_block(1, n, &k1);

    for (i = 0; i < n; i++) {
        int32_t white, kk, h1, h2, h, sn, b0, b1, dry, kenv, dg, bp0, bp1;
        if (run) {
            seq.left -= 65536;
            if (seq.left <= 0) next_step();
        }
        b0 = bass_tick(&bass[0], &k0, mute & 1);       /* muted: still played (its echo rings out) */
        b1 = bass_tick(&bass[1], &k1, mute & 2);

        /* kick and hat (ACID's) */
        white = xd_rand();
        if (kick.amp) {                                   /* (silent: 0 anyway, its phase and bend restart at a hit) */
            kick.bend = m31(kick.bend, C31(0.9985));
            kick.ph += kick_inc0 + 4 * (uint32_t)m31((int32_t)kick_inc0, kick.bend);
            kk = xd_softclip(mx(mx(xd_sin(kick.ph), kick.amp), XF(1.6)));
            kick.amp = m31(kick.amp, (int32_t)kick.decay);
        } else
            kk = 0;
        h1 = white - hat.last;
        h2 = h1 - hat.last2;
        hat.last = white;
        hat.last2 = h1;
        h = mx(h1 + mx(h2 - h1, hat_tone), hat.amp);
        hat.amp = m31(hat.amp, (int32_t)hat.decay);

        /* the snare: two tones (a short drop into the pitch), noise high passed at ~1 kHz then low passed */
        if (snare.bamp | snare.namp) {
            uint32_t inc;
            int32_t nw = xd_rand(), hp;
            snare.bend = m31(snare.bend, C31(0.996));
            inc = sn_inc0 + (uint32_t)(m31((int32_t)sn_inc0, snare.bend) >> 1);
            snare.ph1 += inc;
            snare.ph2 += inc + (inc >> 1) - (inc >> 5);                          /* x 1.47 */
            hp = nw - snare.lp;
            snare.lp += m31(nw - snare.lp, C31(0.18));
            snare.nz += m31(hp - snare.nz, sn_lp);
            sn = mx(mx(xd_sin(snare.ph1) + mx(xd_sin(snare.ph2), XF(0.55)), snare.bamp), sn_bg)
                 + mx(mx(snare.nz, snare.namp), sn_ng);
            snare.bamp = m31(snare.bamp, (int32_t)snare.bdecay);
            snare.namp = m31(snare.namp, (int32_t)snare.ndecay);
            if (snare.bamp < 64 && snare.namp < 64) snare.bamp = snare.namp = 0;
        } else
            sn = 0;

        kenv = kick.amp > X1 ? X1 : kick.amp;
        dg = X1 - mx(duck, kenv);                                                    /* the kick ducks the basses */
        bp0 = mx(mx(mx(XF(0.55), b0), lv_bass[0]), dg);
        bp1 = mx(mx(mx(XF(0.5), b1), lv_bass[1]), dg);
        h = mx(mx(XF(0.26), h), lv_hat);
        sn = mx(mx(XF(0.6), sn), lv_snare);
        dry = mx(mx(XF(0.7), kk), lv_kick) + h + sn + bp0 + bp1;
        out[i] = (int16_t)m31(xd_softclip(mx(dry, XF(0.8))), 30000 << 7);
        synth[i] = to16(bp0 + bp1);                                                  /* the DSP sends: no drums */
        dly_b[i] = to16(mx(bp0, k0.echo) + mx(bp1, k1.echo) + mx(h, hat_dly));       /* send B: the echoes */
    }
}

/* ---- the host's calls ---- */
static uint32_t rnd_s = 0x5EED;
static int16_t rand_seen[NRAND];
static void a2_random(uint32_t seed, int part);

static uint8_t mute_bits(void)
{
    return (uint8_t)((V[V_BMUTE] ? 1 : 0) | (V[V_BMUTE2] ? 2 : 0) | (V[V_KMUTE] ? 16 : 0) | (V[V_HMUTE] ? 32 : 0) |
                     (V[V_SMUTE] ? 64 : 0));
}

static void a2_reset(void)
{
    int p;
    memset(bass, 0, sizeof bass);
    memset(&kick, 0, sizeof kick);
    memset(&hat, 0, sizeof hat);
    memset(&snare, 0, sizeof snare);
    bass[0].osc.wave = bass[1].osc.wave = XW_SAW;
    bass[0].inc_hz = bass[1].inc_hz = -1;
    bass[0].glide_for = bass[1].glide_for = -1;
    seq.left = 0;
    seq.step = -1;
    factory();
    for (p = 0; p < PATTERNS; p++) { choose_sound(p, 0, 0); choose_sound(p, 1, 1); }   /* CLASSIC, HOLLOW */
    pattern = 0;
    queued = -1;
    transpose = 0;
    transpose2 = 12;
    mute = 0;
    playing = 0;
    swing = 0;
    tempo_samples = (int32_t)(32000.0 * 15.0 / 126 * 65536);
    D[KICK_TUNE] = XF(0.4); D[KICK_LEN] = XF(0.4); D[SN_TUNE] = XF(0.5); D[SN_LEN] = XF(0.4); D[SN_TONE] = XF(0.5);
    D[HAT_TONE] = XF(0.5); D[HAT_LEN] = XF(0.4);
    use_sound(0);
    V[V_KTUNE] = 40; V[V_KLEN] = 40; V[V_STUNE] = 50; V[V_SLEN] = 40; V[V_STONE] = 50; V[V_HTONE] = 50; V[V_HLEN] = 40;
    V[V_KMUTE] = V[V_SMUTE] = V[V_HMUTE] = V[V_BMUTE] = V[V_BMUTE2] = 0;
    V[V_PLAY] = 0; V[V_PAT] = 0; V[V_BPM] = 126; V[V_SWING] = 0; V[V_TRANS] = 0; V[V_TRANS2] = 12;
    V[V_RSEND] = 15; V[V_DSEND] = 0; V[V_HDLY] = 0;
    V[V_LBASS] = V[V_LKICK] = V[V_LSNARE] = V[V_LHAT] = 100; V[V_LBASS2] = 80; V[V_DUCK] = 40;
    lv_bass[0] = lv_kick = lv_snare = lv_hat = X1; lv_bass[1] = XF(0.8); duck = XF(0.4); hat_dly = 0;
    for (p = 0; p < NRAND; p++) V[V_RSYN + p] = rand_seen[p] = 0;
    xh_send(1, V[V_RSEND] * 32767 / 100, V[V_DSEND] * 32767 / 100);
    xh_send_b(1);
    shown_pattern = -1;
}

/* a sound byte as the page shows it: tune in semitones, wave, 0..100 */
static int shown(int i, int b)
{
    return i == V_TUNE ? ((b * 24 + 127) / 255) - 12 : i == V_WAVE ? b >= 128 : (b * 100 + 127) / 255;
}
static uint8_t stored(int i, int v)
{
    return (uint8_t)(i == V_TUNE ? xclamp(((v + 12) * 255 + 12) / 24, 0, 255) : i == V_WAVE ? (v ? 255 : 0) : (v * 255 + 50) / 100);
}

/* the playing pattern's sounds into the values (UI side) */
static void show_sound(void)
{
    const sound_t *s = &psound[pattern];
    int i;
    for (i = 0; i < SOUND_V; i++) {
        V[V_TUNE + i] = (int16_t)shown(i, s->v[0][i]);
        V[V_TUNE2 + i] = (int16_t)shown(i, s->v[1][i]);
    }
    V[PRESET_V] = s->number[0];
    V[V_SOUND2] = s->number[1];
    shown_pattern = pattern;
}

static void a2_apply(void)
{
    sound_t *s = &psound[pattern];
    int i;
    if (shown_pattern != pattern) show_sound();
    if (V[PRESET_V] != s->number[0] || V[V_SOUND2] != s->number[1]) {   /* a "sound" row: a factory sound */
        if (V[PRESET_V] != s->number[0]) choose_sound(pattern, 0, xclamp(V[PRESET_V], 0, 15));
        if (V[V_SOUND2] != s->number[1]) choose_sound(pattern, 1, xclamp(V[V_SOUND2], 0, 15));
        show_sound();
    }
    for (i = 0; i < SOUND_V; i++) {                         /* the values changed into this pattern's sounds */
        if (V[V_TUNE + i] != shown(i, s->v[0][i])) s->v[0][i] = stored(i, V[V_TUNE + i]);
        if (V[V_TUNE2 + i] != shown(i, s->v[1][i])) s->v[1][i] = stored(i, V[V_TUNE2 + i]);
    }
    use_sound(pattern);
    D[KICK_TUNE] = V[V_KTUNE] * (X1 / 100);
    D[KICK_LEN] = V[V_KLEN] * (X1 / 100);
    D[SN_TUNE] = V[V_STUNE] * (X1 / 100);
    D[SN_LEN] = V[V_SLEN] * (X1 / 100);
    D[SN_TONE] = V[V_STONE] * (X1 / 100);
    D[HAT_TONE] = V[V_HTONE] * (X1 / 100);
    D[HAT_LEN] = V[V_HLEN] * (X1 / 100);
    mute = mute_bits();
    lv_bass[0] = xpct(V[V_LBASS]);
    lv_bass[1] = xpct(V[V_LBASS2]);
    lv_kick = xpct(V[V_LKICK]);
    lv_snare = xpct(V[V_LSNARE]);
    lv_hat = xpct(V[V_LHAT]);
    duck = xpct(V[V_DUCK]);
    hat_dly = xpct(V[V_HDLY]);
    xh_send_b(1);                                           /* the basses' echo (and the hats) */
    swing = V[V_SWING] * (X1 / 200);                        /* 0..80 % = 0..0.4 */
    tempo_samples = (int32_t)(((uint32_t)32000 * 15 << 8) / (uint32_t)V[V_BPM] << 8);
    transpose = V[V_TRANS];
    transpose2 = V[V_TRANS2];
    xh_send(1, V[V_RSEND] * 32767 / 100, V[V_DSEND] * 32767 / 100);
    for (i = 0; i < NRAND; i++)                             /* SEQ's random rows: pressed */
        if (V[V_RSYN + i] != rand_seen[i]) {
            rand_seen[i] = V[V_RSYN + i];
            if (rand_seen[i]) a2_random(rnd_s ^ (uint32_t)seq.left * 2654435761u ^ (uint32_t)seq.step, 1 << i);
        }
    if (V[V_PAT] != pattern) {
        if (playing) queued = V[V_PAT];                     /* at the end of the bar */
        else { pattern = V[V_PAT]; use_sound(pattern); show_sound(); }
    }
    if (V[V_PLAY] != playing) {
        if (V[V_PLAY]) { seq.step = -1; seq.left = 0; }
        else quiet();
        playing = (uint8_t)V[V_PLAY];
    }
}

static void a2_preset(int n)                                /* a sound into bass 1 of this pattern */
{
    choose_sound(pattern, 0, n);
    show_sound();
    use_sound(pattern);
}

static void a2_key(int note, int vel)                       /* the 303's transpose: it stays */
{
    if (!vel) return;
    transpose = xclamp(note - 60, -24, 24);
    V[V_TRANS] = (int16_t)transpose;
}

static void a2_stop(void)
{
    playing = 0;
    V[V_PLAY] = 0;
    quiet();
}

static const uint8_t PAD_V[5] = { V_BMUTE, V_BMUTE2, V_KMUTE, V_SMUTE, V_HMUTE };

static void a2_control(int c, int v)
{
    if (c == XC_PLAY) {
        if (playing) a2_stop();
        else { seq.step = -1; seq.left = 0; playing = 1; V[V_PLAY] = 1; }
    }
    if (c == XC_PAD && (v & 0x100) && (v & 0xff) < 5) {           /* pads 1..5: the parts on / off */
        V[PAD_V[v & 0xff]] = (int16_t)!V[PAD_V[v & 0xff]];
        mute = mute_bits();
    }
}

static int a2_pad_leds(void)                                    /* lit: the part sounds */
{
    int i, m = 0;
    for (i = 0; i < 5; i++) if (!V[PAD_V[i]]) m |= 1 << i;
    return m;
}

static const struct xsdk SDK = { a2_reset, a2_preset, a2_apply, a2_key, a2_stop, render, a2_control, synth, 0, 1, dly_b };

static void a2_init(uint32_t rate) { (void)rate; xh_start(&SDK); }
static int a2_busy(void) { return playing; }

/* patterns and their sounds: saved with the values */
static int a2_save(uint8_t *b, int max)
{
    int n = (int)(sizeof pat + sizeof psound);
    if (n > max) return 0;
    memcpy(b, pat, sizeof pat);
    memcpy(b + sizeof pat, psound, sizeof psound);
    return n;
}

static void line_fix(int p);
static void a2_load(const uint8_t *b, int n)
{
    int p;
    if (n < (int)(sizeof pat + sizeof psound)) return;
    memcpy(pat, b, sizeof pat);
    memcpy(psound, b + sizeof pat, sizeof psound);
    for (p = 0; p < PATTERNS; p++) line_fix(p);
    pattern = V[V_PAT];
    use_sound(pattern);
    shown_pattern = -1;
}

/* ---- random parts (UI task), as ACID's: the selected pattern's ---- */
static int rnd(int n) { rnd_s ^= rnd_s << 13; rnd_s ^= rnd_s >> 17; rnd_s ^= rnd_s << 5; return (int)((rnd_s >> 8) % (uint32_t)n); }
static int chance(int pct) { return rnd(100) < pct; }

/* hats (0 none, 1 soft, 2 closed, 3 open) as techno, house or trance play them (ACID's) */
static void rand_hats(uint8_t *h)
{
    int style = rnd(3), mode = rnd(style ? 4 : 5), s;
    memset(h, 0, STEPS);
    for (s = 0; s < STEPS; s++) {
        int q = s & 3, off = q == 2, odd = s & 1;
        uint8_t c = 0;
        if (style == 0) {
            if (mode == 0) c = odd ? 1 : off ? 3 : 2;
            else if (mode == 1) c = off ? 3 : odd && chance(25) ? 1 : 0;
            else if (mode == 2) c = odd ? 0 : off ? 2 : chance(30) ? 1 : 0;
            else if (mode == 3) c = chance(70) ? (off ? 3 : odd ? 1 : 2) : 0;
            else c = odd ? 2 : q == 0 ? 1 : 3;
        } else if (style == 1) {
            if (mode == 0) c = off ? 3 : 0;
            else if (mode == 1) c = off ? 3 : odd ? 0 : 2;
            else if (mode == 2) c = off ? 3 : q == 3 ? 1 : q == 1 && chance(40) ? 1 : 0;
            else c = off ? 3 : odd ? (chance(60) ? 1 : 0) : 0;
        } else {
            if (mode == 0) c = off ? 3 : 0;
            else if (mode == 1) c = off ? 3 : odd ? 1 : 2;
            else if (mode == 2) c = off ? 3 : chance(55) ? (odd ? 1 : 2) : 0;
            else c = off ? 3 : q == 3 ? 2 : 0;
        }
        h[s] = c;
    }
    if (chance(35)) {
        static const uint8_t ROLL[4][4] = { { 2, 2, 2, 3 }, { 1, 2, 1, 3 }, { 0, 2, 2, 3 }, { 2, 1, 2, 2 } };
        memcpy(h + 12, ROLL[rnd(4)], 4);
    } else if (chance(40)) h[15] = 3;
    if (chance(50)) {
        s = rnd(STEPS);
        h[s] = h[s] ? 0 : 1;
    }
}

/* the snare: the backbeat (5 and 13), a broken one now and then, ghosts, a roll or a flam at the end */
static void rand_snare(uint8_t *sn)
{
    static const char *const FIG[6] = { "....x.......x...", "....x.......x...", "....x..o....x...", "....x.......x.x.",
                                        "....x..x.o..x...", "..o.x...o...x..o" };
    const char *f = FIG[rnd(6)];
    int s;
    for (s = 0; s < STEPS; s++) sn[s] = lvl_of(f[s]);
    for (s = 0; s < STEPS; s++)                                   /* ghosts on the off sixteenths */
        if (!sn[s] && (s & 1) && chance(12)) sn[s] = 1;
    if (chance(30)) {                                             /* the end of the bar */
        static const uint8_t ROLL[4][4] = { { 0, 1, 2, 3 }, { 2, 0, 2, 2 }, { 1, 1, 2, 3 }, { 0, 2, 0, 3 } };
        memcpy(sn + 12, ROLL[rnd(4)], 4);
    } else if (chance(40)) sn[12] = 3;                            /* an accent on the last backbeat */
}

/* a bass line: a root it keeps coming back to, minor-pentatonic notes around it, gaps, accents,
 * octave jumps, and slides as a 303 line has them: into the next note, never one of the same pitch
 * (that only ties them: no glide to hear), half of them an octave away (the squelch), with an accent
 * often.  Line 2 answers line 1: fewer notes, on its root's fifth and third more, where line 1 rests */
static int line_pitch(const step_t *st, int b)
{
    return st->note[b] + (st->octave[b] & UP ? 12 : 0) - (st->octave[b] & DOWN ? 12 : 0);
}
static void rand_line(step_t *row, int b, int root)
{
    static const uint8_t STEP1[8] = { 0, 0, 0, 3, 5, 7, 10, 12 };
    static const uint8_t STEP2[8] = { 0, 7, 7, 3, 10, 5, 12, 0 };
    int s, dens = b ? 30 + rnd(30) : 55 + rnd(35);
    for (s = 0; s < STEPS; s++) {
        step_t *st = &row[s];
        int i = s || b ? (b ? STEP2 : STEP1)[rnd(8)] : 0, n = root + (i == 12 ? 0 : i);
        int d = b && !(row[s].flags[0] & GATE) ? dens + 25 : dens;   /* line 2: into line 1's gaps */
        st->note[b] = 0;
        st->flags[b] = 0;
        st->octave[b] = 0;
        if ((s == 0 && !b) || chance(d)) {
            st->flags[b] = GATE;
            st->octave[b] = i == 12 ? UP : 0;
            if (n > 12) n -= 12;
            st->note[b] = (uint8_t)n;
            if (chance(25)) st->flags[b] |= ACCENT;
            if (!st->octave[b] && chance(12)) st->octave[b] = chance(70) ? UP : DOWN;
        }
    }
    for (s = 0; s + 1 < STEPS; s++) {                             /* the slides: from a note into the next */
        step_t *a = &row[s], *n = &row[s + 1];
        if (!(a->flags[b] & GATE) || !(n->flags[b] & GATE) || !chance(b ? 28 : 38)) continue;
        a->flags[b] |= SLIDE;
        if (chance(50) || line_pitch(n, b) == line_pitch(a, b))   /* an octave away (or the same pitch: no glide) */
            n->octave[b] = a->octave[b] & UP ? 0 : UP;
        if (line_pitch(n, b) == line_pitch(a, b)) n->note[b] = (uint8_t)(n->note[b] >= 7 ? n->note[b] - 5 : n->note[b] + 7);
        if (chance(45)) n->flags[b] |= ACCENT;                    /* the slide's target accented: the 303's squelch */
    }
}

static void a2_random(uint32_t seed, int part)                    /* part: 1 2 lines, 4 kick, 8 snare, 16 hats */
{
    static const uint8_t ROOTS[5] = { 0, 2, 4, 5, 9 };
    static const char *const KICKS[5] = { "x...x...x...x...", "x...x...x...x.o.", "x..x..x...x..x..", "x.....x...x.....",
                                          "x...x...x...x..x" };
    step_t *row = pat[V[V_PAT]];
    const char *k;
    uint8_t h[STEPS], sn[STEPS];
    int s, root;
    rnd_s = seed | 1;
    rnd(2);
    root = ROOTS[rnd(5)];
    k = KICKS[rnd(5)];
    if (part & 16) rand_hats(h);
    if (part & 8) rand_snare(sn);
    for (s = 0; s < STEPS; s++) {
        if (part & 4) row[s].kick = lvl_of(k[s]);
        if (part & 8) row[s].snare = sn[s];
        if (part & 16) row[s].hat = h[s];
    }
    if (part & 1) rand_line(row, 0, root);
    if (part & 2) {
        for (s = 0; s < STEPS; s++)                               /* line 2 on line 1's root (its first note) */
            if (row[s].flags[0] & GATE) { root = row[s].note[0] % 12; break; }
        rand_line(row, 1, root);
    }
}

/* "A2L1", the 16 steps, the two sounds */
static void line_fix(int p)                                       /* nothing out of range */
{
    int s, b;
    for (s = 0; s < STEPS; s++) {
        step_t *st = &pat[p][s];
        for (b = 0; b < 2; b++) {
            if (st->note[b] > 12) st->note[b] = 12;
            st->flags[b] &= GATE | ACCENT | SLIDE;
            if (st->octave[b] > DOWN) st->octave[b] = 0;
        }
        st->kick &= 3;
        st->snare &= 3;
        st->hat &= 3;
    }
    for (b = 0; b < 2; b++)
        if (psound[p].number[b] > 15) psound[p].number[b] = 0;
}

static int line_save(uint8_t *b, int max)
{
    int n = 4 + (int)sizeof pat[0] + (int)sizeof psound[0];
    if (n > max) return 0;
    memcpy(b, "A2L1", 4);
    memcpy(b + 4, pat[V[V_PAT]], sizeof pat[0]);
    memcpy(b + 4 + sizeof pat[0], &psound[V[V_PAT]], sizeof psound[0]);
    return n;
}

static int line_load(const uint8_t *b, int n)
{
    int p = V[V_PAT];
    if (n < 4 + (int)sizeof pat[0] + (int)sizeof psound[0] || memcmp(b, "A2L1", 4)) return 0;
    memcpy(pat[p], b + 4, sizeof pat[0]);
    memcpy(&psound[p], b + 4 + sizeof pat[0], sizeof psound[0]);
    line_fix(p);
    shown_pattern = -1;                                           /* its sounds into the values */
    if (p == pattern) use_sound(p);
    return 1;
}

/* ---- pages ---- */
static const char *const WAVES[] = { "saw", "square" };
static const char *const ONOFF[] = { "off", "on" };
static const char *const PLAYS[] = { "stop", "play" };
static const char *const PATS[16] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" };

static const struct xeng_item BASS1_ITEMS[] = {
    { "tune", V_TUNE, -12, 12, 0 }, { "wave", V_WAVE, 0, 1, WAVES },
    { "cutoff", V_CUT, 0, 100, 0 }, { "resonance", V_RESO, 0, 100, 0 }, { "env mod", V_ENV, 0, 100, 0 },
    { "decay", V_DECAY, 0, 100, 0 }, { "accent", V_ACC, 0, 100, 0 }, { "slide time", V_SLIDE, 0, 100, 0 },
    { "drive", V_DRIVE, 0, 100, 0 }, { "echo", V_ECHO, 0, 100, 0 }, { "sound", PRESET_V, 0, 15, SOUND_NAMES },
};
static const struct xeng_item BASS2_ITEMS[] = {
    { "tune", V_TUNE2, -12, 12, 0 }, { "wave", V_WAVE2, 0, 1, WAVES },
    { "cutoff", V_CUT2, 0, 100, 0 }, { "resonance", V_RESO2, 0, 100, 0 }, { "env mod", V_ENV2, 0, 100, 0 },
    { "decay", V_DECAY2, 0, 100, 0 }, { "accent", V_ACC2, 0, 100, 0 }, { "slide time", V_SLIDE2, 0, 100, 0 },
    { "drive", V_DRIVE2, 0, 100, 0 }, { "echo", V_ECHO2, 0, 100, 0 }, { "sound", V_SOUND2, 0, 15, SOUND_NAMES },
    { "transpose", V_TRANS2, -24, 24, 0 },
};
/* the first eight on the knobs: every drum's tune and length */
static const struct xeng_item DRUM_ITEMS[] = {
    { "kick tune", V_KTUNE, 0, 100, 0 }, { "kick length", V_KLEN, 0, 100, 0 },
    { "snare tune", V_STUNE, 0, 100, 0 }, { "snare len", V_SLEN, 0, 100, 0 }, { "snare tone", V_STONE, 0, 100, 0 },
    { "hat tone", V_HTONE, 0, 100, 0 }, { "hat length", V_HLEN, 0, 100, 0 }, { "hat dly", V_HDLY, 0, 100, 0 },
    { "kick mute", V_KMUTE, 0, 1, ONOFF }, { "snare mute", V_SMUTE, 0, 1, ONOFF }, { "hat mute", V_HMUTE, 0, 1, ONOFF },
};
static const struct xeng_item SEQ_ITEMS[] = {
    { "play", V_PLAY, 0, 1, PLAYS }, { "pattern", V_PAT, 0, 15, PATS }, { "tempo", V_BPM, 60, 200, 0 },
    { "swing", V_SWING, 0, 80, 0 }, { "transpose", V_TRANS, -24, 24, 0 }, { "2 transpose", V_TRANS2, -24, 24, 0 },
    { "rnd bass 1", V_RSYN, 0, 0, XENG_ACTION }, { "rnd bass 2", V_RSYN2, 0, 0, XENG_ACTION },
    { "rnd kick", V_RKICK, 0, 0, XENG_ACTION }, { "rnd snare", V_RSNARE, 0, 0, XENG_ACTION },
    { "rnd hats", V_RHAT, 0, 0, XENG_ACTION },
    { "save pattern", V_LSAVE, 0, 0, XENG_LSAVE }, { "load pattern", V_LLOAD, 0, 0, XENG_LLOAD },
};
static const struct xeng_item MIX_ITEMS[] = {
    { "bass1 level", V_LBASS, 0, 100, 0 }, { "bass2 level", V_LBASS2, 0, 100, 0 }, { "kick level", V_LKICK, 0, 100, 0 },
    { "snare level", V_LSNARE, 0, 100, 0 }, { "hat level", V_LHAT, 0, 100, 0 }, { "kick duck", V_DUCK, 0, 100, 0 },
    { "rev send", V_RSEND, 0, 100, 0 }, { "dly send", V_DSEND, 0, 100, 0 },
    { "bass1 mute", V_BMUTE, 0, 1, ONOFF }, { "bass2 mute", V_BMUTE2, 0, 1, ONOFF }, { "hat dly", V_HDLY, 0, 100, 0 },
};
/* faders 1..5: the levels, over the pads that mute the parts; 6: kick duck; 7, 8: the two cutoffs */
static const struct xeng_item FADERS[] = {
    { "bass1 level", V_LBASS, 0, 100, 0 }, { "bass2 level", V_LBASS2, 0, 100, 0 }, { "kick level", V_LKICK, 0, 100, 0 },
    { "snare level", V_LSNARE, 0, 100, 0 }, { "hat level", V_LHAT, 0, 100, 0 }, { "kick duck", V_DUCK, 0, 100, 0 },
    { "1 cutoff", V_CUT, 0, 100, 0 }, { "2 cutoff", V_CUT2, 0, 100, 0 },
};
/* the REVERB knobs: the sends, then what the pages' first eight rows leave out */
static const struct xeng_item REV_KNOBS[] = {
    { "rev send", V_RSEND, 0, 100, 0 }, { "dly send", V_DSEND, 0, 100, 0 }, { "1 drive", V_DRIVE, 0, 100, 0 },
    { "1 echo", V_ECHO, 0, 100, 0 }, { "2 drive", V_DRIVE2, 0, 100, 0 }, { "2 echo", V_ECHO2, 0, 100, 0 },
    { "snare tune", V_STUNE, 0, 100, 0 }, { "snare tone", V_STONE, 0, 100, 0 },
};

#if defined(__mcoldfire__) && !defined(XBENCH)
#include <stdio.h>
#include "kernel.h"
#include "uikit.h"

/* STEPS: the grid of the cursor's group (line 1, line 2, the drums).  jog = step, REW / FFWD = layer
 * (into the next group), REC = on / off, UNDO-REDO key / IO key = its value (pitch, level) up / down,
 * pads 1-8 = steps 1-8 or 9-16 (the cursor's half) on / off */
static int cur_step, cur_layer;
static const char *const LAYER_NAMES[LAYERS] = { "1 note", "1 acc", "1 slide", "1 oct", "2 note", "2 acc", "2 slide",
                                                 "2 oct", "kick", "snare", "hat" };
static const char *const NOTE_NAMES[13] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B", "C'" };

static int line_of(int layer) { return layer >= NOTE2 && layer <= OCT2; }
static int base_of(int layer) { return layer >= NOTE2 && layer <= OCT2 ? layer - NOTE2 : layer; }   /* NOTE.. or KICK.. */

static int has(int layer, const step_t *st)
{
    int b = line_of(layer);
    switch (base_of(layer)) {
    case NOTE:  return st->flags[b] & GATE;
    case ACC:   return st->flags[b] & ACCENT;
    case SLD:   return st->flags[b] & SLIDE;
    case OCT:   return st->octave[b];
    case KICK:  return st->kick;
    case SNARE: return st->snare;
    default:    return st->hat;
    }
}

static void toggle(int layer, int step)
{
    step_t *st = &pat[pattern][step];
    int b = line_of(layer);
    switch (base_of(layer)) {
    case NOTE:  st->flags[b] ^= GATE; break;
    case ACC:   st->flags[b] ^= ACCENT; break;
    case SLD:   st->flags[b] ^= SLIDE; break;
    case OCT:   st->octave[b] = st->octave[b] == 0 ? UP : st->octave[b] == UP ? DOWN : 0; break;
    case KICK:  st->kick = st->kick ? 0 : 2; break;
    case SNARE: st->snare = st->snare ? 0 : 2; break;
    default:    st->hat = st->hat ? 0 : 2;
    }
}

static void value(int d)                                     /* the cell's value: pitch or level */
{
    step_t *st = &pat[pattern][cur_step];
    int b = line_of(cur_layer);
    switch (base_of(cur_layer)) {
    case NOTE:  st->note[b] = (uint8_t)xclamp(st->note[b] + d, 0, 12); st->flags[b] |= GATE; break;
    case KICK:  st->kick = (uint8_t)xclamp(st->kick + d, 0, 3); break;
    case SNARE: st->snare = (uint8_t)xclamp(st->snare + d, 0, 3); break;
    case HAT:   st->hat = (uint8_t)xclamp(st->hat + d, 0, 3); break;
    default:    toggle(cur_layer, cur_step);
    }
}

static int level_of(int layer, const step_t *c)
{
    return layer == KICK ? c->kick : layer == SNARE ? c->snare : layer == HAT ? c->hat : 3;
}

static void steps_draw(void)                                 /* the group's rows, 8 px each, then the cell's line */
{
    int s, l, g0 = cur_layer < NOTE2 ? NOTE : cur_layer < KICK ? NOTE2 : KICK, g1 = g0 == KICK ? LAYERS : g0 + 4;
    const step_t *row = pat[pattern];
    const step_t *st = &row[cur_step];
    int b = line_of(cur_layer);
    char t[24];
    for (l = g0; l < g1; l++) {
        int y = 9 + (l - g0) * 8;
        for (s = 0; s < STEPS; s++) {
            int x = s * 8;
            const step_t *c = &row[s];
            if (has(l, c)) {
                int lv = level_of(l, c);
                gfx_fill(x + 1, y + 5 - lv, 6, 1 + lv, 1);
                if (base_of(l) == OCT) gfx_fill(x + 3, c->octave[line_of(l)] == UP ? y + 3 : y + 5, 2, 1, 0);
            } else gfx_pixel(x + 4, y + 4, 1);
        }
    }
    gfx_invert(cur_step * 8, 9 + (cur_layer - g0) * 8, 8, 8);
    snprintf(t, sizeof t, "%02d %-7s %-3s IO-UN+", cur_step + 1, LAYER_NAMES[cur_layer],
             base_of(cur_layer) == NOTE ? (st->flags[b] & GATE ? NOTE_NAMES[st->note[b]] : "-")
             : cur_layer == KICK ? (const char *[]){ "-", "lo", "mid", "hi" }[st->kick & 3]
             : cur_layer == SNARE ? (const char *[]){ "-", "gh", "mid", "hi" }[st->snare & 3]
             : cur_layer == HAT ? (const char *[]){ "-", "lo", "mid", "op" }[st->hat & 3]
             : base_of(cur_layer) == OCT ? (st->octave[b] == UP ? "up" : st->octave[b] == DOWN ? "dn" : "-")
             : has(cur_layer, st) ? "on" : "-");
    gfx_text(0, 48, t);
}

static int steps_event(const struct panel_event *e)
{
    if (e->type == EV_JOG && e->value) { cur_step = (cur_step + e->value + 16 * 4) & 15; return 0; }
    if (ui_pressed_rep(e, K_REW)) { cur_layer = (cur_layer + LAYERS - 1) % LAYERS; return 0; }
    if (ui_pressed_rep(e, K_FFWD)) { cur_layer = (cur_layer + 1) % LAYERS; return 0; }
    if (e->type == EV_PRESS && e->code == K_REC) { toggle(cur_layer, cur_step); return 1; }
    if (ui_pressed_rep(e, K_UNREDO)) { value(1); return 1; }
    if (ui_pressed_rep(e, K_IO)) { value(-1); return 1; }
    if (e->type == EV_PRESS && e->code >= K_REC1 && e->code <= K_REC8) {
        int s = (cur_step & 8) + (e->code - K_REC1);
        cur_step = s;
        toggle(cur_layer, s);
        return 1;
    }
    if (e->code >= K_REC1 && e->code <= K_REC8) return 1;   /* releases: nothing */
    return 0;
}

static void a2_status(char *b, int n)
{
    if (shown_pattern != pattern) { show_sound(); }          /* a queued pattern began */
    snprintf(b, (size_t)n, "pat %d %dbpm tr%+d %s", pattern + 1, V[V_BPM], transpose, playing ? "play" : "stop");
}

static void a2_draw(int y0, int y1)                         /* HOME: the two lines (2: the right half), the kicks */
{
    int s, b, h = y1 - y0;
    for (s = 0; s < STEPS; s++) {
        const step_t *st = &pat[pattern][s];
        int x = s * 8;
        for (b = 0; b < 2; b++)
            if (st->flags[b] & GATE) {
                int top = y0 + h - 2 - (st->note[b] + (st->octave[b] & UP ? 12 : 0) - (st->octave[b] & DOWN ? 12 : 0) + 12) * (h - 4) / 36;
                gfx_fill(x + 1 + 3 * b, top, 3, (st->flags[b] & ACCENT) ? 3 : 2, 1);
            }
        if (st->kick) gfx_fill(x + 1, y1 - 1, 2, 2, 1);
        if (st->snare) gfx_fill(x + 5, y1 - 1, 2, 2, 1);
    }
}
#define A2_UI a2_status, a2_draw
#define STEPS_PAGE { "STEPS", 0, 0, steps_draw, steps_event }
#else
#define A2_UI 0, 0
#define STEPS_PAGE { "STEPS", 0, 0, 0, 0 }
#endif

#define PAGE(t, it) { t, it, (int)(sizeof it / sizeof it[0]), 0, 0 }
static const struct xeng_page PAGES[] = {
    PAGE("BASS1", BASS1_ITEMS), PAGE("BASS2", BASS2_ITEMS), PAGE("DRUMS", DRUM_ITEMS), STEPS_PAGE,
    PAGE("SEQ", SEQ_ITEMS), PAGE("MIX", MIX_ITEMS),           /* METRO: SEQ; EQ: MIX */
};

const struct xeng xeng_acid2 = {
    "ACID2", PAGES, (int)(sizeof PAGES / sizeof PAGES[0]), SOUND_NAMES, 16, V, NV + 1,
    a2_init, xh_preset, xh_apply, xh_post, xh_render, a2_busy, a2_fx, A2_UI, a2_save, a2_load, 1, REV_KNOBS, 8, FADERS, 8,
    XENG_NO_FILTER, V_BPM + 1, line_save, line_load, a2_pad_leds,
};

#ifndef __mcoldfire__
/* host tests: a step of a pattern, as 9 bytes (note 1 2, flags 1 2, octave 1 2, kick, snare, hat); set: write it */
void acid2_test_step(int p, int s, uint8_t *b, int set)
{
    step_t *st = &pat[p & 15][s & 15];
    if (set) memcpy(st, b, sizeof *st);
    else memcpy(b, st, sizeof *st);
}
void acid2_test_random(uint32_t seed, int part) { a2_random(seed, part); }
void acid2_test_state(int32_t *o)                            /* host tests */
{
    o[0] = bass[0].hz; o[1] = bass[1].hz; o[2] = kick.amp; o[3] = snare.bamp; o[4] = snare.namp; o[5] = hat.amp;
    o[6] = bass[0].amp; o[7] = bass[1].amp; o[8] = seq.left;
}
#endif
