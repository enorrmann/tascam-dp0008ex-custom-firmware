/*
 * SOUNDBOX: the JT-4000 SDK's examples/soundbox in fixed point: an ambient
 * box that plays itself (notes from a scale near a home note), four voices
 * of two blended oscillator pairs, a digital filter, echo, grains an octave
 * up and reverb.  32 kHz through eng/xhost.c.
 *
 * The SDK's six scenes (a button each, two knobs) are six pages here; the
 * presets are its scales; the pads play and set the home note, as its
 * keyboard does.  PLAY starts / stops the generator.
 */
#include <string.h>
#include "xport.h"
#include "xeng.h"

#define VOICES 4
#define TAPE 8192
enum { TONE, MOTION, COLOUR, SHAPE, LIFE, SPACE, SCENES };

static const uint16_t SCALES[8] = { 0x4A9, 0x295, 0x6AD, 0xAD5, 0x5AD, 0x18D, 0x555, 0x081 };
static const char *const SCALE_NAMES[8] = { "MINOR PENT", "MAJOR PENT", "DORIAN", "LYDIAN", "MINOR", "HIRAJOSHI", "WHOLE TONE", "FIFTHS" };
static const uint8_t MORPH[4] = { XW_SINE, XW_TRIANGLE, XW_SAW, XW_SQUARE };
static const uint8_t KNOB0[SCENES][2] = { {40, 30}, {30, 25}, {80, 15}, {55, 70}, {40, 50}, {50, 70} };

enum { V_K0, V_GEN = 2 * SCENES, V_HOLD, NV };
static int16_t V[NV + 1];
#define PRESET_V NV
#define KN(s, i) xpct(V[V_K0 + 2 * (s) + (i)])

typedef struct {
    struct xd_osc a1, b1, a2, b2;
    struct xd_env env;
    int32_t note, level;                    /* Q24 */
    uint32_t age;
    int8_t key;
    uint8_t fast;                           /* the CPU guard's fast release */
} voice_t;

static voice_t voice[VOICES] XO_DATA;
static int32_t env_r;                       /* the release apply set (a guarded voice's back) */
static struct xd_env filter_env;
static struct xd_lfo lfo;
static struct xd_svf filter;
static struct xd_tape tape;
static struct xd_grains grains;
static struct xd_reverb reverb;
static int16_t tape_buf[TAPE];

static struct {
    int32_t blend, lfo_pitch, lfo_filter;   /* Q24 (semitones) */
    int32_t ratio2;                         /* Q30 */
    int32_t delay, feedback, delay_mix, grain_mix, reverb_mix;   /* delay Q16 samples, the rest Q24 */
    int32_t interval, chaos, range;         /* Q16 ms (0 = off), Q24, Q24 octaves */
    uint16_t scale;
    uint8_t home, hold;
} P = { .scale = 0x4A9, .home = 57 };
static uint32_t clk;
static volatile uint32_t note_count;
static volatile uint8_t note_last;

static uint32_t scale_inc(uint32_t v, int32_t r30)  /* v x r, r Q30 (1..2) */
{
    return v + (dsp_umulh(v, (uint32_t)(r30 - (1 << 30)) << 2));
}

