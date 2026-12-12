/*
 * WAVETABLE: the JT-4000 SDK's examples/wavetable in fixed point (4 voices,
 * 16 wavetables of 16 frames morphed, phase warp, a detuned second
 * oscillator, sub, LFO and envelope on the morph, arpeggiator, delay and
 * reverb), 32 kHz through eng/xhost.c.  The SDK's knob pages are pages of
 * values here; HOME draws the frame playing.
 */
#include <string.h>
#include "xport.h"
#include "xeng.h"
#include "../engines/sdk/examples/wavetable/tables.h"

#define VOICES 4
#define WAVE_N 128
#define BAND_N 64
#define TAPE_N 4096
#define HELD_MAX 8
enum { ARP_OFF, ARP_UP, ARP_DOWN, ARP_UPDOWN, ARP_RAND, ARP_MODES };

/* ---- values ---- */
enum {
    V_WT, V_MORPH, V_WARP, V_LWAVE, V_LRATE, V_LAMT, V_CUT, V_RES, V_EMORPH,
    V_ATK, V_REL, V_OCT, V_ARP, V_BPM, V_SUB, V_HOLD, V_DLY, V_REV, NV
};
static int16_t V[NV + 1];
#define PRESET_V NV

static const char *const PRESET_NAMES[] = { "HARM PAD", "FORMANT", "LIQMETAL", "DRAWBARS", "ROBOTWAR", "VC VOCAL", "VC BELL", "FM GRIT" };
#define PRESETS 8
/* the SDK's patches: wt, lfo wave, env morph, octave, arp, knobs x 100 */
static const struct { uint8_t wt, lfo; int8_t emorph, oct; uint8_t arp; uint8_t k[6][2]; } PRE[PRESETS] = {
    {0, 0, 5, 0, ARP_OFF, {{25, 20}, {22, 45}, {82, 15}, {42, 65}, {45, 35}, {32, 58}}},
    {5, 1, 7, 0, ARP_OFF, {{18, 12}, {30, 40}, {88, 22}, {12, 45}, {50, 25}, {28, 42}}},
    {7, 0, 8, 0, ARP_UP, {{15, 35}, {38, 30}, {90, 18}, {2, 35}, {52, 20}, {45, 48}}},
    {1, 0, 0, 0, ARP_OFF, {{42, 8}, {55, 12}, {85, 10}, {3, 25}, {45, 40}, {18, 35}}},
    {9, 2, 6, -1, ARP_UPDOWN, {{35, 45}, {48, 50}, {78, 35}, {2, 28}, {55, 55}, {38, 25}}},
    {14, 0, 4, 0, ARP_OFF, {{30, 18}, {18, 52}, {84, 14}, {48, 72}, {45, 30}, {35, 65}}},
    {15, 1, -6, 1, ARP_UP, {{75, 10}, {25, 20}, {94, 10}, {1, 58}, {40, 10}, {48, 62}}},
    {11, 3, 9, -1, ARP_OFF, {{20, 55}, {52, 35}, {72, 30}, {4, 32}, {50, 65}, {22, 30}}},
};

static int16_t wave_full[WT_FRAMES][WAVE_N];
static int16_t wave_band[WT_FRAMES][BAND_N];
static int built = -1;

typedef struct {
    uint32_t ph1, ph2, sub_ph, inc1, inc2, sub_inc;
    struct xd_env amp, menv;
    int32_t note, vel;                       /* Q24 */
    uint32_t age;
    int8_t key;
    uint8_t use_band;
    uint8_t fast;                            /* the CPU guard's fast release */
} voice_t;

static voice_t voice[VOICES] XO_DATA;
static int32_t amp_r;                       /* the release apply set (a guarded voice's back) */
static struct xd_lfo lfo;
static struct xd_tape tape;
static struct xd_reverb reverb;
static int16_t tape_buf[TAPE_N];

static struct {
    int32_t morph_base, lfo_morph, env_morph, sub_lvl, delay_fb, delay_mix, reverb_mix;   /* Q24 */
    uint32_t warp_m;                         /* phase */
    int32_t warp_inv_m, warp_inv_1m;         /* 0.5 / m Q28, 0.5 / (1 - m) Q30 */
    int32_t detune;                          /* Q30 */
    int32_t octave;                          /* Q24 semitones */
    uint32_t arp_step;
    uint8_t arp_mode, hold;
} P XO_DATA;

