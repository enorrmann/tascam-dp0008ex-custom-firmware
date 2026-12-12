/*
 * GATEHOUSE: the JT-4000 SDK's examples/gatehouse in fixed point: a gated
 * reverb drum and stab box.  Every hit goes dry to the output and, through
 * a send, into a long reverb whose tail a gate cuts off.  32 kHz through
 * eng/xhost.c.
 *
 * The pads are its touch keys: the eight drums, or (PADS = stabs) the eight
 * A minor chord stabs.  The presets are its four beats; PLAY starts and
 * stops the beat.  HOME draws the gate: the tail as it would ring (dots),
 * what the gate lets through (solid).
 */
#include <string.h>
#include "xport.h"

#define STEPS 32
#define STABS 6
enum { KICK, SNARE, CLAP, RIM, TOM_L, TOM_M, TOM_H, HAT, DRUMS };
enum { KEY_HIT, KEY_FOLLOW };

static const int32_t SEND[DRUMS] = { XF(0.12), XF(1.0), XF(0.9), XF(0.55), XF(1.0), XF(1.0), XF(1.0), 0 };
static const int32_t DIVISION[] = { XF(0.5), XF(1.0), XF(2.0), XF(3.0), XF(4.0), XF(6.0), XF(8.0) };
#define DIVISIONS 7
static const int8_t CHORD[8][3] = {
    {12, 15, 19}, {15, 19, 22}, {17, 20, 24}, {19, 22, 26}, {20, 24, 27}, {22, 26, 29}, {24, 27, 31}, {19, 23, 26},
};
#define BEATS 4
static const char *const BEAT_NAME[BEATS] = { "POP", "HALF", "ELECTRO", "TOMS" };
static const char *const BEAT[BEATS][DRUMS] = {
    {"x.......x.x.....x.......x.x.....", "....X.......X.......X...........", "", "",
     "..............................XX", "............................XX..", "..........................XX....",
     "x.x.x.x.x.x.x.x.x.x.x.x.x.x....."},
    {"x.........x.....x.........x..x..", "........X...............X.......", "", "...............x...............x", "", "", "",
     "x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x."},
    {"x..x..x...x.....x..x..x...x..x..", "", "....X.......X.......X.......X...", "......x..x.........x....x..x....", "", "", "",
     "..x...x...x...x...x...x...x...x."},
    {"x.......x.......x.......x.......", "....X.........X.....X...........", "", "",
     "...........x.x.............XxXx.", ".........x.x............XxXx....", "........x...............X.......",
     "x...x...x...x...x...x...x...x..."},
};

enum { V_DECAY, V_DAMP, V_MIX, V_HOLD, V_REL, V_DEPTH, V_CUT, V_RES, V_SHAPE, V_SYNC, V_KEY, V_BPM, V_PLAY, V_GATE, V_PADS, NV };
static int16_t V[NV + 1];
#define PRESET_V NV                          /* the beat */

static struct xd_reverb reverb;
static struct xd_gate gate;
static volatile int32_t wet_gain, step_samples;      /* Q24, Q16 */
static volatile uint8_t playing = 1, gate_on = 1, beat, key_mode;
static volatile uint8_t fired;

static struct { uint32_t ph; int32_t bend, amp, click; } kick;      /* bend Q31, the rest Q24 */
static struct { uint32_t ph; int32_t noise, tone, last; } snare;
static struct { int32_t e, level; int t; struct xd_svf bp; } clap;
static struct { uint32_t ph1, ph2; int32_t amp; } rim;
static struct { uint32_t ph, inc; int32_t bend, amp; } tom[3];
static struct { int32_t amp, last, last2; uint32_t m1, m2; } hat;
static struct { struct xd_osc a, b; struct xd_env env; int32_t lp; uint32_t age; int8_t key; } stab[STABS];
static uint32_t stab_clock;
static struct { int32_t left; int step; } seq = { 0, -1 };
static int32_t kick_fall, kick_amp_fall, snare_fall, snare_snap, clap_fast, clap_slow, rim_fall, tom_fall, tom_bend, hat_fall;
static uint32_t kick_inc, snare_inc, rim_inc1, rim_inc2, hat_inc1, hat_inc2;

static void open_gate(int32_t send)
{
    if (key_mode == KEY_HIT && send >= X1 / 2) {
        xd_gate_trigger(&gate);
        xh_ctl = 16384;                    /* the DSP's gate ("gatevrb": send B, keyed) */
    }
}

