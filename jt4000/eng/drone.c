/*
 * DRONE: the JT-4000 SDK's examples/drone in fixed point: up to four notes
 * of 16 sine partials each, always sounding, shaped by 16 scenes it glides
 * between.  32 kHz through eng/xhost.c.
 *
 * Panel: the presets are the 16 scenes (the engine glides to the one chosen;
 * "store" (REC on its row, never a knob) keeps the sound in the scene shown).  The SDK's six knob pages are pages of
 * values; SHAPE is the touch keys' page: 16 columns (the partials, or the
 * chord's 16 notes, or the pulse's 16 steps) by layer: level, breathe,
 * beat, pulse, chord.  The pads set the root, as MIDI notes do in the SDK.
 */
#include <string.h>
#include "xport.h"

#define PN 16
#define VOICES 4
#define ROOT 35
#define TAPE 4096
#define SINE 512
enum { PARTIALS, MOTION, FILTER, WARP, CHORD, SPACE, KPAGES };

typedef struct {
    uint8_t level[PN];
    uint16_t breathe, beat, chord, steps;
    uint8_t knob[KPAGES][2];
    int8_t transpose;
} scene_t;

#define K(a, b) {a, b}
static const scene_t FACTORY[16] = {
    {{8, 6, 5, 4, 3, 3, 2, 2, 1, 1, 1, 0, 0, 0, 0, 0}, 0x3FC0, 0x0000, 0x4080, 0x0000,
     {K(110, 128), K(70, 130), K(170, 40), K(128, 0), K(60, 50), K(120, 70)}, 0},
    {{8, 0, 6, 0, 5, 0, 4, 0, 3, 0, 2, 0, 2, 0, 1, 0}, 0x2AA8, 0x0000, 0x4004, 0x0000,
     {K(140, 128), K(50, 160), K(150, 60), K(128, 0), K(90, 40), K(150, 90)}, 0},
    {{8, 5, 0, 6, 0, 4, 3, 0, 5, 0, 0, 3, 0, 2, 0, 2}, 0x1248, 0x5B25, 0x4000, 0x0000,
     {K(170, 128), K(40, 120), K(210, 30), K(215, 0), K(40, 30), K(200, 120)}, 12},
    {{8, 8, 0, 8, 0, 0, 0, 8, 0, 0, 0, 0, 0, 0, 0, 8}, 0x0101, 0x0000, 0x4480, 0x0000,
     {K(200, 128), K(90, 60), K(190, 20), K(128, 0), K(110, 20), K(90, 0)}, 0},
    {{0, 0, 0, 2, 0, 4, 0, 6, 7, 8, 6, 5, 4, 3, 2, 2}, 0x1FFF, 0x0550, 0x4081, 0x0000,
     {K(200, 128), K(120, 220), K(230, 30), K(128, 0), K(140, 90), K(210, 150)}, 0},
    {{8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8}, 0x0000, 0x0000, 0x4000, 0x8888,
     {K(150, 128), K(60, 80), K(70, 170), K(128, 150), K(180, 60), K(60, 110)}, -12},
    {{5, 5, 5, 5, 5, 5, 5, 5, 4, 4, 4, 3, 3, 2, 2, 1}, 0xFFFF, 0xFFFF, 0x6000, 0x0000,
     {K(120, 128), K(190, 200), K(140, 70), K(128, 20), K(255, 255), K(170, 100)}, 0},
    {{8, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, 0x0000, 0x0000, 0x4000, 0xA0A0,
     {K(128, 128), K(40, 40), K(110, 250), K(128, 0), K(20, 120), K(130, 160)}, 0},
    {{8, 5, 4, 2, 3, 1, 2, 0, 1, 0, 0, 0, 0, 0, 0, 0}, 0x7E00, 0x0000, 0x4880, 0x0000,
     {K(120, 128), K(30, 170), K(160, 50), K(128, 0), K(80, 110), K(190, 60)}, 0},
    {{4, 8, 0, 8, 0, 7, 0, 6, 0, 5, 0, 4, 0, 3, 0, 2}, 0x0554, 0x1110, 0x4000, 0x8080,
     {K(220, 200), K(150, 100), K(120, 120), K(128, 60), K(120, 40), K(80, 140)}, -5},
    {{6, 3, 2, 7, 8, 4, 1, 1, 2, 5, 4, 1, 0, 0, 0, 0}, 0x1E7C, 0x0000, 0x4880, 0x0000,
     {K(128, 128), K(80, 190), K(180, 30), K(128, 0), K(160, 130), K(200, 40)}, 7},
    {{8, 7, 6, 6, 5, 5, 4, 4, 3, 3, 2, 2, 2, 1, 1, 1}, 0x0F0F, 0xAAAA, 0x4000, 0x0000,
     {K(180, 128), K(100, 110), K(160, 90), K(40, 30), K(70, 60), K(150, 130)}, 0},
    {{8, 4, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, 0x4000, 0x0000, 0x4004, 0x0000,
     {K(60, 128), K(20, 90), K(90, 100), K(128, 40), K(30, 20), K(40, 0)}, -12},
    {{8, 6, 6, 4, 4, 3, 3, 2, 2, 2, 1, 1, 1, 1, 0, 0}, 0x0000, 0x0000, 0x4080, 0x9292,
     {K(160, 128), K(60, 60), K(60, 200), K(128, 90), K(100, 40), K(60, 180)}, 0},
    {{2, 3, 8, 2, 3, 8, 1, 2, 7, 1, 1, 6, 1, 0, 0, 4}, 0xFFFF, 0x2492, 0x4081, 0x0000,
     {K(190, 128), K(170, 180), K(220, 40), K(128, 0), K(200, 100), K(230, 170)}, 0},
    {{8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, 0x0000, 0x0000, 0x4000, 0x0000,
     {K(128, 128), K(60, 0), K(255, 0), K(128, 0), K(0, 0), K(0, 0)}, 12},
};
static const char *const SCENE_NAMES[16] = {
    "WARM FIFTH", "HOLLOW", "BELL", "ORGAN", "GLASS", "GROWL", "SWARM", "WHISTLE",
    "MINOR", "BUZZ", "CHOIR", "METAL", "SUB", "PULSE", "SHIMMER", "ONE SINE",
};
static scene_t scenes[16];

/* ---- values ---- */
enum {
    V_TILT, V_BAL, V_RATE, V_DEPTH, V_CUT, V_RES, V_STRETCH, V_FOLD, V_SPREAD, V_DRIFT, V_REVERB, V_ECHO,
    V_TRANS, V_GLIDE, V_PULSE, V_SOUND, V_STORE, NV
};
static int16_t V[NV + 1];
#define PRESET_V NV

/* ---- the live sound ---- */
static scene_t goal;
static int32_t level[PN];                    /* Q24 */
static int32_t knob[KPAGES][2];              /* Q24 */
static int32_t morph = C31(0.05);            /* Q31 */
static volatile uint8_t jump;                /* glide in one step (a scene at power on) */

static uint32_t inc[VOICES][PN];
static int32_t amp_goal[PN];                 /* Q31 */
static int32_t voice_goal[VOICES];           /* Q31 */
static volatile int32_t gain_goal, fold, echo_mix, echo_fb, reverb_mix;   /* Q24 */

static int16_t sine[SINE + 1];               /* Q15 */
static int16_t tape_buf[TAPE];
static struct xd_tape tape;
static struct xd_reverb reverb;

static int32_t fx(int32_t in)
{
    static int32_t tone;
    int32_t d = xd_tape_read(&tape, (TAPE - 40) << 16), wet;
    tone += (d - tone) / 2;
    xd_tape_write(&tape, in + mx(tone, echo_fb));
    wet = mx(d, echo_mix);
    return wet + mx(xd_reverb_next(&reverb, in + wet), reverb_mix);
}

/* ---- control: every 8 ms (every fourth block) ---- */
static const int32_t LOG2[PN] = {
    XF(0.0), XF(1.0), XF(1.585), XF(2.0), XF(2.3219), XF(2.585), XF(2.8074), XF(3.0),
    XF(3.1699), XF(3.3219), XF(3.4594), XF(3.585), XF(3.7004), XF(3.8074), XF(3.9069), XF(4.0),
};
static int8_t voice_key[VOICES];
static uint32_t breath_phase[PN];
static int32_t drift[VOICES], drift_goal[VOICES];     /* Q24 */
static int32_t pulse;                                 /* Q24 */
static int step_now;
static int32_t step_ms = 220 << 16, step_left;        /* Q16 */
static volatile uint8_t muted;

/* x (1 + e): e Q31, |e| < 1 */
static uint32_t scale(uint32_t v, int32_t e)
{
    uint32_t d = dsp_umulh(v, (uint32_t)(e < 0 ? -e : e) << 1);
    return e < 0 ? v - d : v + d;
}

static void control(void)
{
    int p, g, i, v, k, notes = 0;
    int32_t m = jump ? 0x7fffffff : morph, tilt, balance, rate, depth, power = 0, stretch, spread, wander;
    jump = 0;
    for (p = 0; p < PN; p++) level[p] += m31(goal.level[p] * (X1 / 8) - level[p], m);
    for (g = 0; g < KPAGES; g++)
        for (i = 0; i < 2; i++) knob[g][i] += m31(goal.knob[g][i] * (X1 / 255) - knob[g][i], m);

    for (v = 0; v < VOICES; v++)
        if (voice_key[v] >= 0 && !(goal.chord & (0x8000u >> voice_key[v]))) { voice_goal[v] = 0; voice_key[v] = -1; }
    for (k = 0; k < 16; k++) {
        int have = -1, spare = -1;
        if (!(goal.chord & (0x8000u >> k))) continue;
        for (v = 0; v < VOICES; v++) {
            if (voice_key[v] == k) have = v;
            if (voice_key[v] < 0 && spare < 0) spare = v;
        }
        if (have < 0 && spare >= 0) { voice_key[spare] = (int8_t)k; have = spare; }
        if (have >= 0) { voice_goal[have] = 0x7fffffff; notes++; }
    }

    tilt = 2 * (X1 - knob[PARTIALS][0]);
    balance = knob[PARTIALS][1];
    rate = XF(0.02) + mx(XF(1.2), mx(knob[MOTION][0], knob[MOTION][0]));
    depth = knob[MOTION][1];
    for (p = 0; p < PN; p++) {
        int32_t a = mx(level[p], (int32_t)xd_exp2u(-mx(LOG2[p], tilt) >> 8, 24));
        int32_t side = (p & 1) ? balance : X1 - balance;
        if (side < X1 / 2) a = mx(a, 2 * side);
        power += mx(a, a);
        if (goal.breathe >> (15 - p) & 1) {
            /* rate (0.6 + 0.11 ((7 p) % 9)) x 8 ms, of a turn */
            int32_t t = mx(rate, XF(0.6) + XF(0.11) * ((p * 7) % 9));
            breath_phase[p] += (uint32_t)mx(t, XF(0.008)) << 8;
            a = mx(a, X1 - mx(depth, X1 / 2 + xd_sin(breath_phase[p]) / 2));
        }
        amp_goal[p] = (a >= X1 ? X1 - 1 : a) << 7;
    }
    if (muted || power < 17 || !notes) gain_goal = 0;
    else gain_goal = xd_div(XF(0.28), xd_sqrt(power * notes), 24);

    stretch = X1 + mx(knob[WARP][0] - X1 / 2, XF(0.7));
    spread = mx(knob[CHORD][0], XF(0.006));
    wander = knob[CHORD][1];
    for (v = 0; v < VOICES; v++) {
        int32_t note;
        if (voice_key[v] < 0) continue;
        if (xd_rand() > XF(0.96)) drift_goal[v] = xd_rand();
        drift[v] += mx(drift_goal[v] - drift[v], XF(0.01));
        note = (ROOT + voice_key[v] + goal.transpose) * X1 + mx(mx(XF(0.35), wander), drift[v]);
        for (p = 0; p < PN; p++) {
            int32_t up = 12 * mx(LOG2[p], stretch);
            uint32_t f;
            int32_t e = mx(spread, (v + 1) * X1 / 2);                       /* Q24 */
            if (up >= 127 * X1 + XF(0.99) - note) { inc[v][p] = 0; continue; }   /* over ~13 kHz */
            f = xd_note_inc(note + up);
            if (p & 1) e = -e;
            f = scale(f, e * 128);
            if (goal.beat >> (15 - p) & 1) f = scale(f, (p & 1) ? -C31(0.004) : C31(0.004));
            inc[v][p] = f < 1879048192u ? f : 0;                             /* 14 kHz */
        }
    }

    step_left -= 8 << 16;
    if (step_left <= 0) {
        step_left += step_ms;
        if (step_left < 0) step_left = step_ms;
        step_now = (step_now + 1) & 15;
        if (goal.steps >> (15 - step_now) & 1) pulse = X1;
    }
    pulse = mx(pulse, XF(0.88));
    {
        int32_t cut = knob[FILTER][0] + mx(mx(pulse, X1 - knob[FILTER][0]), XF(0.7));
        xd_filter(m31(cut, 1000 << 7), m31(knob[FILTER][1], 1000 << 7));
    }
    fold = knob[WARP][1];
    reverb_mix = mx(knob[SPACE][0], XF(1.3));
    echo_mix = mx(knob[SPACE][1], XF(0.8));
    echo_fb = XF(0.25) + mx(XF(0.55), knob[SPACE][1]);
}

/* ---- render ---- */
static int32_t buf[64], amp[PN], voice_gain[VOICES], gain;   /* amp, voice_gain Q31; gain Q24 */
static int32_t wet_now, wet_prev, half;
static uint32_t phase[VOICES][PN], blocks;
static int alt;

static void render(int16_t *out, int n)
{
    int32_t amp_step[PN], gain_step, f, mixf;
    int i, v, p;
    if ((blocks++ & 3) == 0) {                                  /* the SDK calls it from its main loop */
        if (jump) control();
        control();
    }
    if (!xh_int_fx) xh_fx_send(reverb_mix, echo_mix);
    memset(buf, 0, sizeof buf);
#define PER_N(x) (n == 64 ? (x) / 64 : (x) / n)                 /* xhost's blocks: a shift, not a divide */
    for (p = 0; p < PN; p++) amp_step[p] = PER_N(m31(amp_goal[p] - amp[p], C31(0.25)));

    for (v = 0; v < VOICES; v++) {
        int32_t g0 = voice_gain[v], g1 = g0 + m31(voice_goal[v] - g0, C31(0.02));
        voice_gain[v] = g1;
        if (g0 < C31(1e-4) && g1 < C31(1e-4)) continue;
        for (p = 0; p < PN; p++) {
            uint32_t step = inc[v][p], ph = phase[v][p];
            int32_t a0 = amp[p], a1 = a0 + amp_step[p] * n, ag, dag;
            if (!step || (a0 < C31(1e-5) && amp_step[p] <= 0)) continue;
            /* a x g, both ramps: as one ramp of their product */
            ag = m31(a0, g0);
            dag = PER_N(m31(a1, g1) - ag);
            for (i = 0; i < n; i++) {
                uint32_t at = ph >> 23;
                int32_t s = sine[at] + (((sine[at + 1] - sine[at]) * (int32_t)((ph >> 8) & 0x7fff)) >> 15);
                buf[i] += (s * (ag >> 16)) >> 6;                                /* Q15 x Q15 -> Q24 */
                ag += dag;
                ph += step;
            }
            phase[v][p] = ph;
        }
    }
    for (p = 0; p < PN; p++) amp[p] += amp_step[p] * n;

    gain_step = PER_N(mx(gain_goal - gain, XF(0.05)));
    f = fold;
    mixf = f * 3 > X1 ? X1 : f * 3;
    for (i = 0; i < n; i++) {
        int32_t x = mx(buf[i], gain), y;
        gain += gain_step;
        if (f > XF(0.01)) {
            uint32_t ph = (uint32_t)mx(x, (X1 + 6 * f) / 4) << 8;                 /* its fraction, as a phase */
            x += mx(xd_sin(ph) - x, mixf);
        }
        if (!xh_int_fx) y = xd_softclip(x);                     /* the reverb / echo: the DSP's (xh_fx_send) */
        else if ((alt ^= 1)) {
            half = x;
            y = xd_softclip(x + (wet_prev + wet_now) / 2);
        } else {
            wet_prev = wet_now;
            wet_now = fx((half + x) / 2);
            y = xd_softclip(x + wet_prev);
        }
        out[i] = (int16_t)m31(y, 30000 << 7);
    }
}

static void dr_fx(struct xeng_fx *o)                  /* fx() above, on the DSP */
{
    o->serial = 1;
    o->rev_size = xh_rev_size(XF(0.86));
    o->rev_damp = 35;
    o->dly_ms = (TAPE - 40) / 16;
    o->dly_fb = xh_pct(echo_fb);
    o->dly_damp = 50;
}

/* ---- values <-> the scene ---- */
static void show(void)                                 /* goal -> values (UI) */
{
    int g, i;
    for (g = 0; g < KPAGES; g++)
        for (i = 0; i < 2; i++) V[V_TILT + 2 * g + i] = goal.knob[g][i];
    V[V_TRANS] = goal.transpose;
}

static void dr_apply(void)
{
    int g, i;
    for (g = 0; g < KPAGES; g++)
        for (i = 0; i < 2; i++) goal.knob[g][i] = (uint8_t)xclamp(V[V_TILT + 2 * g + i], 0, 255);
    goal.transpose = (int8_t)xclamp(V[V_TRANS], -24, 24);
    morph = (int32_t)xd_exp2u(-V[V_GLIDE] * 26214 - 65536, 31);             /* 0.5 x 2^(-0.4 v) */
    if (morph < C31(0.002)) morph = C31(0.002);
    step_ms = (int32_t)xd_exp2u(-V[V_PULSE] * 7864, 16) * 2000;            /* 2000 x 2^(-0.12 v) ms */
    if (step_ms < 40 << 16) step_ms = 40 << 16;
    muted = !V[V_SOUND];
    if (V[V_STORE]) {                                                       /* REC on "store": the sound into this scene */
        scenes[xclamp(V[PRESET_V], 0, 15)] = goal;
        V[V_STORE] = 0;
    }
}

static void dr_preset(int n)                           /* glide to scene n */
{
    if (n < 0 || n > 15) n = 0;
    goal = scenes[n];
    V[PRESET_V] = (int16_t)n;
    show();
    dr_apply();
}

static void dr_key(int note, int vel)                  /* the root, as the SDK's MIDI notes */
{
    if (!vel) return;
    goal.transpose = (int8_t)xclamp(note - (ROOT + 1), -24, 24);
    V[V_TRANS] = goal.transpose;
}

static void dr_stop(void) { muted = 1; V[V_SOUND] = 0; }
static void dr_control(int c, int v) { (void)v; if (c == XC_PLAY) { muted = !muted; V[V_SOUND] = !muted; } }

static void dr_reset(void)
{
    int i;
    for (i = 0; i <= SINE; i++) {
        int32_t s = xd_sin((uint32_t)i << 23);
        sine[i] = (int16_t)xclamp((s + 256) >> 9, -32767, 32767);
    }
    memcpy(scenes, FACTORY, sizeof scenes);
    memset(level, 0, sizeof level); memset(knob, 0, sizeof knob);
    memset(inc, 0, sizeof inc); memset(amp_goal, 0, sizeof amp_goal); memset(voice_goal, 0, sizeof voice_goal);
    memset(amp, 0, sizeof amp); memset(voice_gain, 0, sizeof voice_gain); memset(phase, 0, sizeof phase);
    memset(breath_phase, 0, sizeof breath_phase); memset(drift, 0, sizeof drift); memset(drift_goal, 0, sizeof drift_goal);
    memset(&reverb, 0, sizeof reverb);
    reverb.decay = XF(0.86);
    reverb.damp = XF(0.35);
    for (i = 0; i < VOICES; i++) voice_key[i] = -1;
    gain = gain_goal = 0;
    pulse = 0; step_now = 0; step_left = 0;
    wet_now = wet_prev = half = 0;
    alt = 0; blocks = 0;
    xd_tape_init(&tape, tape_buf, TAPE);
    V[V_GLIDE] = 8; V[V_PULSE] = 26; V[V_SOUND] = 1; V[V_STORE] = 0;
    dr_preset(0);
    jump = 1;
}

static const struct xsdk SDK = { dr_reset, dr_preset, dr_apply, dr_key, dr_stop, render, dr_control };
static void dr_init(uint32_t rate) { (void)rate; xh_start(&SDK); }
static int dr_busy(void) { return !muted; }

/* the scenes and the sound now: saved with the values */
/* "DSC2" + scenes + goal.  Older saves (no tag) are dropped: their scenes
 * could have been overwritten by the "store in" knob (fixed scenes back) */
static int dr_save(uint8_t *b, int max)
{
    if (max < (int)(4 + sizeof scenes + sizeof goal)) return 0;
    memcpy(b, "DSC2", 4);
    memcpy(b + 4, scenes, sizeof scenes);
    memcpy(b + 4 + sizeof scenes, &goal, sizeof goal);
    return (int)(4 + sizeof scenes + sizeof goal);
}

static void dr_load(const uint8_t *b, int n)
{
    if (n < (int)(4 + sizeof scenes + sizeof goal) || memcmp(b, "DSC2", 4)) return;
    memcpy(scenes, b + 4, sizeof scenes);
    memcpy(&goal, b + 4 + sizeof scenes, sizeof goal);
    jump = 1;
}

#ifndef __mcoldfire__
void drone_test_setup(void) { morph = C31(0.05); step_ms = 220 << 16; jump = 1; }   /* the SDK's start */
#endif

/* ---- pages ---- */
static const struct xeng_item SOUND_I[] = {
    { "scene", PRESET_V, 0, 15, SCENE_NAMES }, { "sound", V_SOUND, 0, 1, X_ONOFF }, { "transpose", V_TRANS, -24, 24, 0 },
    { "glide", V_GLIDE, 0, 20, 0 }, { "store", V_STORE, 0, 0, XENG_ACTION },
};
static const struct xeng_item TONE_I[] = {
    { "tilt", V_TILT, 0, 255, 0 }, { "odd/even", V_BAL, 0, 255, 0 }, { "stretch", V_STRETCH, 0, 255, 0 },
    { "fold", V_FOLD, 0, 255, 0 }, { "breath rate", V_RATE, 0, 255, 0 }, { "breath dep", V_DEPTH, 0, 255, 0 },
};
static const struct xeng_item FILT_I[] = {
    { "cutoff", V_CUT, 0, 255, 0 }, { "resonance", V_RES, 0, 255, 0 }, { "pulse speed", V_PULSE, 0, 47, 0 },
};
static const struct xeng_item SPACE_I[] = {
    { "spread", V_SPREAD, 0, 255, 0 }, { "drift", V_DRIFT, 0, 255, 0 }, { "reverb", V_REVERB, 0, 255, 0 },
    { "echo", V_ECHO, 0, 255, 0 },
};

#if XUI
#include <stdio.h>
#include "kernel.h"
#include "uikit.h"

/* SHAPE: jog = column, REW / FFWD = layer, REC = on / off,
 * UNDO-REDO / IO = level up / down, pads 1-8 = columns of the cursor's half */
enum { L_LEVEL, L_BREATHE, L_BEAT, L_PULSE, L_CHORD, LAYERS };
static int cur, layer;
static uint8_t remembered[PN] = { 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8 };

static uint16_t *mask(int l)
{
    return l == L_BREATHE ? &goal.breathe : l == L_BEAT ? &goal.beat : l == L_PULSE ? &goal.steps : &goal.chord;
}

static void toggle(int c)
{
    uint16_t b = (uint16_t)(0x8000u >> c);
    if (layer == L_LEVEL) {
        if (goal.level[c]) { remembered[c] = goal.level[c]; goal.level[c] = 0; }
        else goal.level[c] = remembered[c] ? remembered[c] : 8;
    } else if (layer == L_CHORD) {
        int count = 0, i;
        for (i = 0; i < 16; i++) count += goal.chord >> i & 1;
        if ((goal.chord & b) || count < VOICES) goal.chord ^= b;
    } else *mask(layer) ^= b;
}

static void shape_draw(void)
{
    int c, l;
    for (c = 0; c < PN; c++) {
        int x = c * 8, h = goal.level[c] * 3;
        if (h) gfx_fill(x + 1, 32 - h, 6, h, 1);
        else gfx_pixel(x + 4, 31, 1);
        for (l = 1; l < LAYERS; l++) {
            int y = 33 + (l - 1) * 6;
            if (*mask(l) & (0x8000u >> c)) gfx_fill(x + 2, y + 1, 4, 4, 1);
            else gfx_pixel(x + 4, y + 3, 1);
        }
    }
    if (layer == L_LEVEL) gfx_invert(cur * 8, 8, 8, 25);
    else gfx_invert(cur * 8, 33 + (layer - 1) * 6, 8, 6);
}

static int shape_event(const struct panel_event *e)
{
    if (e->type == EV_JOG && e->value) { cur = (cur + e->value + 64) & 15; return 0; }
    if (ui_pressed_rep(e, K_REW)) { layer = (layer + LAYERS - 1) % LAYERS; return 0; }
    if (ui_pressed_rep(e, K_FFWD)) { layer = (layer + 1) % LAYERS; return 0; }
    if (e->type == EV_PRESS && e->code == K_REC) { toggle(cur); return 1; }
    if (layer == L_LEVEL && ui_pressed_rep(e, K_UNREDO)) { goal.level[cur] = (uint8_t)xclamp(goal.level[cur] + 1, 0, 8); return 1; }
    if (layer == L_LEVEL && ui_pressed_rep(e, K_IO)) { goal.level[cur] = (uint8_t)xclamp(goal.level[cur] - 1, 0, 8); return 1; }
    if (e->code >= K_REC1 && e->code <= K_REC8) {
        if (e->type == EV_PRESS) { cur = (cur & 8) + (e->code - K_REC1); toggle(cur); }
        return 1;
    }
    return 0;
}

static void dr_status(char *b, int n)
{
    static const char *const NOTE[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    int r = ROOT + 1 + goal.transpose;
    snprintf(b, (size_t)n, "root %s%d %s", NOTE[r % 12], r / 12 - 1, muted ? "(silent)" : "");
}

#define DR_UI dr_status, 0
#define SHAPE_PAGE { "SHAPE", 0, 0, shape_draw, shape_event }
#else
#define DR_UI 0, 0
#define SHAPE_PAGE { "SHAPE", 0, 0, 0, 0 }
#endif

static const struct xeng_page PAGES[] = {
    XPAGE("SCENE", SOUND_I), SHAPE_PAGE, XPAGE("TONE", TONE_I), XPAGE("FILTER", FILT_I), XPAGE("SPACE", SPACE_I),
};

const struct xeng xeng_drone = {
    "DRONE", PAGES, XNPAGES(PAGES), SCENE_NAMES, 16, V, NV + 1,
    dr_init, xh_preset, xh_apply, xh_post, xh_render, dr_busy, dr_fx, DR_UI, dr_save, dr_load, 0,
};