static uint32_t voice_clock, audio_samples;

static struct { uint8_t held[HELD_MAX], count; int8_t pos, dir, sounding; uint32_t next; } arp;

static int16_t clamp16(int32_t v) { return (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v); }

/* the SDK's build_wavetable, as written (integer) */
static void build_wavetable(int wt)
{
    static int32_t acc[WAVE_N];
    int f, h, i;
    for (f = 0; f < WT_FRAMES; f++) {
        const wt_frame_spec_t *sp = &WT_SPECS[wt][f];
        memset(acc, 0, sizeof acc);
        for (h = 0; h < WT_H_LO; h++) {
            int32_t c = sp->lo[h][0], s = sp->lo[h][1];
            int step = (h + 1) * 2, idx = 0;
            if (!c && !s) continue;
            for (i = 0; i < WAVE_N; i++) {
                int si = idx & 255, ci = (si + 64) & 255;
                acc[i] += c * WT_SIN256[ci] + s * WT_SIN256[si];
                idx += step;
            }
        }
        for (i = 0; i < BAND_N; i++) wave_band[f][i] = clamp16(acc[i * 2] >> 15);
        if (sp->hi_scale > 0) {
            int32_t sc = (int32_t)sp->hi_scale;
            for (h = 0; h < WT_H_HI; h++) {
                int32_t c = ((int32_t)sp->hi[h][0] * sc) / 127, s = ((int32_t)sp->hi[h][1] * sc) / 127;
                int step = (WT_H_LO + h + 1) * 2, idx = 0;
                if (!c && !s) continue;
                for (i = 0; i < WAVE_N; i++) {
                    int si = idx & 255, ci = (si + 64) & 255;
                    acc[i] += c * WT_SIN256[ci] + s * WT_SIN256[si];
                    idx += step;
                }
            }
        }
        for (i = 0; i < WAVE_N; i++) wave_full[f][i] = clamp16(acc[i] >> 15);
    }
    built = wt;
}

static int32_t ms8(int32_t x)                /* 2^(1 + 11 x) ms, Q8; x Q24 */
{
    return (int32_t)xd_exp2u(65536 + mx(11 * X1, x) / 256, 8);
}

static void wt_apply(void)
{
    int32_t warp = xpct(V[V_WARP]), atk = xpct(V[V_ATK]), rel = xpct(V[V_REL]);
    int32_t m = XF(0.5) - mx(XF(0.43), warp);                       /* Q24 */
    int32_t att8 = ms8(mx(atk, XF(0.85))), rel8 = ms8(mx(rel, XF(0.92)));
    int32_t dec8 = 80 * 256 + mx(rel8, XF(0.45));
    int32_t lfo_rate = xpct(V[V_LRATE]), dly = xpct(V[V_DLY]), rev = xpct(V[V_REV]);
    int i;
    if (built != V[V_WT]) build_wavetable(V[V_WT]);
    P.morph_base = xpct(V[V_MORPH]);
    P.warp_m = (uint32_t)m << 8;
    P.warp_inv_m = xd_div(X1 / 2, m, 28);
    P.warp_inv_1m = xd_div(X1 / 2, X1 - m, 30);
    /* 2^((0.06 + 0.24 warp) / 12 x 0.14) */
    P.detune = (int32_t)xd_exp2u(mx(XF(0.06) + mx(XF(0.24), warp), XF(0.14 / 12)) >> 8, 30);
    P.sub_lvl = mx(xpct(V[V_SUB]), XF(0.55));
    P.lfo_morph = xpct(V[V_LAMT]);
    P.env_morph = V[V_EMORPH] * (X1 / 10);
    P.octave = V[V_OCT] * 12 * X1;
    P.arp_mode = (uint8_t)V[V_ARP];
    P.hold = (uint8_t)V[V_HOLD];
    P.arp_step = (uint32_t)(32000 * 15 / V[V_BPM]);
    lfo.wave = (uint8_t)V[V_LWAVE];
    /* 0.05 x 2^(8.1 rate) Hz at 500 Hz */
    lfo.inc = 64 * xd_hz_inc((int32_t)xd_exp2u(mx(XF(8.1), lfo_rate) >> 8, 16) / 20);
    P.delay_fb = XF(0.25) + mx(XF(0.48), dly);
    P.delay_mix = mx(dly, XF(0.55));
    reverb.decay = XF(0.45) + mx(XF(0.52), rev);
    reverb.damp = XF(0.35);
    P.reverb_mix = mx(rev, XF(1.05));
    for (i = 0; i < VOICES; i++) {
        xd_env_set(&voice[i].amp, att8, dec8, XF(0.78), rel8);
        xd_env_set(&voice[i].menv, mx(att8, XF(0.7)) / 64, mx(dec8, XF(0.9)) / 64, XF(0.25), rel8 / 64);
    }
    amp_r = voice[0].amp.r;
    xd_filter(V[V_CUT] * 10, V[V_RES] * 10);
}

