/*
 * CHOIR: the JT-4000 SDK's examples/choir in fixed point: frozen speech as a
 * pad.  An LPC word stops wherever the position says, and up to four voices
 * (two singers each) sing the mouth shape found there.  32 kHz through
 * eng/xhost.c.
 *
 * Presets are the 34 words; the SDK's six knob pages are pages of values;
 * the pads sing (as its MIDI notes).  HOLD on: notes keep sounding after the
 * pads let go, a new chord replaces them.  STOP: silence.  PLAY: hold on /
 * off, as its SELECT press.
 */
#include <string.h>
#include "xport.h"
#include "xlpc.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-const-variable"
#pragma GCC diagnostic ignored "-Wunused-variable"
#include "../engines/sdk/examples/choir/words.h"
#pragma GCC diagnostic pop

enum { WORD, MOTION, FILTER, SHAPE, CHOIR, SPACE, KPAGES };
#define VOICES 4
#define KEY_LOW 47
#define MAX_FRAMES 128
static const uint8_t KNOB0[KPAGES][2] = { {30, 50}, {25, 57}, {85, 10}, {45, 55}, {40, 35}, {55, 10} };

enum { V_K0, V_HOLD = 2 * KPAGES, NV };
static int16_t V[NV + 1];
#define PRESET_V NV
#define KN(p, i) xpct(V[V_K0 + 2 * (p) + (i)])
static const char *NAMES[WORD_COUNT];

/* ---- the sound ---- */
static struct {
    int32_t k[XL_ORDER], k_goal[XL_ORDER];               /* Q30 */
    int32_t level, level_goal, voiced, voiced_goal;      /* Q30 */
} tract;
static struct {
    int32_t note;                                        /* Q24; 0 = free */
    int32_t goal;                                        /* Q24: 1 while held */
    int32_t env, amp, carry;                             /* Q24 */
    uint32_t lfo, phase[2], inc[2];                      /* turns, Q31 */
    struct xl_lattice filter;
} voice[VOICES];
static int32_t ratio = X1, spread, vibrato, breath, attack = C31(0.1), release = C31(0.02), reverb_mix;   /* Q24 / Q31 */
static struct xd_reverb reverb;

static int32_t tick(void)                                /* Q26 */
{
    int32_t sung, sum = 0;
    int i, v, s;
    for (i = 0; i < XL_ORDER; i++) tract.k[i] += m31((tract.k_goal[i] >> 1) - (tract.k[i] >> 1), C31(0.03)) * 2;
    tract.level += m31(tract.level_goal - tract.level, C31(0.03));
    tract.voiced += m31(tract.voiced_goal - tract.voiced, C31(0.03));
    sung = mx(tract.voiced, X1 - breath);                /* Q30 */
    for (v = 0; v < VOICES; v++) {
        int32_t e, x;
        if (voice[v].env < XF(1e-4)) continue;
        e = voice[v].carry;
        voice[v].carry = 0;
        for (s = 0; s < 2; s++) {
            uint32_t ph = voice[v].phase[s] + voice[v].inc[s];
            voice[v].phase[s] = ph & 0x7fffffffu;
            if (ph & 0x80000000u) {
                int32_t late = xd_div((int32_t)voice[v].phase[s], (int32_t)voice[v].inc[s], 24);
                e += mx(voice[v].amp, late);
                voice[v].carry += voice[v].amp - mx(voice[v].amp, late);
            }
        }
        x = m31(e, sung) * 2 + m31(mx(XF(1.732), xd_rand()), (1 << 30) - sung) * 2;   /* Q24 */
        x = m31(x, tract.level) * 8;                                                     /* Q26 */
        sum += mx(xl_lattice_next(&voice[v].filter, tract.k, x), voice[v].env);
    }
    return sum;
}

/* ---- the word ---- */
static const uint8_t *word_data;
static int frames;
static int32_t loudest;                                  /* Q30 */
static uint8_t line_level[MAX_FRAMES];

static void choose(int w)
{
    int32_t k[XL_ORDER], level;
    int voiced, i;
    word_data = &WORD_DATA[WORD_AT[w]];
    frames = xl_frames(word_data);
    if (frames > MAX_FRAMES) frames = MAX_FRAMES;
    loudest = 1074;                                      /* 1e-6 */
    for (i = 0; i < frames; i++) {
        xl_frame(word_data, i, k, &level, &voiced);
        if (level > loudest) loudest = level;
    }
    for (i = 0; i < frames; i++) {
        xl_frame(word_data, i, k, &level, &voiced);
        line_level[i] = (uint8_t)(((6 * (xd_sqrtq(xd_div(level, loudest, 30), 30) >> 6) + (1 << 23)) >> 24) | (voiced ? 0x80 : 0));
    }
}

