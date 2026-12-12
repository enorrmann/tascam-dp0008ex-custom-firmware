/*
 * STRUM: the JT-4000 SDK's examples/strum (16 waveguide strings tuned to a
 * chord or a scale: harp, steel, koto, clav, e-bow, bell) in fixed point,
 * 32 kHz, through eng/xhost.c.  The sound follows the example's render.
 *
 * The panel: HOME's jog = the chord (the example's 8-chord wheel, around
 * the key); the pads pluck 8 of the strings (low or high half): pressed one
 * after another quickly they strum, faster = harder, as a swipe on the
 * example's keys.  PLAY: auto-strum on / off.  STOP: palm mute.  Pages:
 *   F1 CHORD   model, tuning, key, wheel / free chord, octave, pads' strings
 *   F2 STRING  brightness, buzz, decay, velocity, sustain, vibrato
 *   F3 STRUM   auto-strum, its pattern, tempo, spread, swing
 *   F4 SPACE   reverb, the analog filter following the strings, the sends
 */
#include <string.h>
#include "xport.h"

#define STRINGS 16
#define VOICES 8
#define WAVE_LEN 512
#define WAVE_MASK (WAVE_LEN - 1)
enum { MOD_HARP, MOD_STEEL, MOD_KOTO, MOD_CLAV, MOD_EBOW, MOD_BELL, MODELS };
enum { TUNE_CHORD, TUNE_PENTA, TUNE_HIRA, TUNE_LYDIAN, TUNE_FIFTH, TUNE_CHROM, TUNINGS };
enum { PAT_DOWN, PAT_UP, PAT_FOLK, PAT_ROLL, PAT_TREM, PAT_WALTZ, PATTERNS };
enum { Q_MAJ, Q_MIN, Q_MAJ7, Q_MIN7, Q_DOM7, Q_SUS2, Q_ADD9, Q_MIN9, QUALITIES };