static void sb_apply(void)
{
    int32_t w = mx(KN(TONE, 0), XF(2.999)), d = KN(TONE, 1), at = KN(SHAPE, 0), re = KN(SHAPE, 1);
    int shape = w >> 24, i;
    int32_t rel8 = (int32_t)xd_exp2u((XF(4.0) + mx(re, XF(9.3))) >> 8, 8);   /* 16 ms .. 10 s, Q8 */
    int32_t att8 = (int32_t)xd_exp2u(mx(at, XF(12.0)) >> 8, 8);
    int32_t density = KN(LIFE, 0), x = KN(SPACE, 0), y = KN(SPACE, 1), echo;
    for (i = 0; i < VOICES; i++) {
        voice[i].a1.wave = voice[i].a2.wave = MORPH[shape];
        voice[i].b1.wave = voice[i].b2.wave = MORPH[shape + 1];
        xd_env_set(&voice[i].env, att8, rel8, XF(0.7), rel8);
        env_r = voice[0].env.r;
    }
    xd_env_set(&filter_env, att8 / 64, rel8 / 64, XF(0.3), rel8 / 64);
    P.blend = w - shape * X1;
    P.ratio2 = (int32_t)xd_exp2u(mx(mx(d, d), XF(50.0 / 1200)) >> 8, 30);   /* up to 50 cents */
    lfo.inc = 64 * xd_hz_inc((int32_t)xd_exp2u(mx(KN(MOTION, 0), XF(8.0)) >> 8, 16) / 20);
    P.lfo_filter = KN(MOTION, 1) * 30;
    P.lfo_pitch = mx(mx(KN(MOTION, 1), KN(MOTION, 1)), XF(0.6));

    P.interval = !V[V_GEN] || density < XF(0.03) ? 0 : (int32_t)xd_exp2u(-mx(density, XF(6.0)) >> 8, 16) * 4000;
    P.chaos = KN(LIFE, 1);
    P.range = X1 + 3 * KN(LIFE, 1);
    P.hold = (uint8_t)V[V_HOLD];
    P.scale = SCALES[xclamp(V[PRESET_V], 0, 7)];

    echo = x < X1 / 2 ? 2 * x : X1;
    P.delay = mx(XF(0.18) + mx(XF(0.30), x), XF(16000.0 / 256));        /* 16 kHz samples, Q16 (16000 x 2^16 = 62.5 x 2^24) */
    P.feedback = XF(0.25) + mx(XF(0.6), echo);
    P.delay_mix = echo / 2;
    P.grain_mix = x > X1 / 2 ? mx(x - X1 / 2, XF(1.8)) : 0;
    grains.pitch = 2 << 16;
    grains.size = (int32_t)(16000 * 0.12 * 65536);
    grains.spread = 1500 << 16;
    reverb.decay = XF(0.4) + mx(XF(0.6), y);
    reverb.damp = XF(0.4);
    P.reverb_mix = mx(y, XF(1.2));
    xd_filter(m31(KN(COLOUR, 0), 1000 << 7), m31(KN(COLOUR, 1), 1000 << 7));
}

static void sb_preset(int n) { V[PRESET_V] = (int16_t)xclamp(n, 0, 7); sb_apply(); }

/* ---- voices (audio context) ---- */

/* the CPU guard (xeng.h): no more than xeng_cap voices sounding; the oldest
 * past it fades out fast (in flash: once a block) */
#define R_FAST C31(0.006)                            /* ~5 ms at 32 kHz */
__attribute__((noinline)) static void guard_voices(void)
{
    int v, n = 0, old;
    for (v = 0; v < VOICES; v++)
        if (voice[v].env.stage) {
            if (voice[v].fast) voice[v].env.r = R_FAST;   /* (apply sets them all) */
            else n++;
        }
    xeng_sounding = (uint8_t)n;
    while (n > xeng_cap) {
        old = -1;
        for (v = 0; v < VOICES; v++)
            if (voice[v].env.stage && !voice[v].fast && (old < 0 || voice[v].age < voice[old].age)) old = v;
        voice[old].fast = 1;
        voice[old].key = -1;
        voice[old].env.r = R_FAST;
        xd_env_gate(&voice[old].env, 0);
        n--;
    }
}

static void voice_on(int key, int velocity)
{
    int best = 0, i;
    int32_t score, best_score = 0x7fffffff;
    if (key < 0 || key > 127) return;
    for (i = 0; i < VOICES; i++) {
        voice_t *x = &voice[i];
        if (x->env.stage == 0) score = -1;
        else if (x->key < 0) score = x->env.level;
        else score = 0x60000000 + (int32_t)(x->age & 0x1fffffff);
        if (score < best_score) { best_score = score; best = i; }
    }
    voice[best].note = key * X1;
    voice[best].key = (int8_t)key;
    voice[best].level = XF(0.3) + mx(XF(0.7), velocity * (X1 / 127));
    voice[best].age = ++clk;
    if (voice[best].fast) { voice[best].fast = 0; voice[best].env.r = env_r; }
    xd_env_gate(&voice[best].env, 1);
    note_last = (uint8_t)key;
    note_count++;
}

static void voice_off(int key)
{
    int i;
    for (i = 0; i < VOICES; i++)
        if (voice[i].key == key) { voice[i].key = -1; xd_env_gate(&voice[i].env, 0); }
}

static int32_t wait_ms = 600 << 16;
static struct { uint8_t key; int32_t left; } sounding[3];   /* Q16 ms */