static void wt_preset(int n)
{
    int pg;
    static const uint8_t KN[6][2] = { {V_MORPH, V_WARP}, {V_LRATE, V_LAMT}, {V_CUT, V_RES}, {V_ATK, V_REL}, {V_BPM, V_SUB}, {V_DLY, V_REV} };
    if (n < 0 || n >= PRESETS) n = 0;
    V[V_WT] = PRE[n].wt;
    V[V_LWAVE] = PRE[n].lfo;
    V[V_EMORPH] = PRE[n].emorph;
    V[V_OCT] = PRE[n].oct;
    V[V_ARP] = PRE[n].arp;
    V[V_HOLD] = 0;
    for (pg = 0; pg < 6; pg++) {
        V[KN[pg][0]] = PRE[n].k[pg][0];
        V[KN[pg][1]] = PRE[n].k[pg][1];
    }
    V[V_BPM] = (int16_t)(60 + (PRE[n].k[4][0] * 120 + 50) / 100);   /* the knob as BPM */
    V[PRESET_V] = (int16_t)n;
    wt_apply();
}

/* ---- voices (audio context) ---- */

/* the CPU guard (xeng.h): no more than xeng_cap voices sounding; the oldest
 * past it fades out fast (in flash: once a block) */
#define R_FAST C31(0.006)                            /* ~5 ms at 32 kHz */
__attribute__((noinline)) static void guard_voices(void)
{
    int v, n = 0, old;
    for (v = 0; v < VOICES; v++)
        if (voice[v].amp.stage) {
            if (voice[v].fast) voice[v].amp.r = R_FAST;   /* (apply sets them all) */
            else n++;
        }
    xeng_sounding = (uint8_t)n;
    while (n > xeng_cap) {
        old = -1;
        for (v = 0; v < VOICES; v++)
            if (voice[v].amp.stage && !voice[v].fast && (old < 0 || voice[v].age < voice[old].age)) old = v;
        voice[old].fast = 1;
        voice[old].key = -1;
        voice[old].amp.r = R_FAST;
        xd_env_gate(&voice[old].amp, 0);
        n--;
    }
}

static void voice_on(int key, int velocity)
{
    int i, best = 0;
    int32_t best_score = 0x7fffffff;
    voice_t *v;
    if (key < 0 || key > 127) return;
    for (i = 0; i < VOICES; i++) {
        voice_t *x = &voice[i];
        int32_t score;
        if (x->key == key) { best = i; break; }
        if (x->amp.stage == 0) score = -1;
        else if (x->key < 0) score = x->amp.level;                    /* Q30, <= 1.2 */
        else score = 0x60000000 + (int32_t)(x->age & 0x1fffffff);
        if (score < best_score) { best_score = score; best = i; }
    }
    v = &voice[best];
    v->note = key * X1;
    v->key = (int8_t)key;
    v->vel = XF(0.35) + mx(XF(0.65), velocity * (X1 / 127));
    v->age = ++voice_clock;
    if (v->fast) { v->fast = 0; v->amp.r = amp_r; }
    v->ph2 = v->ph1 + (uint32_t)(0.27 * 4294967296.0);
    xd_env_gate(&v->amp, 1);
    xd_env_gate(&v->menv, 1);
}

static void voice_off(int key)
{
    int i;
    for (i = 0; i < VOICES; i++)
        if (voice[i].key == key) {
            voice[i].key = -1;
            xd_env_gate(&voice[i].amp, 0);
            xd_env_gate(&voice[i].menv, 0);
        }
}