static void hit(int drum, int32_t level)
{
    switch (drum) {
    case KICK:  kick.amp = level; kick.bend = 0x7fffffff; kick.ph = 0; kick.click = level; break;
    case SNARE: snare.noise = snare.tone = level; snare.ph = 0; break;
    case CLAP:  clap.level = clap.e = level; clap.t = 0; break;
    case RIM:   rim.amp = level; rim.ph1 = rim.ph2 = 0; break;
    case HAT:   hat.amp = level; break;
    default:    tom[drum - TOM_L].amp = level; tom[drum - TOM_L].bend = 0x7fffffff; tom[drum - TOM_L].ph = 0;
    }
    open_gate(SEND[drum]);
    fired |= (uint8_t)(1u << drum);
}

static void chord_on(int key)
{
    int n, i;
    for (n = 0; n < 3; n++) {
        int best = 0;
        int32_t score, best_score = 0x7fffffff;
        uint32_t inc;
        for (i = 0; i < STABS; i++) {
            if (stab[i].env.stage == 0) score = -1;
            else if (stab[i].key < 0) score = stab[i].env.level;
            else score = 0x60000000 + (int32_t)(stab[i].age & 0x1fffffff);
            if (score < best_score) { best_score = score; best = i; }
        }
        inc = xd_note_inc((45 + CHORD[key][n]) * X1);
        stab[best].a.inc = inc + dsp_umulh(inc, (uint32_t)(0.004 * 4294967296.0));
        stab[best].b.inc = inc - dsp_umulh(inc, (uint32_t)(0.004 * 4294967296.0));
        stab[best].key = (int8_t)key;
        stab[best].age = ++stab_clock;
        xd_env_gate(&stab[best].env, 1);
    }
    open_gate(XF(0.6));
}

static void chord_off(int key)
{
    int i;
    for (i = 0; i < STABS; i++)
        if (stab[i].key == key) { stab[i].key = -1; xd_env_gate(&stab[i].env, 0); }
}

static void next_step(void)
{
    int d;
    seq.step = (seq.step + 1) % STEPS;
    seq.left += step_samples;
    for (d = 0; d < DRUMS; d++) {
        const char *s = BEAT[beat][d];
        int len = (int)strlen(s);
        if (seq.step < len && s[seq.step] != '.') hit(d, s[seq.step] == 'X' ? X1 : XF(0.75));
    }
}

static int32_t wet_now, wet_prev, half_send;
static int alt;
static int32_t stabs[64], env[64], w[64];
static int16_t gsend[64];                  /* the reverb send, x 0.25, for the DSP */