static void generate(void)
{
    int i, degree, tries = 0, octave, key;
    for (i = 0; i < 3; i++)
        if (sounding[i].left > 0 && (sounding[i].left -= 2 << 16) <= 0 && !P.hold) voice_off(sounding[i].key);
    if (P.interval <= 0 || (wait_ms -= 2 << 16) > 0) return;
    wait_ms = mx(P.interval, X1 + mx(mx(P.chaos, XF(0.9)), xd_rand()));
    do degree = mx(xd_rand() + X1, XF(5.999)) >> 24; while (!(P.scale >> degree & 1) && ++tries < 40);
    octave = mx((xd_rand() + X1) / 2, P.range) >> 24;
    key = P.home - 12 + degree + 12 * octave;
    for (i = 0; i < 3; i++) {
        if (sounding[i].left > 0) continue;
        sounding[i].key = (uint8_t)key;
        sounding[i].left = (120 << 16) + mx(500 << 16, xd_rand() + X1);
        voice_on(key, 50 + (mx(XF(35.0), xd_rand() + X1) >> 24));
        break;
    }
}

static void sb_fx(struct xeng_fx *o)
{
    o->mod = "sbgrains";                    /* revdly + the grain cloud (dspfx/sbgrains.c) */
    o->rd = 1;
    o->serial = 1;
    o->rev_size = xh_rev_size(reverb.decay);
    o->rev_damp = 40;
    o->dly_ms = xh_ms16(P.delay);
    o->dly_fb = xh_pct(P.feedback);
    o->dly_damp = 45;
}

static int32_t fx(int32_t in)
{
    static int32_t delay, tone;
    int32_t d, wet;
    delay += m31(P.delay - delay, C31(0.0004));
    d = xd_tape_read(&tape, delay);
    tone += mx(d - tone, XF(0.55));
    xd_tape_write(&tape, in + mx(tone, P.feedback));
    wet = mx(d, P.delay_mix);
    if (P.grain_mix > 0) wet += mx(xd_grains_next(&grains, &tape), P.grain_mix);
    return wet + mx(xd_reverb_next(&reverb, in + wet), P.reverb_mix);
}

static int32_t wet_now, wet_prev, half;
static int phase;
static int32_t sum[64], amp[64], wa[64], wb[64];

static void render(int16_t *out, int n)
{
    int32_t mod, e;
    int v, i, any = 0;
    generate();
    guard_voices();
    if (!xh_int_fx) {                       /* the DSP's "sbgrains": its reverb, delay and the grains (the third send) */
        xh_fx_send(P.reverb_mix, P.delay_mix);
        xh_fx_aux(P.grain_mix);
    }
    mod = xd_lfo_next(&lfo);
    for (v = 0; v < VOICES; v++) {
        voice_t *x = &voice[v];
        uint32_t inc = xd_note_inc(x->note + mx(mod, P.lfo_pitch));
        if (x->key >= 0) any = 1;
        x->a1.inc = x->b1.inc = inc;
        x->a2.inc = x->b2.inc = scale_inc(inc, P.ratio2);
    }
    if (any && filter_env.stage != 1 && filter_env.stage != 2) xd_env_gate(&filter_env, 1);
    if (!any) xd_env_gate(&filter_env, 0);
    e = xd_env_next(&filter_env);
    xd_svf_set(&filter, xd_note_hz(84 * X1 + 30 * e + mx(mod, P.lfo_filter)), XF(0.15));

    /* voice by voice, a block at a time (the oscillators stop where the
     * envelope ends, as the SDK's per-sample loop has them) */
    memset(sum, 0, sizeof sum);
    for (v = 0; v < VOICES; v++) {
        voice_t *x = &voice[v];
        int m = n;
        for (i = 0; i < n; i++) {
            amp[i] = xd_env_next(&x->env);
            if (!x->env.stage) { m = i; break; }
        }
        if (!m) continue;
        xd_osc_block(&x->a1, wa, m, 0);
        xd_osc_block(&x->a2, wa, m, 1);
        xd_osc_block(&x->b1, wb, m, 0);
        xd_osc_block(&x->b2, wb, m, 1);
        for (i = 0; i < m; i++) sum[i] += mx(mx(wa[i] + mx(wb[i] - wa[i], P.blend), amp[i]), x->level);
    }
    for (i = 0; i < n; i++) {
        int32_t s = sum[i], y;
        s = xd_svf_next(&filter, mx(s, XF(0.2)));
        if ((phase ^= 1)) {
            half = s;
            y = xd_softclip(s + (wet_prev + wet_now) / 2);
        } else {
            wet_prev = wet_now;
            wet_now = xh_int_fx ? fx((half + s) / 2) : 0;
            y = xd_softclip(s + wet_prev);
        }
        out[i] = (int16_t)m31(y, 30000 << 7);
    }
}

static void sb_key(int note, int vel)                      /* the SDK's keyboard: plays, and is the home note */
{
    if (vel) { voice_on(note, vel); P.home = (uint8_t)note; }
    else if (!P.hold) voice_off(note);
}