static void aim(int32_t where)                           /* Q24, 0..1 */
{
    int32_t a[XL_ORDER], b[XL_ORDER], la, lb, f, t, fr, level;
    int va, vb, i, j;
    f = where * (frames - 1);
    i = f >> 24;
    if (i > frames - 2) i = frames - 2;
    if (i < 0) i = 0;
    fr = f - i * X1;
    t = fr > X1 ? X1 : fr;
    for (j = 0; j < XL_ORDER; j++) a[j] = b[j] = tract.k_goal[j];
    xl_frame(word_data, i, a, &la, &va);
    xl_frame(word_data, i + 1, b, &lb, &vb);
    if (la <= 0) t = X1;
    else if (lb <= 0) t = 0;
    for (j = 0; j < XL_ORDER; j++) tract.k_goal[j] = t >= X1 ? b[j] : a[j] + mx((b[j] >> 1) - (a[j] >> 1), t) * 2;
    level = la + mx(lb - la, fr);
    tract.level_goal = level > 0 ? xd_sqrtq(m31(level, loudest) * 2, 30) : 0;
    tract.voiced_goal = (va << 30) + mx((vb - va) << 30, t);
}

/* ---- notes ---- */
static void sing(const uint8_t *want, int count)
{
    int v, i;
    for (v = 0; v < VOICES; v++) {
        int keep = 0;
        for (i = 0; i < count; i++) keep |= voice[v].goal > 0 && (voice[v].note >> 24) == want[i];
        if (!keep) voice[v].goal = 0;
    }
    for (i = 0; i < count; i++) {
        int best = -1, have = 0;
        for (v = 0; v < VOICES; v++) {
            if (voice[v].goal > 0 && (voice[v].note >> 24) == want[i]) have = 1;
            if (voice[v].goal <= 0 && (best < 0 || voice[v].env < voice[best].env)) best = v;
        }
        if (!have && best >= 0) { voice[best].note = want[i] * X1; voice[best].goal = X1; }
    }
}

/* ---- control: the SDK's main loop, every 8 ms ---- */
static int32_t pos, wander, wander_goal;                 /* Q24 */
static uint16_t latched;                                 /* key bits (the chord at power on) */
static uint8_t hold = 1, midi[VOICES], midi_latched[VOICES], last[VOICES];
static int midi_n, midi_latched_n, last_n;
static int16_t pos_v = -1;

static void control(void)
{
    int32_t travel = KN(MOTION, 1) - X1 / 2, speed = 0, where, a;
    uint8_t want[VOICES];
    int count = 0, k, i;
    if (travel > XF(0.06) || travel < -XF(0.06)) {
        a = xabs(travel) - XF(0.06);
        speed = mx(XF(0.033), xd_exp2(mx(a, XF(13.5))));
        if (travel < 0) speed = -speed;
    }
    pos += mx(speed, XF(0.008));
    if (pos > X1) pos -= X1;
    if (pos < 0) pos += X1;
    if (xd_rand() > XF(0.9)) wander_goal = xd_rand();
    wander += mx(wander_goal - wander, XF(0.02));
    where = xclamp(pos + mx(mx(wander, KN(MOTION, 0)), XF(0.2)), 0, X1);
    aim(where);

    ratio = xd_exp2(mx(KN(WORD, 1) - X1 / 2, XF(1.2)));
    spread = KN(CHOIR, 0);
    vibrato = KN(CHOIR, 1);
    reverb_mix = mx(KN(SPACE, 0), XF(1.3));
    breath = KN(SPACE, 1);
    a = KN(SHAPE, 0);
    attack = xd_div(XF(0.002), XF(0.003) + mx(XF(1.2), mx(a, a)), 31);
    a = KN(SHAPE, 1);
    release = xd_div(XF(0.002), XF(0.01) + mx(XF(2.5), mx(a, a)), 31);
    xd_filter(m31(KN(FILTER, 0), 1000 << 7), m31(KN(FILTER, 1), 1000 << 7));

    for (k = 0; k < 16 && count < VOICES; k++)
        if ((hold ? latched : 0) & (0x8000u >> k)) want[count++] = (uint8_t)(KEY_LOW + k);
    for (i = 0; i < (hold ? midi_latched_n : midi_n) && count < VOICES; i++) want[count++] = hold ? midi_latched[i] : midi[i];
    sing(want, count);
}