static void render(int16_t *out, int n)
{
    int32_t depth = gate_on ? gate.depth : 0, saved = gate.depth, wg = wet_gain;
    int i, t, v;
    /* the stabs a block at a time, stopping where each envelope ends (as the SDK's loop) */
    memset(stabs, 0, sizeof stabs);
    for (v = 0; v < STABS; v++) {
        int m = n;
        int32_t lp = stab[v].lp;
        for (i = 0; i < n; i++) {
            env[i] = xd_env_next(&stab[v].env);
            if (!stab[v].env.stage) { m = i; break; }
        }
        if (!m) continue;
        xd_osc_block(&stab[v].a, w, m, 0);
        xd_osc_block(&stab[v].b, w, m, 1);
        for (i = 0; i < m; i++) {
            lp += mx(w[i] / 2 - lp, XF(0.04) + env[i] / 2);
            stabs[i] += mx(lp, env[i]);
        }
        stab[v].lp = lp;
    }
    for (i = 0; i < n; i++) {
        int32_t white, k, sn, cl, ri, to = 0, src, h1, h2, hh, st = 0, dry, send, y;
        if (playing && (seq.left -= 65536) <= 0) next_step();
        white = xd_rand();

        kick.bend = m31(kick.bend, kick_fall);
        kick.ph += kick_inc + 5 * (uint32_t)m31((int32_t)kick_inc, kick.bend);
        k = xd_softclip(mx(mx(xd_sin(kick.ph), kick.amp), XF(1.8))) + mx(mx(white, kick.click), XF(0.3));
        kick.amp = m31(kick.amp, kick_amp_fall);
        kick.click = m31(kick.click, C31(0.98));
        if (kick.amp < XF(1e-4)) kick.amp = 0;

        snare.ph += snare_inc + (uint32_t)m31((int32_t)snare_inc, snare.tone * 64);
        sn = mx(mx(white - mx(XF(0.6), snare.last), snare.noise), XF(0.8)) + mx(mx(xd_sin(snare.ph), snare.tone), XF(0.7));
        snare.last = white;
        snare.noise = m31(snare.noise, snare_fall);
        snare.tone = m31(snare.tone, snare_snap);

        if (clap.level > 0) {
            if (clap.t == 320 || clap.t == 640) clap.e = clap.level;
            else if (clap.t == 960) clap.e = mx(clap.level, XF(0.8));
            clap.e = m31(clap.e, clap.t < 960 ? clap_fast : clap_slow);
            clap.t++;
            if (clap.e < XF(1e-4) && clap.t > 960) clap.level = 0;
        }
        xd_svf_next(&clap.bp, white);
        cl = mx(mx(clap.bp.band, clap.e), XF(2.2));

        rim.ph1 += rim_inc1;
        rim.ph2 += rim_inc2;
        ri = mx(mx(XF(0.6), xd_sin(rim.ph1)) + mx(XF(0.5), xd_sin(rim.ph2)) + mx(XF(0.3), white), rim.amp);
        rim.amp = m31(rim.amp, rim_fall);

        for (t = 0; t < 3; t++) {
            int32_t a;
            if (tom[t].amp < XF(1e-4)) continue;
            tom[t].bend = m31(tom[t].bend, tom_bend);
            tom[t].ph += tom[t].inc + (uint32_t)m31((int32_t)tom[t].inc, m31(tom[t].bend, C31(0.7)));
            a = tom[t].amp;
            to += mx(xd_sin(tom[t].ph), a) + mx(mx(white, mx(mx(a, a), a)), XF(0.25));
            tom[t].amp = m31(tom[t].amp, tom_fall);
        }

        hat.m1 += hat_inc1;
        hat.m2 += hat_inc2;
        src = white / 2 + ((hat.m1 < 0x80000000u) == (hat.m2 < 0x80000000u) ? XF(0.35) : -XF(0.35));
        h1 = src - hat.last;
        h2 = h1 - hat.last2;
        hat.last = src;
        hat.last2 = h1;
        hh = mx(h2, hat.amp) / 2;
        hat.amp = m31(hat.amp, hat_fall);

        st = mx(stabs[i], XF(0.3));

        dry = mx(XF(0.75), k) + mx(XF(0.6), sn) + mx(XF(0.55), cl) + mx(XF(0.45), ri) + mx(XF(0.6), to) + mx(XF(0.25), hh) + st;
        send = mx(SEND[KICK], k) + sn + mx(SEND[CLAP], cl) + mx(SEND[RIM], ri) + to + mx(XF(0.6), st);

        if (!xh_int_fx) {                  /* the gated reverb on the DSP ("gatevrb") */
            gsend[i] = (int16_t)xclamp(send >> 11, -32767, 32767);
            if ((alt ^= 1)) half_send = send;
            else if (gate.threshold > 0) {                   /* opened by the follower */
                int32_t a = xabs((half_send + send) / 2);
                gate.follow += m31(a - gate.follow, a > gate.follow ? C31(0.5) : C31(0.002));
                if (gate.follow > gate.threshold) xh_ctl = 16384;
            }
            y = dry;
        } else if ((alt ^= 1)) {
            half_send = send;
            y = dry + (wet_prev + wet_now) / 2;
        } else {
            int32_t in, pre, post;
            wet_prev = wet_now;
            in = (half_send + send) / 2;
            pre = xd_reverb_next(&reverb, in);
            gate.depth = depth;
            post = xd_gate_next(&gate, in, pre);
            gate.depth = saved;
            wet_now = mx(post, wg);
            y = dry + wet_prev;
        }
        out[i] = (int16_t)m31(xd_softclip(mx(y, XF(0.6))), 30000 << 7);
    }
    if (!xh_int_fx) xh_fx_send(X1, 0);
}

/* ---- settings ---- */
static int32_t hold_seconds(void)                       /* Q24 */
{
    int32_t h = xpct(V[V_HOLD]);
    if (V[V_SYNC]) {
        int d = mx(h, XF(DIVISIONS - 0.01)) >> 24;
        return mx(DIVISION[d], xd_div(step_samples, 32000, 8));
    }
    return mx((int32_t)xd_exp2u(mx(h, XF(5.3)) >> 8, 24), XF(0.02));             /* 20 ms .. 790 ms */
}