static void sb_stop(void)
{
    int k;
    for (k = 0; k < 128; k++) voice_off(k);
    memset(sounding, 0, sizeof sounding);
}

static void sb_control(int c, int v)
{
    (void)v;
    if (c == XC_PLAY) {                                    /* the generator on / off */
        V[V_GEN] = !V[V_GEN];
        P.interval = 0;
        if (V[V_GEN]) sb_apply();
    }
}

static void sb_reset(void)
{
    int s, i;
    memset(voice, 0, sizeof voice);
    for (i = 0; i < VOICES; i++) voice[i].key = -1;
    memset(&filter_env, 0, sizeof filter_env); memset(&lfo, 0, sizeof lfo); memset(&filter, 0, sizeof filter);
    memset(&grains, 0, sizeof grains); memset(&reverb, 0, sizeof reverb); memset(sounding, 0, sizeof sounding);
    xd_tape_init(&tape, tape_buf, TAPE);
    wait_ms = 600 << 16;
    wet_now = wet_prev = half = 0;
    phase = 0;
    clk = 0;
    P.home = 57;
    for (s = 0; s < SCENES; s++) { V[V_K0 + 2 * s] = KNOB0[s][0]; V[V_K0 + 2 * s + 1] = KNOB0[s][1]; }
    V[V_GEN] = 1;
    V[V_HOLD] = 0;
    sb_preset(0);
}

static const struct xsdk SDK = { sb_reset, sb_preset, sb_apply, sb_key, sb_stop, render, sb_control };
static void sb_init(uint32_t rate) { (void)rate; xh_start(&SDK); }
static int sb_busy(void) { return V[V_GEN]; }

/* ---- pages: the SDK's scenes ---- */
static const struct xeng_item TONE_I[] = { { "wave shape", V_K0 + 0, 0, 100, 0 }, { "detune", V_K0 + 1, 0, 100, 0 } };
static const struct xeng_item MOTION_I[] = { { "speed", V_K0 + 2, 0, 100, 0 }, { "depth", V_K0 + 3, 0, 100, 0 } };
static const struct xeng_item COLOUR_I[] = { { "cutoff", V_K0 + 4, 0, 100, 0 }, { "resonance", V_K0 + 5, 0, 100, 0 } };
static const struct xeng_item SHAPE_I[] = { { "attack", V_K0 + 6, 0, 100, 0 }, { "release", V_K0 + 7, 0, 100, 0 } };
static const struct xeng_item LIFE_I[] = {
    { "plays", V_GEN, 0, 1, X_ONOFF }, { "how often", V_K0 + 8, 0, 100, 0 }, { "wander", V_K0 + 9, 0, 100, 0 },
    { "scale", PRESET_V, 0, 7, SCALE_NAMES }, { "hold", V_HOLD, 0, 1, X_ONOFF },
};
static const struct xeng_item SPACE_I[] = { { "echo>shimmer", V_K0 + 10, 0, 100, 0 }, { "reverb", V_K0 + 11, 0, 100, 0 } };

#if XUI
#include <stdio.h>
#include "kernel.h"
static void sb_status(char *b, int n)
{
    static const char *const NOTE[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    snprintf(b, (size_t)n, "home %s%d %s%s", NOTE[P.home % 12], P.home / 12 - 1, V[V_GEN] ? "plays" : "", P.hold ? " hold" : "");
}

static void sb_draw(int y0, int y1)                        /* the scale's twelve boxes */
{
    int i;
    (void)y1;
    for (i = 0; i < 12; i++) {
        int x = i * 4;
        if (P.scale >> i & 1) gfx_fill(x, y0 + 2, 3, 3, 1);
        else gfx_pixel(x + 1, y0 + 3, 1);
    }
}
#define SB_UI sb_status, sb_draw
#else
#define SB_UI 0, 0
#endif

static const struct xeng_page PAGES[] = {
    XPAGE("TONE", TONE_I), XPAGE("MOTION", MOTION_I), XPAGE("COLOUR", COLOUR_I), XPAGE("SHAPE", SHAPE_I),
    XPAGE("LIFE", LIFE_I), XPAGE("SPACE", SPACE_I),
};

const struct xeng xeng_soundbox = {
    "SOUNDBOX", PAGES, XNPAGES(PAGES), SCALE_NAMES, 8, V, NV + 1,
    sb_init, xh_preset, xh_apply, xh_post, xh_render, sb_busy, sb_fx, SB_UI, 0, 0, 0,
};