static int32_t cur, prev, acc, wet_now, wet_prev, half, dc_in, dc_out;   /* Q26 (cur ... dc), Q24 */
static uint32_t blocks;
static int alt;

static void ch_fx(struct xeng_fx *o)                /* the reverb / delay, on the DSP */
{
    o->rev_size = xh_rev_size(XF(0.88));
    o->rev_damp = 40;
}

static void render(int16_t *out, int n)
{
    int32_t step;
    int v, s, i;
    if ((blocks++ & 3) == 0) control();
    if (!xh_int_fx) xh_fx_send(reverb_mix, 0);
    step = ratio / 4;
    for (v = 0; v < VOICES; v++) {
        int32_t goal = voice[v].goal, hz16;
        uint32_t base;
        voice[v].env += m31(goal - voice[v].env, goal > voice[v].env ? attack : release);
        voice[v].lfo += 64 * xd_hz_inc(301466 + 29491 * v);              /* 4.6 + 0.45 v Hz, a block */
        hz16 = xd_note_hz(voice[v].note + mx(vibrato / 2, xd_sin(voice[v].lfo)));
        base = (uint32_t)xd_div(hz16, mx(8000 << 16, ratio), 31);
        for (s = 0; s < 2; s++) {
            uint32_t d = dsp_umulh(base, (uint32_t)mx(spread, XF(0.012)) << 8), inc = s ? base + d : base - d;
            voice[v].inc[s] = inc > (uint32_t)C31(0.45) ? (uint32_t)C31(0.45) : inc < (uint32_t)C31(0.002) ? (uint32_t)C31(0.002) : inc;
        }
        voice[v].amp = xd_sqrtq(xd_div(1 << 19, (int32_t)(voice[v].inc[0] >> 11), 20), 20) << 4;   /* sqrt(0.5 / inc) */
    }
    for (i = 0; i < n; i++) {
        int32_t raw, x, y;
        acc += step;
        if (acc >= X1) { acc -= X1; prev = cur; cur = tick(); }
        raw = prev + mx(cur - prev, acc);
        dc_out = raw - dc_in + m31(dc_out, C31(0.996));
        dc_in = raw;
        x = mx(dc_out, XF(1.1)) >> 2;                    /* Q24 */
        if (!xh_int_fx) y = xd_softclip(x);                     /* the reverb / echo: the DSP's (xh_fx_send) */
        else if ((alt ^= 1)) {
            half = x;
            y = xd_softclip(x + (wet_prev + wet_now) / 2);
        } else {
            wet_prev = wet_now;
            wet_now = mx(xd_reverb_next(&reverb, (half + x) / 2), reverb_mix);
            y = xd_softclip(x + wet_prev);
        }
        out[i] = (int16_t)m31(y, 30000 << 7);
    }
}

/* ---- the host's calls ---- */
static void ch_apply(void)
{
    if (V[V_K0] != pos_v) { pos_v = V[V_K0]; pos = KN(WORD, 0); }   /* the position: exactly there */
    if (!V[V_HOLD] && hold) { latched = 0; midi_latched_n = 0; }
    else if (V[V_HOLD] && !hold && !midi_n && last_n) {             /* on again: the last chord back */
        memcpy(midi_latched, last, sizeof last);
        midi_latched_n = last_n;
    }
    hold = (uint8_t)V[V_HOLD];
}

static void ch_preset(int n)
{
    V[PRESET_V] = (int16_t)xclamp(n, 0, WORD_COUNT - 1);
    choose(V[PRESET_V]);
}

static void ch_key(int note, int vel)                   /* the SDK's MIDI notes */
{
    int i;
    if (vel) {
        if (!midi_n) { midi_latched_n = 0; latched = 0; }
        if (midi_n < VOICES) midi[midi_n++] = (uint8_t)note;
        if (midi_latched_n < VOICES) midi_latched[midi_latched_n++] = (uint8_t)note;
        memcpy(last, midi_latched, sizeof last);
        last_n = midi_latched_n;
    } else
        for (i = 0; i < midi_n; i++)
            if (midi[i] == note) { midi[i] = midi[--midi_n]; break; }
}

static void ch_stop(void) { latched = 0; midi_latched_n = 0; midi_n = 0; }