static void gh_apply(void)
{
    step_samples = (int32_t)(((uint32_t)32000 * 15 << 8) / (uint32_t)xclamp(V[V_BPM], 40, 250) << 8);
    reverb.decay = XF(0.3) + mx(XF(0.7), xpct(V[V_DECAY]));
    reverb.damp = xpct(V[V_DAMP]);
    wet_gain = mx(XF(1.8), xpct(V[V_MIX]));
    gate.hold = hold_seconds();
    gate.release = mx((int32_t)xd_exp2u(mx(xpct(V[V_REL]), XF(7.6)) >> 8, 20), XF(0.002 * 16));   /* 2 .. 390 ms */
    gate.depth = xpct(V[V_DEPTH]);
    gate.shape = (uint8_t)V[V_SHAPE];
    key_mode = (uint8_t)V[V_KEY];
    gate.threshold = key_mode == KEY_FOLLOW ? XF(0.04) : 0;
    xd_gate_set(&gate, 16000);
    gate_on = (uint8_t)V[V_GATE];
    beat = (uint8_t)xclamp(V[PRESET_V], 0, BEATS - 1);
    if (V[V_PLAY] != playing) {
        if (V[V_PLAY]) { seq.step = -1; seq.left = 0; }
        playing = (uint8_t)V[V_PLAY];
    }
    xd_filter(m31(xpct(V[V_CUT]), 1000 << 7), m31(xpct(V[V_RES]), 1000 << 7));
}

static void gh_preset(int n) { V[PRESET_V] = (int16_t)xclamp(n, 0, BEATS - 1); gh_apply(); }

static void gh_reset(void)
{
    int i;
    memset(&kick, 0, sizeof kick); memset(&snare, 0, sizeof snare); memset(&clap, 0, sizeof clap);
    memset(&rim, 0, sizeof rim); memset(tom, 0, sizeof tom); memset(&hat, 0, sizeof hat); memset(stab, 0, sizeof stab);
    memset(&reverb, 0, sizeof reverb); memset(&gate, 0, sizeof gate);
    seq.left = 0; seq.step = -1;
    wet_now = wet_prev = half_send = 0;
    alt = 0;
    stab_clock = 0;
    kick_fall = (int32_t)xd_fall(XF(0.035));
    kick_amp_fall = (int32_t)xd_fall(XF(0.45));
    snare_fall = (int32_t)xd_fall(XF(0.2));
    snare_snap = (int32_t)xd_fall(XF(0.07));
    clap_fast = (int32_t)xd_fall(XF(0.012));
    clap_slow = (int32_t)xd_fall(XF(0.18));
    rim_fall = (int32_t)xd_fall(XF(0.03));
    tom_fall = (int32_t)xd_fall(XF(0.5));
    tom_bend = (int32_t)xd_fall(XF(0.08));
    hat_fall = (int32_t)xd_fall(XF(0.045));
    kick_inc = xd_hz_inc(52 << 16);
    snare_inc = xd_hz_inc(185 << 16);
    rim_inc1 = xd_hz_inc(1720 << 16);
    rim_inc2 = xd_hz_inc(497 << 16);
    hat_inc1 = xd_hz_inc(5417 << 16);
    hat_inc2 = xd_hz_inc(8161 << 16);
    tom[0].inc = xd_hz_inc(92 << 16);
    tom[1].inc = xd_hz_inc(128 << 16);
    tom[2].inc = xd_hz_inc(176 << 16);
    xd_svf_set(&clap.bp, 1150 << 16, XF(0.35));
    for (i = 0; i < STABS; i++) {
        stab[i].a.wave = stab[i].b.wave = XW_SAW;
        stab[i].key = -1;
        xd_env_set(&stab[i].env, 2 * 256, 350 * 256, XF(0.3), 180 * 256);
    }
    V[V_DECAY] = 85; V[V_DAMP] = 35; V[V_MIX] = 60; V[V_HOLD] = 62; V[V_REL] = 45; V[V_DEPTH] = 100;
    V[V_CUT] = 100; V[V_RES] = 0; V[V_SHAPE] = XG_FLAT; V[V_SYNC] = 0; V[V_KEY] = KEY_HIT; V[V_BPM] = 112;
    V[V_PLAY] = 1; V[V_GATE] = 1; V[V_PADS] = 0;
    playing = 1;
    gh_preset(0);
}

/* the SDK's MIDI map: General MIDI drums, anything else a stab */
static int gm_drum(int note)
{
    return note == 35 || note == 36 ? KICK : note == 38 || note == 40 ? SNARE : note == 39 ? CLAP
         : note == 37 ? RIM : note == 41 || note == 43 ? TOM_L : note == 45 || note == 47 ? TOM_M
         : note == 48 || note == 50 ? TOM_H : note == 42 || note == 44 || note == 46 ? HAT : -1;
}