static void all_off(void)
{
    int i;
    for (i = 0; i < VOICES; i++) {
        voice[i].key = -1;
        xd_env_gate(&voice[i].amp, 0);
        xd_env_gate(&voice[i].menv, 0);
    }
    arp.count = 0;
    arp.sounding = -1;
}

static void arp_add(int key)
{
    int i;
    for (i = 0; i < arp.count; i++) if (arp.held[i] == key) return;
    if (arp.count >= HELD_MAX) return;
    i = arp.count++;
    while (i > 0 && arp.held[i - 1] > key) { arp.held[i] = arp.held[i - 1]; i--; }
    arp.held[i] = (uint8_t)key;
    if (arp.count == 1) { arp.pos = 0; arp.dir = 1; arp.next = audio_samples; }
}

static void arp_remove(int key)
{
    int i, j;
    for (i = 0; i < arp.count; i++)
        if (arp.held[i] == key) {
            for (j = i; j + 1 < arp.count; j++) arp.held[j] = arp.held[j + 1];
            arp.count--;
            break;
        }
    if (arp.count == 0 && arp.sounding >= 0) { voice_off(arp.sounding); arp.sounding = -1; }
}

static void wt_key(int note, int vel)
{
    if (vel) {
        if (P.arp_mode == ARP_OFF) voice_on(note, vel);
        else arp_add(note);
    } else if (!P.hold) {
        if (P.arp_mode == ARP_OFF) voice_off(note);
        else arp_remove(note);
    }
}

static void arp_step(void)
{
    int idx, key;
    if (P.arp_mode == ARP_OFF || arp.count == 0) return;
    if ((int32_t)(audio_samples - arp.next) < 0) return;
    arp.next = audio_samples + P.arp_step;
    if (arp.sounding >= 0) voice_off(arp.sounding);
    if (arp.pos >= arp.count) arp.pos = (int8_t)(arp.count - 1);
    if (arp.pos < 0) arp.pos = 0;
    idx = arp.pos;
    if (P.arp_mode == ARP_RAND) {
        idx = (int)(((xd_rand() + X1) / 2) * arp.count >> 24);
        if (idx >= arp.count) idx = arp.count - 1;
    }
    key = arp.held[idx];
    voice_on(key, 108);
    arp.sounding = (int8_t)key;
    if (arp.count > 1) switch (P.arp_mode) {
        case ARP_UP: arp.pos = (int8_t)((arp.pos + 1) % arp.count); break;
        case ARP_DOWN: arp.pos = (int8_t)((arp.pos + arp.count - 1) % arp.count); break;
        case ARP_UPDOWN:
            arp.pos += arp.dir;
            if (arp.pos >= arp.count - 1) { arp.pos = (int8_t)(arp.count - 1); arp.dir = -1; }
            else if (arp.pos <= 0) { arp.pos = 0; arp.dir = 1; }
            break;
        }
}

/* ---- render ---- */
XD_INLINE uint32_t warp(uint32_t ph)
{
    if (ph < P.warp_m) return (uint32_t)m31((int32_t)(ph >> 1), P.warp_inv_m) << 4;
    return 0x80000000u + ((uint32_t)m31((int32_t)((ph - P.warp_m) >> 1), P.warp_inv_1m) << 2);
}

/* the two frames at ph, morphed (ff Q15): int16 scale */
XD_INLINE int32_t wt_at(const int16_t *w0, const int16_t *w1, int32_t ff, uint32_t ph, int bits)
{
    uint32_t i0 = ph >> (32 - bits), i1 = (i0 + 1) & ((1u << bits) - 1);
    int32_t pf = (int32_t)((ph >> (17 - bits)) & 0x7fff);                 /* Q15: no overflow */
    int32_t a = w0[i0] + (((w0[i1] - w0[i0]) * pf) >> 15);
    int32_t b = w1[i0] + (((w1[i1] - w1[i0]) * pf) >> 15);
    return a + (((b - a) * ff) >> 15);
}

static int32_t fx_next(int32_t in)
{
    static int32_t tone;
    int32_t d = xd_tape_read(&tape, (int32_t)(0.19 * 16000 * 65536)), wet;
    tone += (d - tone) / 2;
    xd_tape_write(&tape, in + mx(tone, P.delay_fb));
    wet = mx(d, P.delay_mix);
    return wet + mx(xd_reverb_next(&reverb, in + wet / 2), P.reverb_mix);
}

static int32_t wet_now, wet_prev, half;
static int alt;