static const char *const MODEL_NAME[MODELS] = { "harp", "steel", "koto", "clav", "e-bow", "bell" };
static const char *const TUNE_NAME[TUNINGS] = { "chord", "penta", "hira", "lydian", "fifth", "chrom" };
static const char *const PAT_NAME[PATTERNS] = { "down", "up", "folk", "roll", "trem", "waltz" };
static const char *const NOTE_NAME[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
static const char *const QUAL_NAME[QUALITIES] = { "", "m", "maj7", "m7", "7", "sus2", "add9", "m9" };
static const char *const QUAL_LONG[QUALITIES] = { "major", "minor", "maj7", "min7", "dom7", "sus2", "add9", "min9" };

static const uint8_t CHORD_TONES[QUALITIES][4] = {
    {0, 4, 7, 12}, {0, 3, 7, 12}, {0, 4, 7, 11}, {0, 3, 7, 10}, {0, 4, 7, 10}, {0, 2, 7, 12}, {0, 4, 7, 14}, {0, 3, 7, 14},
};
static const struct { int8_t offset; uint8_t qual; } WHEEL[8] = {
    {0, Q_MAJ7}, {2, Q_MIN7}, {4, Q_MIN7}, {5, Q_MAJ7}, {7, Q_DOM7}, {9, Q_MIN9}, {5, Q_ADD9}, {7, Q_SUS2},
};
static const uint8_t PENTA_MAJ[5] = {0, 2, 4, 7, 9};
static const uint8_t PENTA_MIN[5] = {0, 3, 5, 7, 10};
static const uint8_t HIRA_SCALE[5] = {0, 2, 3, 7, 8};
static const uint8_t LYD_SCALE[7] = {0, 2, 4, 6, 7, 9, 11};
static const uint8_t FIFTH_SCALE[4] = {0, 2, 7, 12};
/* {pick_bright, buzz_ring, decay, pick_pos, damp_base}, percent */
static const uint8_t MODEL_DEF[MODELS][5] = {
    {42, 0, 72, 36, 34}, {82, 8, 78, 14, 18}, {70, 72, 68, 22, 22}, {88, 35, 36, 10, 26}, {55, 45, 85, 32, 24}, {76, 78, 76, 26, 16},
};

/* ---- the values ---- */
enum {
    V_MODEL, V_TUNING, V_ROOT, V_FREE, V_FROOT, V_FQUAL, V_OCT, V_PADR,
    V_BRIGHT, V_BUZZ, V_DECAY, V_VELS, V_SUST, V_VRATE, V_VDEPTH,
    V_ARP, V_PAT, V_BPM, V_SPREAD, V_SWING,
    V_RMIX, V_RSIZE, V_ENVF, V_RSEND, V_DSEND, NV
};
static int16_t V[NV + 1];
#define PRESET_V NV                                         /* the chord of the wheel */
static char chord_names[8][10];
static const char *CHORD_NAMES[8];

/* ---- the strings ---- */
typedef struct {
    int32_t buf[WAVE_LEN];                                  /* Q24 */
    uint16_t w;
    int32_t note;                                           /* Q24 */
    int32_t lp_prev, ap_x, ap_y, dc_x, dc_y, pick_lp;       /* Q24 */
    uint32_t bell_ph, bell_inc, bow_ph, bow_inc;
    int32_t ap_c;                                           /* Q31 */
    int delay_i;
    int32_t bell_amp, excite_gain, energy;                  /* Q24 */
    int32_t pick_cut, damp, fb;                             /* Q31 */
    int32_t inv_total;                                      /* Q24: 1 / excite_total */
    uint16_t excite_left, excite_total, pick_off;
    uint32_t age;
    int8_t string_idx;
    uint8_t midi_note, active, held, muted, model;
} voice_t;

static voice_t voices[VOICES];
static struct xd_reverb reverb;
static struct xd_lfo vib_lfo;
static volatile uint32_t samples;
static volatile uint8_t string_note[STRINGS];
static volatile int32_t master_env;                          /* Q24 */
static volatile uint8_t arp_on;
static uint32_t voice_clock;
static uint32_t rng_state;                                   /* the example's fast_noise, its own (set by reset) */
static inline int32_t noise(void)                            /* -1..1, Q24 */
{
    uint32_t x = rng_state;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    rng_state = x;
    return (int32_t)x >> 7;
}

static struct {
    int32_t step_left, strum_gap;
    uint8_t step, sweep_pos, sweep_end, sweep_active, sweep_vel;
    int8_t sweep_dir;
} arp;

/* what render reads (the example's P), set by apply */
static volatile struct {
    int32_t bright, buzz, decay_sec, damp_base, pick_pos;    /* Q24 */
    int32_t vib_depth, rev_mix, swing, vel_sens;             /* Q24 */
    int32_t step_samples;                                    /* Q16 */
    int32_t strum_gap;                                       /* samples */
    uint8_t model, pattern, sustain_open;
} P;

/* 1 / (1 + u), u = 0..2 (Q24): 65 points, linear between them (the koto's bridge) */
static int32_t recip_tab[65];
static int32_t recip(int32_t u)                              /* Q24 */
{
    int32_t i, f;
    if (u <= 0) return X1;
    if (u >= 2 * X1) u = 2 * X1 - 1;
    i = u >> 19;                                             /* 32 a unit */
    f = (u & 0x7ffff) << 5;                                  /* Q24 */
    return recip_tab[i] + mx(recip_tab[i + 1] - recip_tab[i], f);
}

/* the string's loop for this pitch (Q24) and damping (Q24): the integer
 * delay and the allpass's fraction; the pitch, Hz Q16 */
static int32_t tune(voice_t *v, int32_t note, int32_t dm)
{
    int32_t hz16 = xd_note_hz(note), period, d, frac;
    int ni;
    period = xclamp((int32_t)dsp_udiv64(32000, 0, (uint32_t)hz16), 6 << 16, (WAVE_LEN - 4) << 16);   /* Q16 */
    v->damp = dm * 128;
    d = period - (dm >> 8);
    if (d < 3 << 16) d = 3 << 16;
    ni = xclamp((d - 0x8000) >> 16, 2, WAVE_LEN - 3);
    frac = d - (ni << 16);                                       /* 0.5 .. 1.5, Q16 */
    v->delay_i = ni;
    v->ap_c = xd_div(65536 - frac, 65536 + frac, 31);            /* Thiran, first order */
    return hz16;
}

static void pluck_voice(int s_idx, int midi_note, int velocity)
{
    int best = -1, i, total, poff;
    int32_t vel, hz16, period16, br, vs = P.vel_sens;
    voice_t *v;
    if (s_idx >= 0)
        for (i = 0; i < VOICES; i++)
            if (voices[i].active && voices[i].string_idx == s_idx) { best = i; break; }
    if (best < 0) {
        int32_t best_score = 0x7fffffff;
        for (i = 0; i < VOICES; i++) {
            voice_t *c = &voices[i];
            int32_t score;
            if (!c->active) score = -2 * X1;
            else if (c->muted) score = -X1 + c->energy;
            else score = c->energy + (int32_t)(c->age & 0xFFFFu) * 17;   /* + age x 1e-6 */
            if (score < best_score) { best_score = score; best = i; }
        }
    }
    v = &voices[best];
    vel = xd_div(velocity, 127, 24);
    vel = xclamp(mx(X1 - vs, XF(0.78)) + mx(vs, vel), XF(0.22), X1);
    hz16 = xd_note_hz(midi_note * X1);
    period16 = (int32_t)dsp_udiv64(32000, 0, (uint32_t)hz16);
    period16 = xclamp(period16, 6 << 16, (WAVE_LEN - 4) << 16);
    if (!v->active || v->midi_note != midi_note) {
        memset(v->buf, 0, sizeof v->buf);
        v->lp_prev = v->ap_x = v->ap_y = v->dc_x = v->dc_y = 0;
        v->pick_lp = 0;
        v->w = 0;
        v->bow_ph = 0;
    }
    v->note = midi_note * X1;
    v->midi_note = (uint8_t)midi_note;
    v->string_idx = (int8_t)s_idx;
    v->active = 1;
    v->held = 1;
    v->muted = 0;
    v->model = P.model;
    v->age = ++voice_clock;
    v->bow_inc = xd_hz_inc(hz16);
    total = mx(period16, P.model == MOD_CLAV ? XF(0.85) : XF(1.05)) >> 16;
    total = xclamp(total, 24, WAVE_LEN - 8);
    v->excite_total = (uint16_t)total;
    v->excite_left = (uint16_t)(P.model == MOD_EBOW ? total / 2 : total);
    v->inv_total = X1 / total;
    poff = mx(period16, P.pick_pos) >> 16;
    v->pick_off = (uint16_t)xclamp(poff, 2, WAVE_LEN - 4);
    br = xclamp(mx(P.bright, XF(0.45) + mx(XF(0.65), vel)), XF(0.08), XF(0.98));
    v->pick_cut = (XF(0.06) + mx(XF(0.88), mx(br, br))) * 128;
    v->excite_gain = XF(0.45) + mx(XF(0.60), vel);
    if (P.model == MOD_EBOW) v->excite_gain = mx(v->excite_gain, XF(0.35));
    if (P.model == MOD_BELL) {
        uint32_t inc = xd_hz_inc(m31(hz16, C31(2.756 / 4)) * 4);
        v->bell_ph = 0;
        v->bell_inc = inc > 0x73333333u ? 0x73333333u : inc;          /* 0.45 */
        v->bell_amp = mx(mx(XF(0.24), vel), XF(0.3) + mx(XF(0.7), P.buzz));
    } else v->bell_amp = 0;
    if (v->energy < mx(vel, XF(0.75))) v->energy = mx(vel, XF(0.75));
}

static void palm_mute_all(void)
{
    int i;
    for (i = 0; i < VOICES; i++)
        if (voices[i].active) { voices[i].muted = 1; voices[i].held = 0; voices[i].excite_left = 0; }
}

static void release_string(int s_idx)
{
    int i;
    for (i = 0; i < VOICES; i++)
        if (voices[i].active && voices[i].string_idx == s_idx) {
            voices[i].held = 0;
            if (!P.sustain_open && voices[i].model != MOD_EBOW) voices[i].muted = 1;
        }
}

static void arp_trigger_step(void)
{
    int s = arp.step;
    arp.step = (uint8_t)((s + 1) % (P.pattern == PAT_WALTZ ? 12 : 16));
    switch (P.pattern) {
    case PAT_DOWN:
        if ((s & 3) == 0) { arp.sweep_pos = 0; arp.sweep_end = 15; arp.sweep_dir = 1; arp.sweep_active = 1; arp.sweep_vel = s == 0 ? 116 : 96; arp.strum_gap = 0; }
        break;
    case PAT_UP:
        if ((s & 3) == 0) { arp.sweep_pos = 15; arp.sweep_end = 0; arp.sweep_dir = -1; arp.sweep_active = 1; arp.sweep_vel = s == 0 ? 112 : 94; arp.strum_gap = 0; }
        break;
    case PAT_FOLK:
        if (s == 0) { arp.sweep_pos = 0; arp.sweep_end = 11; arp.sweep_dir = 1; arp.sweep_active = 1; arp.sweep_vel = 116; arp.strum_gap = 0; }
        else if (s == 4 || s == 12) { arp.sweep_pos = 2; arp.sweep_end = 13; arp.sweep_dir = 1; arp.sweep_active = 1; arp.sweep_vel = 102; arp.strum_gap = 0; }
        else if (s == 6 || s == 10 || s == 14) { arp.sweep_pos = 14; arp.sweep_end = 6; arp.sweep_dir = -1; arp.sweep_active = 1; arp.sweep_vel = 86; arp.strum_gap = 0; }
        break;
    case PAT_ROLL: {
        static const uint8_t ROLL_SEQ[16] = {0, 3, 5, 7, 8, 11, 13, 15, 14, 12, 10, 8, 6, 4, 2, 1};
        int k = ROLL_SEQ[s & 15];
        pluck_voice(k, string_note[k], (s & 3) == 0 ? 110 : 84);
        break;
    }
    case PAT_TREM: {
        static const uint8_t TREM_SEQ[8] = {4, 7, 8, 11, 12, 11, 8, 7};
        int k = TREM_SEQ[(s >> 1) & 7];
        pluck_voice(k, string_note[k], (s & 1) ? 76 : 104);
        break;
    }
    case PAT_WALTZ:
        if (s == 0) pluck_voice(0, string_note[0], 118);
        else if (s == 4 || s == 8) {
            arp.sweep_pos = s == 4 ? 4 : 6; arp.sweep_end = s == 4 ? 11 : 14; arp.sweep_dir = 1;
            arp.sweep_active = 1; arp.sweep_vel = s == 4 ? 94 : 84; arp.strum_gap = 0;
        }
        break;
    default:
        break;
    }
}

static int32_t wet_now, wet_prev, half_in;
static int alt;
static uint32_t blocks;
static void control(void);

static void st_fx(struct xeng_fx *o)                /* the reverb / delay, on the DSP */
{
    o->rev_size = xh_rev_size(reverb.decay);
    o->rev_damp = 35;
}

static void render(int16_t *out, int n)
{
    int32_t vib, damp_global, buzz_amt, block_peak = 0;
    int i, vi;
    if ((blocks++ & 3) == 0) control();
    if (!xh_int_fx) xh_fx_send(P.rev_mix, 0);
    vib = mx(xd_lfo_next(&vib_lfo), P.vib_depth);
    damp_global = xclamp(mx(P.damp_base, XF(1.25) - mx(XF(0.65), P.bright)), XF(0.04), XF(0.48));
    buzz_amt = P.model == MOD_KOTO ? XF(0.15) + mx(XF(1.15), P.buzz) : P.model == MOD_CLAV ? mx(XF(0.25), P.buzz) : 0;
    for (vi = 0; vi < VOICES; vi++) {
        voice_t *v = &voices[vi];
        int32_t hz16, smp8, g;
        if (!v->active) continue;
        hz16 = tune(v, v->note + vib, v->muted ? XF(0.45) : damp_global);
        if (v->muted) {
            g = (int32_t)xd_fall_n(m31(hz16, C31(0.045)) >> 8);      /* ~35 ms */
            v->fb = g < C31(0.65) ? C31(0.65) : g;
        } else {
            int32_t t60 = P.decay_sec;
            if (v->model == MOD_CLAV) t60 = mx(t60, XF(0.42));
            else if (v->model == MOD_EBOW && v->held) t60 = mx(t60, XF(2.5));
            else if (!P.sustain_open && !v->held) t60 = t60 / 4;
            smp8 = (int32_t)dsp_umulh((uint32_t)t60, (uint32_t)hz16);
            g = (int32_t)xd_fall_n(smp8);
            v->fb = xclamp(g, C31(0.72), C31(0.9993));
        }
    }

    for (i = 0; i < n; i++) {
        int32_t mix = 0, dry, y, ay;
        samples++;
        if (arp_on) {
            if (--arp.step_left <= 0) {
                int32_t len = m31(P.step_samples, (X1 + ((arp.step & 1) ? -P.swing : P.swing)) * 64) * 2;
                arp.step_left += len >> 16;
                if (arp.step_left < 64) arp.step_left = 64;
                arp_trigger_step();
            }
            if (arp.sweep_active && --arp.strum_gap <= 0) {
                int k = arp.sweep_pos;
                pluck_voice(k, string_note[k], arp.sweep_vel);
                if (arp.sweep_pos == arp.sweep_end) arp.sweep_active = 0;
                else {
                    arp.sweep_pos = (uint8_t)(arp.sweep_pos + arp.sweep_dir);
                    arp.strum_gap = P.strum_gap < 16 ? 16 : P.strum_gap;
                }
            }
        }
        for (vi = 0; vi < VOICES; vi++) {
            voice_t *v = &voices[vi];
            uint16_t w;
            int32_t x, ap, lp, s, yv, av;
            if (!v->active) continue;
            w = v->w;
            x = v->buf[(w - (uint16_t)v->delay_i) & WAVE_MASK];
            ap = m31(x - v->ap_y, v->ap_c) + v->ap_x;
            v->ap_x = x;
            v->ap_y = ap;
            lp = ap + m31(v->lp_prev - ap, v->damp);
            v->lp_prev = ap;
            s = m31(lp, v->fb);
            if (buzz_amt > XF(0.01) && s > 0) s = mx(s, recip(mx(buzz_amt, s)));   /* the bridge: contractive */
            if (v->excite_left > 0) {
                int32_t prog = v->excite_left * v->inv_total, win, comb;
                v->pick_lp += m31(noise() - v->pick_lp, v->pick_cut);
                win = 4 * mx(prog, X1 - prog);
                comb = v->buf[(w - v->pick_off) & WAVE_MASK];
                s += mx(mx(v->pick_lp - mx(XF(0.55), comb), win), v->excite_gain);
                v->excite_left--;
            }
            if (v->model == MOD_EBOW && v->held && !v->muted) {
                int32_t target = XF(0.72) + mx(XF(0.35), P.buzz);
                if (v->energy < target) {
                    int32_t drive = mx(target - v->energy, XF(0.11)), exc;
                    v->bow_ph += v->bow_inc;
                    exc = mx(noise(), XF(0.25)) + mx(xd_sin(v->bow_ph), XF(0.75));
                    s += mx(exc, drive);
                }
            }
            s = xclamp(s, -XF(1.5), XF(1.5));
            v->buf[w] = s;
            v->w = (uint16_t)((w + 1u) & WAVE_MASK);
            yv = s - v->dc_x + m31(v->dc_y, C31(0.995));
            v->dc_x = s;
            v->dc_y = yv;
            if (v->bell_amp > XF(0.0005)) {
                v->bell_ph += v->bell_inc;
                yv += mx(xd_sin(v->bell_ph), v->bell_amp);
                v->bell_amp = m31(v->bell_amp, C31(0.99945));
            }
            av = xabs(yv);
            if (av > v->energy) v->energy += m31(av - v->energy, C31(0.15));
            else v->energy = m31(v->energy, C31(0.99945));
            if (v->excite_left == 0 && v->energy < XF(0.0004) && !(v->model == MOD_EBOW && v->held)) {
                v->active = 0;
                v->energy = 0;
            }
            mix += yv;
        }
        dry = mx(mix, XF(0.56));
        if (!xh_int_fx) y = dry;                                /* the reverb / echo: the DSP's (xh_fx_send) */
        else if ((alt ^= 1)) {
            half_in = dry;
            y = dry + mx((wet_prev + wet_now) / 2, P.rev_mix);
        } else {
            wet_prev = wet_now;
            wet_now = xd_reverb_next(&reverb, (half_in + dry) / 2);
            y = dry + mx(wet_prev, P.rev_mix);
        }
        y = xd_softclip(mx(y, XF(1.15)));
        ay = xabs(y);
        if (ay > block_peak) block_peak = ay;
        out[i] = (int16_t)m31(y, 29500 << 7);
    }
    if (block_peak > master_env) master_env += m31(block_peak - master_env, C31(0.25));
    else master_env = m31(master_env, C31(0.94));
}

/* ---- the panel's side ---- */
static volatile uint8_t env_follow;

static int active_root(void) { return V[V_FREE] ? V[V_FROOT] : (V[V_ROOT] + WHEEL[V[PRESET_V] & 7].offset) % 12; }
static int active_qual(void) { return V[V_FREE] ? V[V_FQUAL] : WHEEL[V[PRESET_V] & 7].qual; }

static void rebuild_strings(void)
{
    int oct = V[V_OCT] * 12, s;
    if (V[V_TUNING] == TUNE_CHROM) {
        for (s = 0; s < STRINGS; s++) string_note[s] = (uint8_t)xclamp(47 + s + oct, 36, 96);
        return;
    } else {
        int root = active_root(), qual = active_qual(), base = 48 + root + oct;
        if (base > 55 + oct) base -= 12;
        while (base < 38) base += 12;
        for (s = 0; s < STRINGS; s++) {
            int pitch;
            switch (V[V_TUNING]) {
            case TUNE_CHORD: pitch = base + (s >> 2) * 12 + CHORD_TONES[qual][s & 3]; break;
            case TUNE_PENTA: {
                int is_min = qual == Q_MIN || qual == Q_MIN7 || qual == Q_MIN9;
                pitch = base + (s / 5) * 12 + (is_min ? PENTA_MIN : PENTA_MAJ)[s % 5];
                break;
            }
            case TUNE_HIRA: pitch = base + (s / 5) * 12 + HIRA_SCALE[s % 5]; break;
            case TUNE_LYDIAN: pitch = base + (s / 7) * 12 + LYD_SCALE[s % 7]; break;
            default: pitch = base + (s >> 2) * 12 + FIFTH_SCALE[s & 3]; break;
            }
            while (pitch > 96) pitch -= 12;
            while (pitch < 38) pitch += 12;
            string_note[s] = (uint8_t)pitch;
        }
    }
}

static void name_chords(void)
{
    int i;
    for (i = 0; i < 8; i++) {
        int r = (V[V_ROOT] + WHEEL[i].offset) % 12;
        char *d = chord_names[i];
        const char *a = NOTE_NAME[r], *q = QUAL_NAME[WHEEL[i].qual];
        while (*a) *d++ = *a++;
        while (*q) *d++ = *q++;
        *d = 0;
        CHORD_NAMES[i] = chord_names[i];
    }
}

static int16_t model_seen = -1, bpm_seen;

static void st_apply(void)
{
    int m = xclamp(V[V_MODEL], 0, MODELS - 1);
    int32_t d;
    if (m != model_seen) {                                   /* a new model: its brightness, buzz, decay */
        if (model_seen >= 0) { V[V_BRIGHT] = MODEL_DEF[m][0]; V[V_BUZZ] = MODEL_DEF[m][1]; V[V_DECAY] = MODEL_DEF[m][2]; }
        model_seen = (int16_t)m;
    }
    P.model = (uint8_t)m;
    P.pattern = (uint8_t)V[V_PAT];
    P.sustain_open = (uint8_t)V[V_SUST];
    P.bright = xpct(V[V_BRIGHT]);
    P.buzz = xpct(V[V_BUZZ]);
    d = xpct(V[V_DECAY]);
    P.decay_sec = XF(0.25) + mx(XF(4.8), mx(d, d));
    P.damp_base = xpct(MODEL_DEF[m][4]);
    P.pick_pos = xpct(MODEL_DEF[m][3]);
    d = xpct(V[V_VDEPTH]);
    P.vib_depth = mx(mx(d, d), XF(0.45));
    P.rev_mix = mx(xpct(V[V_RMIX]), XF(0.85));
    P.swing = mx(xpct(V[V_SWING]), XF(0.35));
    P.vel_sens = xpct(V[V_VELS]);
    if (V[V_BPM] != bpm_seen) { bpm_seen = V[V_BPM]; P.step_samples = (int32_t)(((uint32_t)32000 * 15 << 8) / (uint32_t)V[V_BPM] << 8); }
    P.strum_gap = mx(32000 * 256, XF(0.008) + mx(XF(0.042), xpct(V[V_SPREAD]))) >> 8;
    reverb.decay = XF(0.25) + mx(XF(0.68), xpct(V[V_RSIZE]));
    reverb.damp = XF(0.35);
    vib_lfo.inc = 64 * xd_hz_inc(39322 + (mx(XF(7.5), xpct(V[V_VRATE])) >> 8));   /* 0.6 + 7.5 rate Hz */
    if (V[V_ARP] && !arp_on) { arp.step = 0; arp.step_left = 0; arp.sweep_active = 0; }
    arp_on = (uint8_t)V[V_ARP];
    env_follow = (uint8_t)V[V_ENVF];
    xh_own_filter = env_follow;
    xh_send(1, V[V_RSEND] * 32767 / 100, V[V_DSEND] * 32767 / 100);
    name_chords();
    rebuild_strings();
}

static void st_preset(int n) { V[PRESET_V] = (int16_t)xclamp(n, 0, 7); st_apply(); }

/* the analog filter: the faders (as the example's knobs: bright and open
 * until moved), following the strings' level when env_follow */
static void control(void)
{
    int fc, fr, mv = xh_fader(&fc, &fr);
    int32_t cut = mv & 1 ? fc * (X1 / 1000) : XF(0.92), res = mv & 2 ? fr : 40;
    if (!env_follow) return;
    cut = xclamp(mx(cut, XF(0.72)) + mx(XF(0.35), master_env) + XF(0.12), 0, X1);
    xd_filter(cut / (X1 / 1000), res);
}

static uint32_t last_pluck;
static int last_key = -10;

static void st_key(int note, int vel)                         /* MIDI: one note plucks a string of its own */
{
    if (vel) pluck_voice(-1, note, vel);
}

static void st_control(int c, int v)
{
    if (c == XC_PLAY) { V[V_ARP] = !V[V_ARP]; if (V[V_ARP]) { arp.step = 0; arp.step_left = 0; arp.sweep_active = 0; } arp_on = (uint8_t)V[V_ARP]; }
    if (c == XC_PAD) {
        int k = (v & 0xff) + (V[V_PADR] ? 8 : 0);
        if (v & 0x100) {                                       /* a swipe: adjacent strings in quick succession */
            int vel = 98, dk = k - last_key;
            uint32_t dt = samples - last_pluck;
            if (last_key >= 0 && dk != 0 && dk >= -2 && dk <= 2 && dt < 8000u) {
                int32_t fast = xclamp(XF(180.0 / 160) - (int32_t)dt * (X1 / 5120), 0, X1);   /* (180 - ms) / 160 */
                vel = 58 + (mx(69 * X1, fast) >> 24);
            }
            last_pluck = samples;
            last_key = k;
            pluck_voice(k, string_note[k], vel);
        } else release_string(k);
    }
}

static void st_stop(void) { palm_mute_all(); }

static int st_pad_leds(void)                                  /* lit: the pad's string sounds */
{
    int m = 0, i, base = V[V_PADR] ? 8 : 0;
    for (i = 0; i < VOICES; i++)
        if (voices[i].active && voices[i].energy > XF(0.01) && voices[i].string_idx >= base && voices[i].string_idx < base + 8)
            m |= 1 << (voices[i].string_idx - base);
    return m;
}

static void st_reset(void)
{
    int i;
    memset(voices, 0, sizeof voices);
    memset(&reverb, 0, sizeof reverb);
    memset(&vib_lfo, 0, sizeof vib_lfo);
    vib_lfo.wave = XL_SINE;
    memset(&arp, 0, sizeof arp);
    rng_state = 0x13572468u;
    voice_clock = 0;
    for (i = 0; i <= 64; i++) recip_tab[i] = xd_div(X1, X1 + i * (X1 / 32), 24);
    wet_now = wet_prev = half_in = 0;
    alt = 0;
    blocks = 0;
    samples = 0;
    master_env = 0;
    last_key = -10;
    memset(V, 0, sizeof V);
    V[V_MODEL] = MOD_HARP; V[V_TUNING] = TUNE_CHORD; V[V_FQUAL] = Q_MAJ7; V[V_SUST] = 1; V[V_ENVF] = 1;
    V[V_BPM] = 104; V[V_BRIGHT] = 42; V[V_BUZZ] = 0; V[V_VRATE] = 38; V[V_VDEPTH] = 12; V[V_RMIX] = 34; V[V_RSIZE] = 62;
    V[V_DECAY] = 72; V[V_VELS] = 75; V[V_SPREAD] = 35; V[V_SWING] = 0;
    model_seen = -1;
    bpm_seen = 0;
    st_apply();
    xd_filter(920, 40);
}

static const struct xsdk SDK = { st_reset, st_preset, st_apply, st_key, st_stop, render, st_control, 0 };
static void st_init(uint32_t rate) { (void)rate; xh_start(&SDK); }
static int st_busy(void) { return arp_on; }

/* ---- pages ---- */
static const char *const MODES[2] = { "wheel", "free" };
static const char *const OCTS[3] = { "-1", "0", "+1" };
static const char *const PADR[2] = { "low 1-8", "high 9-16" };
static const char *const SUST[2] = { "damped", "open" };

static const struct xeng_item CHORD_ITEMS[] = {
    { "chord", PRESET_V, 0, 7, CHORD_NAMES }, { "model", V_MODEL, 0, MODELS - 1, MODEL_NAME }, { "tuning", V_TUNING, 0, TUNINGS - 1, TUNE_NAME },
    { "key", V_ROOT, 0, 11, NOTE_NAME }, { "chords", V_FREE, 0, 1, MODES }, { "free root", V_FROOT, 0, 11, NOTE_NAME },
    { "free chord", V_FQUAL, 0, QUALITIES - 1, QUAL_LONG }, { "octave", V_OCT, -1, 1, OCTS }, { "pads", V_PADR, 0, 1, PADR },
};
static const struct xeng_item STRING_ITEMS[] = {
    { "brightness", V_BRIGHT, 0, 100, 0 }, { "buzz / ring", V_BUZZ, 0, 100, 0 }, { "decay", V_DECAY, 0, 100, 0 },
    { "velocity", V_VELS, 0, 100, 0 }, { "sustain", V_SUST, 0, 1, SUST }, { "vib rate", V_VRATE, 0, 100, 0 },
    { "vib depth", V_VDEPTH, 0, 100, 0 },
};
static const struct xeng_item STRUM_ITEMS[] = {
    { "auto strum", V_ARP, 0, 1, X_ONOFF }, { "pattern", V_PAT, 0, PATTERNS - 1, PAT_NAME }, { "tempo", V_BPM, 60, 180, 0 },
    { "spread", V_SPREAD, 0, 100, 0 }, { "swing", V_SWING, 0, 100, 0 },
};
static const struct xeng_item SPACE_ITEMS[] = {
    { "reverb", V_RMIX, 0, 100, 0 }, { "rev size", V_RSIZE, 0, 100, 0 }, { "filter env", V_ENVF, 0, 1, X_ONOFF },
    { "rev send", V_RSEND, 0, 100, 0 }, { "dly send", V_DSEND, 0, 100, 0 },
};
static const struct xeng_item REV_KNOBS[] = {
    { "rev send", V_RSEND, 0, 100, 0 }, { "dly send", V_DSEND, 0, 100, 0 }, { "brightness", V_BRIGHT, 0, 100, 0 },
    { "buzz / ring", V_BUZZ, 0, 100, 0 }, { "decay", V_DECAY, 0, 100, 0 }, { "vib depth", V_VDEPTH, 0, 100, 0 },
    { "reverb", V_RMIX, 0, 100, 0 }, { "spread", V_SPREAD, 0, 100, 0 },
};

#if XUI
#include <stdio.h>
#include "kernel.h"
static void st_status(char *b, int n)
{
    int r = active_root(), q = active_qual();
    snprintf(b, (size_t)n, "%s%s %s %s", NOTE_NAME[r], QUAL_NAME[q], MODEL_NAME[P.model], arp_on ? PAT_NAME[P.pattern] : "");
}

#define ST_UI st_status, 0
#else
#define ST_UI 0, 0
#endif

static const struct xeng_page PAGES[] = {
    XPAGE("CHORD", CHORD_ITEMS), XPAGE("STRING", STRING_ITEMS), XPAGE("STRUM", STRUM_ITEMS), XPAGE("SPACE", SPACE_ITEMS),
};

const struct xeng xeng_strum = {
    "STRUM", PAGES, XNPAGES(PAGES), CHORD_NAMES, 8, V, NV + 1,
    st_init, xh_preset, xh_apply, xh_post, xh_render, st_busy, st_fx, ST_UI, 0, 0, 1,
    REV_KNOBS, 8, 0, 0, 0, V_BPM + 1, 0, 0, st_pad_leds,
};

#ifndef __mcoldfire__
void strum_test_set(int model, int arp_pattern, int envf)      /* host tests */
{
    V[V_ENVF] = (int16_t)envf;
    V[V_MODEL] = (int16_t)model;
    if (arp_pattern >= 0) { V[V_ARP] = 1; V[V_PAT] = (int16_t)arp_pattern; }
    st_apply();
    V[V_BRIGHT] = MODEL_DEF[model][0]; V[V_BUZZ] = MODEL_DEF[model][1]; V[V_DECAY] = MODEL_DEF[model][2];
    st_apply();
}
#endif