static void ch_control(int c, int v)
{
    (void)v;
    if (c == XC_PLAY) { V[V_HOLD] = !V[V_HOLD]; ch_apply(); }
}

static void ch_reset(void)
{
    int i, p;
    for (i = 0; i < WORD_COUNT; i++) NAMES[i] = WORD_NAMES[i];
    memset(&tract, 0, sizeof tract);
    memset(voice, 0, sizeof voice);
    memset(&reverb, 0, sizeof reverb);
    reverb.decay = XF(0.88);
    reverb.damp = XF(0.4);
    for (p = 0; p < KPAGES; p++) { V[V_K0 + 2 * p] = KNOB0[p][0]; V[V_K0 + 2 * p + 1] = KNOB0[p][1]; }
    V[V_HOLD] = 1;
    hold = 1;
    latched = (uint16_t)((0x8000u >> 1) | (0x8000u >> 8) | (0x8000u >> 13));   /* C3, G3, C4 */
    midi_n = midi_latched_n = 0;
    last_n = 0;
    wander = wander_goal = 0;
    cur = prev = acc = wet_now = wet_prev = half = dc_in = dc_out = 0;
    blocks = 0;
    alt = 0;
    ratio = X1;
    pos_v = V[V_K0];
    pos = KN(WORD, 0);
    ch_preset(4);                                       /* ALLELUIA */
    aim(pos);
    memcpy(tract.k, tract.k_goal, sizeof tract.k);
}

static const struct xsdk SDK = { ch_reset, ch_preset, ch_apply, ch_key, ch_stop, render, ch_control };
static void ch_init(uint32_t rate) { (void)rate; xh_start(&SDK); }
static int ch_busy(void) { return 1; }

static const struct xeng_item WORD_I[] = {
    { "word", PRESET_V, 0, WORD_COUNT - 1, NAMES }, { "position", V_K0 + 0, 0, 100, 0 }, { "mouth size", V_K0 + 1, 0, 100, 0 },
    { "hold", V_HOLD, 0, 1, X_ONOFF },
};
static const struct xeng_item MOTION_I[] = { { "drift", V_K0 + 2, 0, 100, 0 }, { "travel", V_K0 + 3, 0, 100, 0 } };
static const struct xeng_item FILTER_I[] = { { "cutoff", V_K0 + 4, 0, 100, 0 }, { "resonance", V_K0 + 5, 0, 100, 0 } };
static const struct xeng_item SHAPE_I[] = { { "attack", V_K0 + 6, 0, 100, 0 }, { "release", V_K0 + 7, 0, 100, 0 } };
static const struct xeng_item CHOIR_I[] = { { "spread", V_K0 + 8, 0, 100, 0 }, { "vibrato", V_K0 + 9, 0, 100, 0 } };
static const struct xeng_item SPACE_I[] = { { "reverb", V_K0 + 10, 0, 100, 0 }, { "breath", V_K0 + 11, 0, 100, 0 } };

#if XUI
#include <stdio.h>
#include "kernel.h"
static void ch_status(char *b, int n)
{
    int v, c = 0;
    for (v = 0; v < VOICES; v++) c += voice[v].goal > 0;
    snprintf(b, (size_t)n, "%d voice%s %s", c, c == 1 ? "" : "s", hold ? "hold" : "");
}

static void ch_draw(int y0, int y1)                     /* the word: loudness per frame */
{
    int i, h = y1 - y0 + 1, x;
    for (i = 0; i < frames; i++) {
        int lv = line_level[i] & 0x7f, bar = lv * (h - 2) / 6;
        x = i * 128 / frames;
        if (bar) {
            if (line_level[i] & 0x80) gfx_fill(x, y1 - bar, 1, bar, 1);
            else gfx_pixel(x, y1 - bar, 1);
        }
    }
}
#define CH_UI ch_status, ch_draw
#else
#define CH_UI 0, 0
#endif

static const struct xeng_page PAGES[] = {
    XPAGE("WORD", WORD_I), XPAGE("MOTION", MOTION_I), XPAGE("FILTER", FILTER_I), XPAGE("SHAPE", SHAPE_I),
    XPAGE("CHOIR", CHOIR_I), XPAGE("SPACE", SPACE_I),
};

const struct xeng xeng_choir = {
    "CHOIR", PAGES, XNPAGES(PAGES), NAMES, WORD_COUNT, V, NV + 1,
    ch_init, xh_preset, xh_apply, xh_post, xh_render, ch_busy, ch_fx, CH_UI, 0, 0, 0,
};