static void wt_fx(struct xeng_fx *o)                /* the reverb / delay, on the DSP */
{
    o->serial = 1;
    o->rev_size = xh_rev_size(reverb.decay);
    o->rev_damp = 35;
    o->dly_ms = 190;
    o->dly_fb = xh_pct(P.delay_fb);
    o->dly_damp = 50;
}

static void render(int16_t *out, int n)
{
    int32_t lfo_val, max_menv = 0, max_aenv = 0, morph, pos, ff;
    int i, v, f0;
    const int16_t *wf0, *wf1, *wb0, *wb1;
    int sub = P.sub_lvl > XF(0.01);

    arp_step();
    guard_voices();
    if (!xh_int_fx) xh_fx_send(P.reverb_mix, P.delay_mix);
    lfo_val = xd_lfo_next(&lfo);
    for (v = 0; v < VOICES; v++) {
        voice_t *x = &voice[v];
        int32_t me = xd_env_next(&x->menv);
        if (x->amp.stage) {
            int32_t note = x->note + P.octave;
            if (me > max_menv) max_menv = me;
            if (x->amp.level >> 6 > max_aenv) max_aenv = x->amp.level >> 6;
            x->inc1 = xd_note_inc(note);
            x->inc2 = (uint32_t)m31((int32_t)(x->inc1 >> 1), P.detune) << 2;
            x->sub_inc = x->inc1 >> 1;
            x->use_band = note >= (int32_t)(69.7699 * X1);              /* 460 Hz */
        }
    }
    morph = xclamp(P.morph_base + mx(mx(lfo_val, P.lfo_morph), XF(0.5)) + mx(max_menv, P.env_morph), 0, X1);
    pos = morph * (WT_FRAMES - 1);
    f0 = pos >> 24;
    if (f0 >= WT_FRAMES - 1) f0 = WT_FRAMES - 2;
    ff = (pos - f0 * X1) >> 9;
    wf0 = wave_full[f0]; wf1 = wave_full[f0 + 1];
    wb0 = wave_band[f0]; wb1 = wave_band[f0 + 1];

    for (i = 0; i < n; i++) {
        int32_t mix = 0, dry, y;
        for (v = 0; v < VOICES; v++) {
            voice_t *x = &voice[v];
            int32_t a = xd_env_next(&x->amp), s;
            uint32_t p1, p2;
            if (!x->amp.stage) continue;
            x->ph1 += x->inc1;
            x->ph2 += x->inc2;
            p1 = warp(x->ph1);
            p2 = warp(x->ph2);
            if (x->use_band) s = wt_at(wb0, wb1, ff, p1, 6) + ((wt_at(wb0, wb1, ff, p2, 6) * 21299) >> 15);
            else s = wt_at(wf0, wf1, ff, p1, 7) + ((wt_at(wf0, wf1, ff, p2, 7) * 21299) >> 15);
            s *= 512;                                                     /* / 32768, Q24 */
            if (sub) {
                x->sub_ph += x->sub_inc;
                s += mx(xd_sin(x->sub_ph), P.sub_lvl);
            }
            mix += mx(mx(s, a), x->vel);
        }
        dry = mx(mix, XF(0.34));
        if (!xh_int_fx) y = dry;                                /* the reverb / echo: the DSP's (xh_fx_send) */
        else if ((alt ^= 1)) {
            half = dry;
            y = dry + (wet_prev + wet_now) / 2;
        } else {
            wet_prev = wet_now;
            wet_now = fx_next((half + dry) / 2);
            y = dry + wet_prev;
        }
        y = xd_softclip(mx(y, XF(1.15)));
        out[i] = (int16_t)m31(y, 30000 << 7);
    }
    audio_samples += (uint32_t)n;
}

static void wt_reset(void)
{
    int i;
    memset(voice, 0, sizeof voice);
    for (i = 0; i < VOICES; i++) voice[i].key = -1;
    memset(&arp, 0, sizeof arp);
    arp.sounding = -1;
    memset(&lfo, 0, sizeof lfo);
    memset(&reverb, 0, sizeof reverb);
    xd_tape_init(&tape, tape_buf, TAPE_N);
    wet_now = wet_prev = half = 0;
    alt = 0;
    audio_samples = voice_clock = 0;
    wt_preset(0);
}