static void gh_key(int note, int vel)
{
    int drum = gm_drum(note);
    if (!vel) return;
    if (drum >= 0) hit(drum, XF(0.3) + mx(XF(0.7), vel * (X1 / 127)));
    else { chord_on(note % 8); chord_off(note % 8); }
}

static void gh_stop(void)
{
    int i;
    playing = 0;
    V[V_PLAY] = 0;
    for (i = 0; i < 8; i++) chord_off(i);
}

static void gh_control(int c, int v)
{
    if (c == XC_PLAY) {
        playing = !playing;
        V[V_PLAY] = playing;
        if (playing) { seq.step = -1; seq.left = 0; }
    } else if (c == XC_PAD) {                                 /* the touch keys: 1-8 drums, or the stabs */
        int k = v & 7, on = v >> 8;
        if (V[V_PADS]) { if (on) chord_on(k); else chord_off(k); }
        else if (on) hit(k, XF(0.9));
    }
}

static const struct xsdk SDK = { gh_reset, gh_preset, gh_apply, gh_key, gh_stop, render, gh_control, gsend, 2 };

/* the DSP's "gatevrb" (dspfx/gatevrb.c): the same reverb and gate */
static void gh_fx(struct xeng_fx *o)
{
    static const char *const N[7] = { "Decay", "Damp", "Mix", "Hold", "Release", "Depth", "Shape" };
    int32_t hold = (int32_t)(((hold_seconds() >> 8) * 1000) >> 16), rel = (int32_t)(((gate.release >> 8) * 1000) >> 16);
    int v[7], i;
    v[0] = V[V_DECAY]; v[1] = V[V_DAMP]; v[2] = V[V_MIX];
    v[3] = (int)xclamp(hold, 1, 4000);
    v[4] = (int)xclamp(rel, 1, 500);
    v[5] = V[V_GATE] ? V[V_DEPTH] : 0;
    v[6] = V[V_SHAPE];
    o->mod = "gatevrb";
    o->np = 7;
    for (i = 0; i < 7; i++) { o->p[i].name = N[i]; o->p[i].v = v[i]; }
    o->bpm = V[V_BPM];
}
static void gh_init(uint32_t rate) { (void)rate; xh_start(&SDK); }
static int gh_busy(void) { return playing; }

/* ---- pages ---- */
static const char *const SHAPES[3] = { "flat", "nonlin", "reverse" };
static const char *const KEYS[2] = { "hit", "follow" };
static const char *const PADS[2] = { "drums", "stabs" };
static const char *const SYNC[2] = { "free", "tempo" };
static const struct xeng_item BEAT_I[] = {
    { "beat", V_PLAY, 0, 1, X_PLAY }, { "pattern", PRESET_V, 0, BEATS - 1, BEAT_NAME }, { "tempo", V_BPM, 60, 200, 0 },
    { "pads", V_PADS, 0, 1, PADS }, { "gate", V_GATE, 0, 1, X_ONOFF },
};
static const struct xeng_item REVERB_I[] = { { "decay", V_DECAY, 0, 100, 0 }, { "damp", V_DAMP, 0, 100, 0 }, { "mix", V_MIX, 0, 100, 0 } };
static const struct xeng_item GATE_I[] = {
    { "hold", V_HOLD, 0, 100, 0 }, { "hold time", V_SYNC, 0, 1, SYNC }, { "release", V_REL, 0, 100, 0 },
    { "depth", V_DEPTH, 0, 100, 0 }, { "shape", V_SHAPE, 0, 2, SHAPES }, { "opened by", V_KEY, 0, 1, KEYS },
};
static const struct xeng_item FILTER_I[] = { { "cutoff", V_CUT, 0, 100, 0 }, { "resonance", V_RES, 0, 100, 0 } };

#if XUI
#include <stdio.h>
#include "kernel.h"
static void gh_status(char *b, int n)
{
    snprintf(b, (size_t)n, "%-7s %dbpm %s%s", BEAT_NAME[beat], V[V_BPM], playing ? "play" : "stop", gate_on ? "" : " nogate");
}

#define GH_UI gh_status, 0
#else
#define GH_UI 0, 0
#endif

static const struct xeng_page PAGES[] = { XPAGE("BEAT", BEAT_I), XPAGE("REVERB", REVERB_I), XPAGE("GATE", GATE_I), XPAGE("FILTER", FILTER_I) };

const struct xeng xeng_gatehouse = {
    "GATEHOUSE", PAGES, XNPAGES(PAGES), BEAT_NAME, BEATS, V, NV + 1,
    gh_init, xh_preset, xh_apply, xh_post, xh_render, gh_busy, gh_fx, GH_UI, 0, 0, 1,
};