static void wt_stop(void) { all_off(); }

static const struct xsdk SDK = { wt_reset, wt_preset, wt_apply, wt_key, wt_stop, render, 0 };
static void wt_init(uint32_t rate) { (void)rate; built = -1; xh_start(&SDK); }   /* the tables: cleared with the engine's RAM */
static int wt_busy(void) { return 0; }

/* ---- pages ---- */
static const char *const WT_LIST[WT_COUNT] = { "HARMONIC", "DRAWBARS", "SINERIDR", "OCTAVIUS", "FILTSQR", "FORMANT", "THROATY", "LIQMETAL",
                                               "WATRFONE", "ROBOTWAR", "METLGURU", "FM GRIT", "VC WARM", "VC PULSE", "VC VOCAL", "VC BELL" };
static const char *const LFO_W[4] = { "sine", "triangle", "square", "random" };
static const char *const ARPS[ARP_MODES] = { "off", "up", "down", "up-down", "random" };

static const struct xeng_item OSC_I[] = {
    { "wavetable", V_WT, 0, 15, WT_LIST }, { "morph", V_MORPH, 0, 100, 0 }, { "phase warp", V_WARP, 0, 100, 0 },
    { "sub/detune", V_SUB, 0, 100, 0 }, { "octave", V_OCT, -2, 2, 0 },
};
static const struct xeng_item MOD_I[] = {
    { "lfo wave", V_LWAVE, 0, 3, LFO_W }, { "lfo rate", V_LRATE, 0, 100, 0 }, { "lfo>morph", V_LAMT, 0, 100, 0 },
    { "env>morph", V_EMORPH, -10, 10, 0 },
};
static const struct xeng_item AMP_I[] = {
    { "attack", V_ATK, 0, 100, 0 }, { "release", V_REL, 0, 100, 0 }, { "an. cutoff", V_CUT, 0, 100, 0 },
    { "an. reso", V_RES, 0, 100, 0 },
};
static const struct xeng_item ARP_I[] = {
    { "arp", V_ARP, 0, 4, ARPS }, { "arp bpm", V_BPM, 60, 180, 0 }, { "hold", V_HOLD, 0, 1, X_ONOFF },
};
static const struct xeng_item FX_I[] = { { "delay", V_DLY, 0, 100, 0 }, { "reverb", V_REV, 0, 100, 0 } };

#if XUI
#include <stdio.h>
#include "kernel.h"
static void wt_status(char *b, int n)
{
    snprintf(b, (size_t)n, "%-8s fr %2d %s", WT_LIST[V[V_WT]], (int)(P.morph_base * (WT_FRAMES - 1) >> 24) + 1, V[V_ARP] ? ARPS[V[V_ARP]] : "");
}

static void wt_draw(int y0, int y1)                  /* the frame the knob sets */
{
    int32_t w[64];
    int i, f = (int)(P.morph_base * (WT_FRAMES - 1) >> 24);
    if (f > WT_FRAMES - 1) f = WT_FRAMES - 1;
    for (i = 0; i < 64; i++) w[i] = wave_full[f][i * 2] * 512;
    xp_wave(0, y0, 100, y1 - y0 + 1, w, 64);
}
#define WT_UI wt_status, wt_draw
#else
#define WT_UI 0, 0
#endif

static const struct xeng_page PAGES[] = {
    XPAGE("OSC", OSC_I), XPAGE("MOD", MOD_I), XPAGE("AMP", AMP_I), XPAGE("ARP", ARP_I), XPAGE("FX", FX_I),
};

const struct xeng xeng_wavetable = {
    "WAVETABLE", PAGES, XNPAGES(PAGES), PRESET_NAMES, PRESETS, V, NV + 1,
    wt_init, xh_preset, xh_apply, xh_post, xh_render, wt_busy, wt_fx, WT_UI, 0, 0, 0,
};

#ifndef __mcoldfire__
void wavetable_test_arp(uint32_t step) { P.arp_step = step; }       /* host tests: the SDK's unrounded tempo */
#endif
#ifndef __mcoldfire__
void wavetable_test_voices(int *key, float *lvl, uint32_t *ph)
{
    int i;
    for (i = 0; i < VOICES; i++) { key[i] = voice[i].key; lvl[i] = voice[i].amp.level / 1073741824.0f; ph[i] = voice[i].ph1; }
}
#endif
