/*
 * GROOVE: the JT-4000 SDK's examples/groove (a six-track groovebox: kick,
 * snare, hat, an acid bass, a plucked lead and an LPC voice) in fixed point,
 * 32 kHz, through eng/xhost.c.  The sound follows the example's render.
 *
 * The panel, as ACID's:
 *   F1 SEQ     play, pattern (also HOME's jog), tempo, swing; a track to
 *              evolve (REC: one small random change, as the example's
 *              SELECT turn right), undo, clear; save / load the pattern
 *   F2 STEPS   the grid: jog = step, REW / FFWD = track, REC = step on / off,
 *              UNDO-REDO / IO = its value up / down, REPEAT = accent / slide
 *              (bass, lead), pads = steps 1-8 or 9-16
 *   F3 DRUMS   kick, snare, hat: which of the 16 sounds, its settings
 *   F4 SYNTH   bass, lead, voice: the same
 *   EQ MIX     the six levels, the sends
 * Pads 1..6 turn the tracks on and off (lit: on).  Faders 1..6 are the
 * levels (over the pads), 7, 8 nothing (no analog filter).  The DSP effects (REVERB
 * key) get the bass, the lead and the voice, not the drums.
 */
#include <string.h>
#include "xport.h"
#include "xlpc.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-const-variable"
#pragma GCC diagnostic ignored "-Wunused-variable"
#include "../engines/sdk/examples/groove/words.h"
#pragma GCC diagnostic pop

enum { KICK, SNARE, HAT, BASS, LEAD, VOX, TRACKS };
#define STEPS 16
#define PATTERNS 16
#define TAPE 8192
#define ACCENT 0x40
#define SLIDE 0x80
#define DEGREE 0x1F
#define DEGREES 21
#define SOUNDS 16
#define SETTINGS_N 6

static uint8_t pat[PATTERNS][TRACKS][STEPS];

/* ---- factory patterns (the example's) ---- */
#define A ACCENT +
#define S SLIDE +
static const struct {
    const char *drum[3];
    uint8_t bass[STEPS], lead[STEPS];
    struct { uint8_t step; const char *word; } vox[4];
} FACTORY[] = {
    {{"x...x...x...x...", "....x.......x...", "..x...x...x...X."},
     {1, 1, A 8, 1, 0, 3, S 1, 8, 1, 0, A 5, S 1, 8, 1, A 3, 0},
     {0, 0, 0, 0, 0, 0, 12, 0, 0, 0, 0, 0, 0, 0, 10, 0},
     {{12, "ACID"}}},
    {{"x...x...x...x.o.", "....o..o....x...", "oxoXoxoXoxoXoxoX"},
     {0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, A 3, 1, 0},
     {0},
     {{0, "TECHNO"}}},
    {{"x..x..x...x..x..", "....x.......x.o.", "x.x.x.x.x.x.x.xX"},
     {A 1, 0, 0, 1, 0, 0, S 3, 0, 1, 0, 0, 5, 0, S 4, 0, 0},
     {15, 0, 0, 12, 0, 0, 10, 0, 0, 0, 12, 0, 0, 0, 0, 0},
     {{4, "BODY"}, {12, "MOVE"}}},
    {{"x...x...x...x...", "....x.......x...", "..X...X...X...X."},
     {0, 1, 1, 1, 0, 1, 1, 1, 0, 6, 6, 6, 0, 5, 5, 5},
     {8, 10, 12, 10, 15, 12, 10, 12, 13, 10, 12, 10, 12, 10, 8, 10},
     {{14, "UP"}}},
    {{"x.....x...x.....", "........x.......", "x.o.x.o.x.o.x.oX"},
     {A 1, S 1, 3, 0, A 8, 0, S 7, 5, 0, 1, 0, A 10, S 8, 0, 5, 3},
     {0},
     {{7, "JACK"}, {15, "HOUSE"}}},
    {{"x.x...x..x..x...", "....x..o.o..x..x", "oxoxoxoXoxoxoxoX"},
     {0},
     {0},
     {{0, "ONE"}, {4, "TWO"}, {8, "THREE"}, {12, "FOUR"}}},
};
#undef A
#undef S
static const char *const PAT_NAMES[PATTERNS] = {
    "ACID HOUSE", "TECHNO", "ELECTRO", "TRANCE", "SLOW BURN", "COUNT IT IN", "EMPTY 7", "EMPTY 8",
    "EMPTY 9", "EMPTY 10", "EMPTY 11", "EMPTY 12", "EMPTY 13", "EMPTY 14", "EMPTY 15", "EMPTY 16",
};

static int word_number(const char *name)
{
    int w;
    for (w = 0; w < WORD_COUNT; w++)
        if (!strcmp(WORD_NAMES[w], name)) return w;
    return 0;
}

static void factory(void)
{
    unsigned p;
    int t, s, i;
    memset(pat, 0, sizeof pat);
    for (p = 0; p < sizeof FACTORY / sizeof FACTORY[0]; p++) {
        for (t = 0; t < 3; t++)
            for (s = 0; s < STEPS; s++) {
                char c = FACTORY[p].drum[t][s];
                pat[p][t][s] = c == 'o' ? 1 : c == 'x' ? 2 : c == 'X' ? 3 : 0;
            }
        for (s = 0; s < STEPS; s++) {
            pat[p][BASS][s] = FACTORY[p].bass[s];
            pat[p][LEAD][s] = FACTORY[p].lead[s];
        }
        for (i = 0; i < 4; i++)
            if (FACTORY[p].vox[i].word)
                pat[p][VOX][FACTORY[p].vox[i].step] = (uint8_t)(word_number(FACTORY[p].vox[i].word) + 1);
    }
}

/* ---- the example's 16 sounds a track, six settings 0..255 ---- */
static const uint8_t SOUND[TRACKS][SOUNDS][SETTINGS_N] = {
    {{102, 128, 128, 60, 40, 40}, {70, 220, 90, 90, 10, 10}, {130, 100, 170, 40, 90, 110}, {40, 200, 50, 120, 0, 0},
     {120, 110, 200, 50, 230, 90}, {150, 50, 220, 20, 60, 220}, {220, 120, 60, 100, 20, 30}, {160, 70, 255, 110, 30, 0},
     {90, 40, 110, 30, 50, 60}, {60, 255, 120, 70, 60, 20}, {140, 160, 230, 80, 255, 120}, {100, 110, 70, 80, 0, 0},
     {190, 45, 140, 25, 100, 160}, {50, 150, 255, 160, 40, 0}, {115, 70, 150, 35, 70, 80}, {30, 255, 40, 200, 150, 0}},
    {{128, 128, 110, 150, 100, 0}, {255, 90, 0, 220, 0, 0}, {90, 170, 60, 90, 160, 0}, {150, 60, 150, 180, 60, 0},
     {20, 40, 255, 100, 40, 0}, {230, 255, 80, 120, 80, 0}, {40, 150, 30, 60, 220, 0}, {200, 110, 180, 255, 70, 0},
     {160, 140, 90, 20, 120, 0}, {255, 35, 0, 200, 0, 0}, {110, 120, 130, 170, 140, 0}, {120, 100, 70, 40, 90, 0},
     {180, 70, 220, 230, 30, 0}, {10, 120, 100, 0, 200, 0}, {255, 200, 0, 60, 0, 0}, {60, 20, 255, 255, 20, 0}},
    {{128, 100, 128, 0, 0, 0}, {255, 60, 100, 0, 0, 0}, {128, 100, 128, 200, 0, 0}, {200, 40, 220, 120, 0, 0},
     {60, 140, 160, 0, 0, 0}, {255, 20, 60, 255, 0, 0}, {100, 200, 255, 80, 0, 0}, {180, 80, 90, 160, 0, 0},
     {0, 120, 120, 0, 0, 0}, {220, 150, 200, 220, 0, 0}, {140, 30, 255, 40, 0, 0}, {255, 255, 255, 0, 0, 0},
     {90, 60, 60, 255, 0, 0}, {160, 110, 140, 100, 0, 0}, {40, 40, 200, 180, 0, 0}, {230, 90, 30, 60, 0, 0}},
    {{90, 150, 0, 110, 110, 110}, {80, 170, 128, 90, 120, 110}, {60, 60, 255, 140, 40, 80}, {110, 235, 0, 160, 220, 140},
     {70, 40, 128, 60, 0, 60}, {130, 120, 0, 30, 60, 40}, {100, 90, 255, 200, 160, 200}, {150, 200, 128, 50, 30, 110},
     {40, 130, 0, 180, 90, 160}, {180, 110, 0, 90, 70, 90}, {75, 190, 128, 25, 140, 230}, {120, 100, 255, 120, 255, 100},
     {50, 90, 128, 220, 60, 120}, {160, 220, 0, 20, 100, 60}, {85, 70, 255, 100, 10, 150}, {230, 60, 0, 128, 90, 100}},
    {{128, 100, 0, 60, 128, 128}, {60, 140, 128, 30, 128, 200}, {200, 120, 255, 200, 128, 180}, {150, 200, 128, 0, 255, 255},
     {80, 60, 255, 120, 0, 110}, {255, 160, 0, 160, 128, 90}, {20, 220, 128, 10, 255, 255}, {180, 80, 255, 255, 0, 220},
     {140, 120, 0, 40, 128, 50}, {70, 90, 255, 90, 128, 255}, {160, 180, 128, 120, 128, 120}, {40, 255, 0, 50, 255, 200},
     {255, 40, 128, 0, 128, 160}, {220, 100, 255, 255, 0, 140}, {30, 60, 128, 0, 128, 255}, {255, 255, 0, 220, 255, 100}},
    {{128, 128, 128, 0, 0, 0}, {60, 40, 150, 0, 0, 0}, {200, 230, 110, 0, 0, 0}, {128, 128, 40, 0, 0, 0},
     {90, 100, 230, 0, 0, 0}, {255, 200, 128, 0, 0, 0}, {20, 128, 128, 0, 0, 0}, {180, 128, 70, 0, 0, 0},
     {40, 0, 200, 0, 0, 0}, {230, 255, 90, 0, 0, 0}, {128, 60, 128, 0, 0, 0}, {128, 200, 128, 0, 0, 0},
     {200, 128, 220, 0, 0, 0}, {70, 128, 50, 0, 0, 0}, {160, 255, 60, 0, 0, 0}, {110, 80, 255, 0, 0, 0}},
};
static uint8_t snd[TRACKS][SETTINGS_N], sound_of[TRACKS];     /* the sounds in use, as bytes */

/* ---- the values ---- */
#define V_SND(t) (t)
#define V_P(t, i) (TRACKS + (t) * SETTINGS_N + (i))
enum {
    V_PLAY = TRACKS + TRACKS * SETTINGS_N, V_BPM, V_SWING, V_TRK, V_EVO, V_UNDO, V_CLR, V_LSAVE, V_LLOAD,
    V_LVL0, V_RSEND = V_LVL0 + TRACKS, V_DSEND, V_MUTE0, NV = V_MUTE0 + TRACKS
};
static int16_t V[NV + 1];
#define PRESET_V NV                                       /* the pattern */

/* a byte as its row shows it: 0..100, or one of three (the waves, the octave) */
static int three(int t, int i) { return (t == BASS && i == 2) || (t == LEAD && (i == 2 || i == 4)); }
static int shown(int t, int i, int b) { return three(t, i) ? (b <= 84 ? 0 : b <= 168 ? 1 : 2) : (b * 100 + 127) / 255; }

/* ---- sound: the audio context from here to "the host's calls" ---- */
static volatile int32_t param[TRACKS][SETTINGS_N];            /* Q24 0..1 */
static volatile uint8_t mute, playing;
static volatile uint8_t fired;
static volatile int pattern, queued = -1;
static volatile int32_t step_samples = 3809 << 16, swing;     /* Q16, Q24 */
static volatile int32_t lv[TRACKS];                            /* the levels, Q24 */

static struct { uint32_t ph, decay; int32_t bend, amp, click; } kick;
static struct { uint32_t ph, decay; int32_t noise, tone, last; } snare;
static struct { uint32_t m1, m2, decay; int32_t amp, last, last2; } hat;
static struct {
    struct xd_osc osc, sub;
    struct xd_svf filter;
    int32_t hz, goal;                                          /* Q16 */
    int32_t env, amp, level;                                   /* Q24 */
    int gate;
    uint8_t tied;
} bass;
static struct { struct xd_osc a, b; uint32_t decay; int32_t env, lp, level; } lead;
static struct xl_lpc vox;
static struct { int32_t left; int step; } seq = { 0, -1 };
static int16_t tape_buf[TAPE];
static struct xd_tape tape;
static int16_t synth[64];                                      /* bass, lead, voice and the echo: the DSP sends */

static int32_t note_of(int degree, int root)                   /* Q24 */
{
    static const uint8_t MINOR[7] = { 0, 2, 3, 5, 7, 8, 10 };
    int d = degree - 1;
    if (d < 0) d = 0;
    return (root + 12 * (d / 7) + MINOR[d % 7]) * X1;
}

static void trigger(int track, uint8_t v, int32_t len)          /* len: the step, Q16 samples */
{
    static const int32_t LEVEL[4] = { 0, XF(0.45), XF(0.8), X1 };
    switch (track) {
    case KICK:
        kick.amp = LEVEL[v & 3];
        kick.bend = X1;
        kick.ph = 0;
        kick.click = mx(param[KICK][5], LEVEL[v & 3]);
        kick.decay = xd_fall(XF(0.05) + mx(XF(0.85), param[KICK][1]));
        break;
    case SNARE:
        snare.noise = snare.tone = LEVEL[v & 3];
        snare.ph = 0;
        snare.decay = xd_fall(XF(0.04) + mx(XF(0.5), param[SNARE][1]));
        break;
    case HAT:
        hat.amp = LEVEL[v & 3];
        hat.decay = xd_fall((v & 3) == 3 ? XF(0.08) + mx(XF(0.7), param[HAT][2]) : XF(0.015) + mx(XF(0.1), param[HAT][1]));
        break;
    case BASS:
        bass.goal = xd_note_hz(note_of(v & DEGREE, 33));
        bass.level = v & ACCENT ? X1 : XF(0.7);
        if (!bass.tied) { bass.hz = bass.goal; bass.env = v & ACCENT ? X1 : XF(0.65); }
        bass.tied = (v & SLIDE) != 0;
        bass.gate = mx(len, bass.tied ? XF(1.3) : XF(0.6)) >> 16;
        break;
    case LEAD: {
        int32_t oct = param[LEAD][4];
        int32_t hz = xd_note_hz(note_of(v & DEGREE, oct < XF(0.33) ? 45 : oct < XF(0.66) ? 57 : 69));
        int32_t d = m31(hz, mx(XF(0.012), param[LEAD][3]) << 7);   /* hz x detune */
        lead.a.inc = xd_hz_inc(hz + d);
        lead.b.inc = xd_hz_inc(hz - d);
        lead.env = X1;
        lead.level = v & ACCENT ? X1 : XF(0.7);
        lead.decay = xd_fall((v & SLIDE ? XF(0.5) : XF(0.08)) + mx(XF(0.6), param[LEAD][0]));
        break;
    }
    default:
        xl_lpc_say(&vox, &WORD_DATA[WORD_AT[(v - 1) % WORD_COUNT]]);
    }
    fired |= (uint8_t)(1u << track);
}

static void next_step(void)
{
    int32_t len;
    int t;
    seq.step = (seq.step + 1) & (STEPS - 1);
    if (seq.step == 0 && queued >= 0) { pattern = queued; queued = -1; }
    len = m31(step_samples, (X1 + (seq.step & 1 ? -swing : swing)) * 64) * 2;   /* x (1 -+ swing) */
    seq.left += len;
    for (t = 0; t < TRACKS; t++) {
        uint8_t v = pat[pattern][t][seq.step];
        if (v && !(mute >> t & 1)) trigger(t, v, len);
    }
}

static int32_t wet_now, wet_prev, half_send, echo_step;
static int alt;

static void gr_fx(struct xeng_fx *o)                /* the echo, on the DSP */
{
    o->bpm = V[V_BPM];
    o->dly_sync = 6;                                    /* 1/8. = 1.5 steps */
    o->dly_fb = 45;
    o->dly_damp = 20;
    o->rev_size = 60;
    o->rev_damp = 40;
}

static void render(int16_t *out, int n)
{
    int i, run = playing;
    int32_t kick_drop = 8 * param[KICK][2], kick_drive = X1 + 4 * param[KICK][4];
    uint32_t kick_inc = xd_hz_inc((30 << 16) + (param[KICK][0] >> 8) * 70);
    uint32_t kick_fall = xd_fall(XF(0.004) + mx(XF(0.08), param[KICK][3]));
    int32_t snare_mix = param[SNARE][0], snare_bright = param[SNARE][3];
    int32_t sn_noise = XF(0.35) + mx(XF(0.65), snare_mix), sn_body = X1 - mx(XF(0.7), snare_mix);
    uint32_t snare_inc = xd_hz_inc((140 << 16) + (param[SNARE][2] >> 8) * 200);
    uint32_t snare_snap = xd_fall(XF(0.02) + mx(XF(0.2), param[SNARE][4]));
    int32_t hat_tone = param[HAT][0], hat_metal = param[HAT][3];
    uint32_t hat_i1 = xd_hz_inc(5417 << 16), hat_i2 = xd_hz_inc(8161 << 16);
    int32_t wave = param[BASS][2], sub, e16, send, lead_open, glide, bass_drive, echo, ck, cs, ch, cb, cl, cv;
    uint32_t hz16, bass_fall;
    bass.osc.wave = wave >= XF(0.33) && wave < XF(0.66) ? XW_SQUARE : XW_SAW;
    sub = wave >= XF(0.66) ? XF(0.6) : 0;
    e16 = (5 * param[BASS][0] + mx(bass.env, X1 + 4 * param[BASS][1])) >> 8;      /* octaves over 70 Hz, Q16 */
    hz16 = xd_exp2u(e16 + 401689, 16);                                              /* + log2 70 */
    if (hz16 > (9000u << 16)) hz16 = 9000u << 16;
    xd_svf_set(&bass.filter, (int32_t)hz16, XF(0.25) + mx(XF(0.7), param[BASS][1]));
    bass_fall = xd_fall(XF(0.05) + mx(XF(0.6), param[BASS][3]));
    bass_drive = X1 + 3 * param[BASS][4];
    glide = C31(0.0005) + m31(C31(0.006), (X1 - param[BASS][5]) * 128);
    wave = param[LEAD][2];
    lead.a.wave = wave >= XF(0.33) && wave < XF(0.66) ? XW_SQUARE : XW_SAW;
    lead.b.wave = wave >= XF(0.66) ? XW_SAW : XW_SQUARE;
    send = param[LEAD][1];
    if (!xh_int_fx) xh_fx_send(0, mx(XF(0.6), xclamp(send + XF(0.25), 0, X1)));   /* the lead, the voice: the DSP's echo */
    lead_open = XF(0.02) + mx(XF(0.3), param[LEAD][5]);
    vox.hz = xd_note_hz(45 * X1 + 24 * (param[VOX][0] - X1 / 2));
    vox.ratio = xd_exp2(mx(param[VOX][1] - X1 / 2, XF(1.2)));
    vox.speed = xd_exp2(2 * (param[VOX][2] - X1 / 2));
    xl_lpc_block(&vox);
    {                                                       /* three steps at the effects' 16 kHz; held unless it moved */
        int32_t drift = step_samples - echo_step;
        if (drift > m31(echo_step, C31(0.02)) || drift < -m31(echo_step, C31(0.02))) echo_step = step_samples;
    }
    echo = echo_step + echo_step / 2;
    if (echo > (TAPE - 2) << 16) echo = echo_step;
    if (echo > (TAPE - 2) << 16) echo = (TAPE - 2) << 16;
    ck = mx(XF(0.7), lv[KICK]); cs = mx(XF(0.7), lv[SNARE]); ch = mx(XF(0.3), lv[HAT]);
    cb = mx(XF(0.45), lv[BASS]); cl = mx(XF(0.4), lv[LEAD]); cv = mx(XF(1.6), lv[VOX]);

    for (i = 0; i < n; i++) {
        int32_t white, k, sn, src, h1, h2, h, raw, b, l, v, syn, dry, to_echo, w, y, kenv;
        if (run) {
            seq.left -= 65536;
            if (seq.left <= 0) next_step();
        }
        white = xd_rand();

        /* kick: a sine that drops in pitch, a click on top, driven */
        kick.bend = m31(kick.bend, (int32_t)kick_fall);
        kick.ph += kick_inc + (uint32_t)(m31((int32_t)kick_inc, mx(kick_drop, kick.bend)) * 128);
        k = xd_softclip(mx(mx(xd_sin(kick.ph), kick.amp), kick_drive)) + mx(mx(white, kick.click), XF(0.4));
        kick.amp = m31(kick.amp, (int32_t)kick.decay);
        kick.click = m31(kick.click, C31(0.985));

        /* snare: noise and a short tone */
        snare.ph += snare_inc + (uint32_t)(m31((int32_t)snare_inc, snare.tone) * 128);
        sn = mx(mx(white - mx(snare_bright, snare.last), snare.noise), sn_noise) + mx(mx(xd_sin(snare.ph), snare.tone), sn_body);
        snare.last = white;
        snare.noise = m31(snare.noise, (int32_t)snare.decay);
        snare.tone = m31(snare.tone, (int32_t)snare_snap);

        /* hat: noise, or two clashing square waves, the low end taken out twice */
        hat.m1 += hat_i1;
        hat.m2 += hat_i2;
        src = ((hat.m1 ^ hat.m2) & 0x80000000u) ? -XF(0.7) : XF(0.7);
        src = white + mx(src - white, hat_metal);
        h1 = src - hat.last;
        h2 = h1 - hat.last2;
        hat.last = src;
        hat.last2 = h1;
        h = mx(h1 + mx(h2 - h1, hat_tone), hat.amp);
        hat.amp = m31(hat.amp, (int32_t)hat.decay);

        /* bass: a wave into a resonant filter the envelope opens */
        if (bass.gate > 0) bass.gate--;
        bass.hz += m31(bass.goal - bass.hz, glide);
        bass.osc.inc = xd_hz_inc(bass.hz);
        bass.sub.inc = bass.osc.inc >> 1;
        bass.amp += m31((bass.gate > 0 ? bass.level : 0) - bass.amp, C31(0.006));
        bass.env = m31(bass.env, (int32_t)bass_fall);
        raw = xd_osc_next(&bass.osc);
        raw += mx(sub, xd_osc_next(&bass.sub));
        b = mx(xd_softclip(mx(xd_svf_next(&bass.filter, raw), bass_drive)), bass.amp);
        kenv = kick.amp > X1 ? X1 : kick.amp;
        b = mx(b, X1 - mx(XF(0.55), kenv));                  /* the kick pushes the bass down */

        /* lead: two detuned waves, a pluck */
        l = (xd_osc_next(&lead.a) + xd_osc_next(&lead.b)) / 2;
        lead.lp += mx(l - lead.lp, lead_open + lead.env / 2);
        l = mx(mx(lead.lp, lead.env), lead.level);
        lead.env = m31(lead.env, (int32_t)lead.decay);

        v = xl_lpc_next(&vox);

        syn = mx(cb, b) + mx(cl, l) + mx(cv, v);
        dry = mx(ck, k) + mx(cs, sn) + mx(ch, h) + syn;
        to_echo = mx(l, send) + mx(mx(v, XF(1.6)), XF(0.35)) + mx(sn, XF(0.08));
        if (!xh_int_fx) w = 0;                               /* the echo: the DSP's (xh_fx_send) */
        else if ((alt ^= 1)) {                               /* the echo: every second sample */
            half_send = to_echo;
            w = (wet_prev + wet_now) / 2;
        } else {
            int32_t d;
            wet_prev = wet_now;
            d = xd_tape_read(&tape, echo);
            xd_tape_write(&tape, (half_send + to_echo) / 2 + mx(d, XF(0.45)));
            wet_now = mx(d, XF(0.6));
            w = wet_prev;
        }
        y = dry + w;
        out[i] = (int16_t)m31(xd_softclip(mx(y, XF(0.75))), 30000 << 7);
        synth[i] = (int16_t)xclamp(m31(mx(syn + w, XF(0.75)), 30000 << 7), -32768, 32767);
    }
}

/* ---- editing (the UI task) ---- */
static struct { uint8_t pattern, track, step, old; } undo[32];
static int undo_n;
static uint32_t rnd_s = 0x6A09E667;

static void change(int track, int step, uint8_t v)
{
    int i;
    if (undo_n == 32) { for (i = 1; i < 32; i++) undo[i - 1] = undo[i]; undo_n--; }
    undo[undo_n].pattern = (uint8_t)pattern;
    undo[undo_n].track = (uint8_t)track;
    undo[undo_n].step = (uint8_t)step;
    undo[undo_n].old = pat[pattern][track][step];
    undo_n++;
    pat[pattern][track][step] = v;
}

static int dice(int n) { rnd_s ^= rnd_s << 13; rnd_s ^= rnd_s >> 17; rnd_s ^= rnd_s << 5; return (int)((rnd_s >> 8) % (uint32_t)n); }

static void evolve(int track)                              /* one small random change, as the example's */
{
    static const uint8_t NICE[6] = { 1, 3, 5, 8, 10, 12 };
    int s = dice(STEPS);
    uint8_t v = pat[pattern][track][s];
    if (track <= HAT) {
        if (track == KICK && !(s & 3) && v) return;          /* the four on the floor stays */
        change(track, s, v ? 0 : (uint8_t)(1 + dice(3)));
    } else if (track == VOX) {
        change(track, s, v ? 0 : (uint8_t)(1 + dice(WORD_COUNT)));
    } else if (!v) {
        change(track, s, NICE[dice(6)]);
    } else {
        int kind = dice(5), d = v & DEGREE;
        if (kind == 0) change(track, s, 0);
        else if (kind == 1) change(track, s, v ^ ACCENT);
        else if (kind == 2) change(track, s, v ^ SLIDE);
        else {
            d += dice(5) - 2;
            change(track, s, (uint8_t)((v & ~DEGREE) | xclamp(d, 1, DEGREES)));
        }
    }
}

static void revert(void)
{
    if (!undo_n) return;
    undo_n--;
    pat[undo[undo_n].pattern][undo[undo_n].track][undo[undo_n].step] = undo[undo_n].old;
}

/* ---- the host's calls ---- */
static int16_t act_seen[3], bpm_seen;

static void use_sound(int t, int n)
{
    int i;
    sound_of[t] = (uint8_t)n;
    for (i = 0; i < SETTINGS_N; i++) snd[t][i] = SOUND[t][n][i];
    for (i = 0; i < SETTINGS_N; i++) V[V_P(t, i)] = (int16_t)shown(t, i, snd[t][i]);
    V[V_SND(t)] = (int16_t)n;
}

static void quiet(void)
{
    bass.gate = 0;
}

static void gr_apply(void)
{
    int t, i;
    for (t = 0; t < TRACKS; t++) {
        if (V[V_SND(t)] != sound_of[t]) use_sound(t, xclamp(V[V_SND(t)], 0, SOUNDS - 1));
        for (i = 0; i < SETTINGS_N; i++) {
            if (V[V_P(t, i)] != shown(t, i, snd[t][i]))      /* the row changed: its byte */
                snd[t][i] = (uint8_t)(three(t, i) ? (V[V_P(t, i)] == 0 ? 0 : V[V_P(t, i)] == 1 ? 128 : 255)
                                      : (V[V_P(t, i)] * 255 + 50) / 100);
            param[t][i] = snd[t][i] * (X1 / 255);
        }
        lv[t] = xpct(V[V_LVL0 + t]);
    }
    mute = 0;
    for (t = 0; t < TRACKS; t++) if (V[V_MUTE0 + t]) mute |= (uint8_t)(1u << t);
    swing = V[V_SWING] * (X1 / 200);                        /* 0..80 % = 0..0.4 */
    if (V[V_BPM] != bpm_seen) {
        bpm_seen = V[V_BPM];
        step_samples = (int32_t)(((uint32_t)32000 * 15 << 8) / (uint32_t)V[V_BPM] << 8);
    }
    xh_send(1, V[V_RSEND] * 32767 / 100, V[V_DSEND] * 32767 / 100);
    if (V[PRESET_V] != pattern) {
        if (playing) queued = V[PRESET_V];                   /* at the end of the bar */
        else pattern = V[PRESET_V];
    }
    if (V[V_PLAY] != playing) {
        if (V[V_PLAY]) { seq.step = -1; seq.left = 0; }
        else quiet();
        playing = (uint8_t)V[V_PLAY];
    }
    if (V[V_EVO] != act_seen[0]) { act_seen[0] = V[V_EVO]; if (act_seen[0]) evolve(xclamp(V[V_TRK], 0, TRACKS - 1)); }
    if (V[V_UNDO] != act_seen[1]) { act_seen[1] = V[V_UNDO]; if (act_seen[1]) revert(); }
    if (V[V_CLR] != act_seen[2]) {
        int s, tr = xclamp(V[V_TRK], 0, TRACKS - 1);
        act_seen[2] = V[V_CLR];
        if (act_seen[2])
            for (s = 0; s < STEPS; s++) if (pat[pattern][tr][s]) change(tr, s, 0);
    }
}

static void gr_preset(int n) { V[PRESET_V] = (int16_t)xclamp(n, 0, PATTERNS - 1); gr_apply(); }

static void gr_key(int note, int vel) { (void)note; (void)vel; }

static void gr_stop(void)
{
    playing = 0;
    V[V_PLAY] = 0;
    quiet();
}

static void gr_control(int c, int v)
{
    if (c == XC_PLAY) {
        if (playing) gr_stop();
        else { seq.step = -1; seq.left = 0; playing = 1; V[V_PLAY] = 1; }
    }
    if (c == XC_PAD && (v & 0x100) && (v & 0xff) < TRACKS) {   /* pads 1..6: the tracks on / off */
        int t = v & 0xff;
        V[V_MUTE0 + t] = (int16_t)!V[V_MUTE0 + t];
        mute ^= (uint8_t)(1u << t);
    }
}

static int gr_pad_leds(void)                                   /* lit: the track sounds */
{
    int t, m = 0;
    for (t = 0; t < TRACKS; t++) if (!V[V_MUTE0 + t]) m |= 1 << t;
    return m;
}

static void gr_reset(void)
{
    int t;
    memset(&kick, 0, sizeof kick);
    memset(&snare, 0, sizeof snare);
    memset(&hat, 0, sizeof hat);
    memset(&bass, 0, sizeof bass);
    bass.osc.wave = XW_SAW;
    bass.sub.wave = XW_SQUARE;
    memset(&lead, 0, sizeof lead);
    lead.a.wave = XW_SAW;
    lead.b.wave = XW_SQUARE;
    memset(&vox, 0, sizeof vox);
    xl_lpc_init(&vox);
    seq.left = 0;
    seq.step = -1;
    wet_now = wet_prev = half_send = echo_step = 0;
    alt = 0;
    xd_tape_init(&tape, tape_buf, TAPE);
    factory();
    memset(V, 0, sizeof V);
    for (t = 0; t < TRACKS; t++) { use_sound(t, 0); V[V_LVL0 + t] = 100; }
    V[V_BPM] = 126;
    bpm_seen = 126;
    step_samples = 3809 << 16;                               /* the example's at power on */
    V[V_TRK] = BASS;
    V[V_RSEND] = 15;
    act_seen[0] = act_seen[1] = act_seen[2] = 0;
    undo_n = 0;
    pattern = 0;
    queued = -1;
    playing = 0;
    gr_apply();
}

static const struct xsdk SDK = { gr_reset, gr_preset, gr_apply, gr_key, gr_stop, render, gr_control, synth, 0, 1 };   /* dry: no analog filter */
static void gr_init(uint32_t rate) { (void)rate; xh_start(&SDK); }
static int gr_busy(void) { return playing; }

/* patterns and the sounds: saved with the values */
static int gr_save(uint8_t *b, int max)
{
    int n = (int)(sizeof pat + sizeof snd + sizeof sound_of);
    if (n > max) return 0;
    memcpy(b, pat, sizeof pat);
    memcpy(b + sizeof pat, snd, sizeof snd);
    memcpy(b + sizeof pat + sizeof snd, sound_of, sizeof sound_of);
    return n;
}

static void gr_load(const uint8_t *b, int n)
{
    int t, i;
    if (n < (int)(sizeof pat + sizeof snd + sizeof sound_of)) return;
    memcpy(pat, b, sizeof pat);
    memcpy(snd, b + sizeof pat, sizeof snd);
    memcpy(sound_of, b + sizeof pat + sizeof snd, sizeof sound_of);
    for (t = 0; t < TRACKS; t++) {                           /* the rows as the bytes say */
        if (sound_of[t] >= SOUNDS) sound_of[t] = 0;
        V[V_SND(t)] = sound_of[t];
        for (i = 0; i < SETTINGS_N; i++) V[V_P(t, i)] = (int16_t)shown(t, i, snd[t][i]);
    }
    pattern = xclamp(V[PRESET_V], 0, PATTERNS - 1);
}

/* one pattern on its own: "GRL1", six tracks of 16 steps */
static int line_save(uint8_t *b, int max)
{
    int n = 4 + (int)sizeof pat[0];
    if (n > max) return 0;
    memcpy(b, "GRL1", 4);
    memcpy(b + 4, pat[pattern], sizeof pat[0]);
    return n;
}

static int line_load(const uint8_t *b, int n)
{
    if (n < 4 + (int)sizeof pat[0] || memcmp(b, "GRL1", 4)) return 0;
    memcpy(pat[pattern], b + 4, sizeof pat[0]);
    return 1;
}

/* ---- pages ---- */
static const char *const TRACK_NAMES[TRACKS] = { "kick", "snare", "hat", "bass", "lead", "voice" };
static const char *const BWAVES[3] = { "saw", "square", "saw+sub" };
static const char *const LWAVES[3] = { "saw+sq", "squares", "saws" };
static const char *const OCTS[3] = { "low", "mid", "high" };

static const struct xeng_item SEQ_ITEMS[] = {
    { "play", V_PLAY, 0, 1, X_PLAY }, { "pattern", PRESET_V, 0, PATTERNS - 1, PAT_NAMES }, { "tempo", V_BPM, 60, 200, 0 },
    { "swing", V_SWING, 0, 80, 0 }, { "track", V_TRK, 0, TRACKS - 1, TRACK_NAMES }, { "evolve", V_EVO, 0, 0, XENG_ACTION },
    { "undo", V_UNDO, 0, 0, XENG_ACTION }, { "clear track", V_CLR, 0, 0, XENG_ACTION },
    { "save pattern", V_LSAVE, 0, 0, XENG_LSAVE }, { "load pattern", V_LLOAD, 0, 0, XENG_LLOAD },
};
static const struct xeng_item DRUM_ITEMS[] = {
    { "kick sound", V_SND(KICK), 0, 15, X_NUM }, { "kick tune", V_P(KICK, 0), 0, 100, 0 }, { "kick length", V_P(KICK, 1), 0, 100, 0 },
    { "kick drop", V_P(KICK, 2), 0, 100, 0 }, { "drop time", V_P(KICK, 3), 0, 100, 0 }, { "kick drive", V_P(KICK, 4), 0, 100, 0 },
    { "kick click", V_P(KICK, 5), 0, 100, 0 },
    { "snare sound", V_SND(SNARE), 0, 15, X_NUM }, { "body/noise", V_P(SNARE, 0), 0, 100, 0 }, { "snare len", V_P(SNARE, 1), 0, 100, 0 },
    { "snare pitch", V_P(SNARE, 2), 0, 100, 0 }, { "brightness", V_P(SNARE, 3), 0, 100, 0 }, { "body length", V_P(SNARE, 4), 0, 100, 0 },
    { "hat sound", V_SND(HAT), 0, 15, X_NUM }, { "hat tone", V_P(HAT, 0), 0, 100, 0 }, { "hat length", V_P(HAT, 1), 0, 100, 0 },
    { "open length", V_P(HAT, 2), 0, 100, 0 }, { "hat metal", V_P(HAT, 3), 0, 100, 0 },
};
static const struct xeng_item SYNTH_ITEMS[] = {
    { "bass sound", V_SND(BASS), 0, 15, X_NUM }, { "bass cutoff", V_P(BASS, 0), 0, 100, 0 }, { "bass acid", V_P(BASS, 1), 0, 100, 0 },
    { "bass wave", V_P(BASS, 2), 0, 2, BWAVES }, { "bass env", V_P(BASS, 3), 0, 100, 0 }, { "bass drive", V_P(BASS, 4), 0, 100, 0 },
    { "bass glide", V_P(BASS, 5), 0, 100, 0 },
    { "lead sound", V_SND(LEAD), 0, 15, X_NUM }, { "lead length", V_P(LEAD, 0), 0, 100, 0 }, { "lead echo", V_P(LEAD, 1), 0, 100, 0 },
    { "lead wave", V_P(LEAD, 2), 0, 2, LWAVES }, { "lead detune", V_P(LEAD, 3), 0, 100, 0 }, { "lead octave", V_P(LEAD, 4), 0, 2, OCTS },
    { "lead bright", V_P(LEAD, 5), 0, 100, 0 },
    { "voice sound", V_SND(VOX), 0, 15, X_NUM }, { "voice pitch", V_P(VOX, 0), 0, 100, 0 }, { "mouth size", V_P(VOX, 1), 0, 100, 0 },
    { "slowness", V_P(VOX, 2), 0, 100, 0 },
};
static const struct xeng_item MIX_ITEMS[] = {
    { "kick level", V_LVL0 + KICK, 0, 100, 0 }, { "snare level", V_LVL0 + SNARE, 0, 100, 0 }, { "hat level", V_LVL0 + HAT, 0, 100, 0 },
    { "bass level", V_LVL0 + BASS, 0, 100, 0 }, { "lead level", V_LVL0 + LEAD, 0, 100, 0 }, { "voice level", V_LVL0 + VOX, 0, 100, 0 },
    { "rev send", V_RSEND, 0, 100, 0 }, { "dly send", V_DSEND, 0, 100, 0 },
    { "kick mute", V_MUTE0 + KICK, 0, 1, X_ONOFF }, { "snare mute", V_MUTE0 + SNARE, 0, 1, X_ONOFF }, { "hat mute", V_MUTE0 + HAT, 0, 1, X_ONOFF },
    { "bass mute", V_MUTE0 + BASS, 0, 1, X_ONOFF }, { "lead mute", V_MUTE0 + LEAD, 0, 1, X_ONOFF }, { "voice mute", V_MUTE0 + VOX, 0, 1, X_ONOFF },
};
/* faders 1..6: the levels, over the pads that mute the tracks (no analog filter: 7, 8 free) */
static const struct xeng_item FADERS[] = {
    { "kick level", V_LVL0 + KICK, 0, 100, 0 }, { "snare level", V_LVL0 + SNARE, 0, 100, 0 }, { "hat level", V_LVL0 + HAT, 0, 100, 0 },
    { "bass level", V_LVL0 + BASS, 0, 100, 0 }, { "lead level", V_LVL0 + LEAD, 0, 100, 0 }, { "voice level", V_LVL0 + VOX, 0, 100, 0 },
};
/* the REVERB knobs: the sends, then what is most played with */
static const struct xeng_item REV_KNOBS[] = {
    { "rev send", V_RSEND, 0, 100, 0 }, { "dly send", V_DSEND, 0, 100, 0 }, { "lead echo", V_P(LEAD, 1), 0, 100, 0 },
    { "bass cutoff", V_P(BASS, 0), 0, 100, 0 }, { "bass acid", V_P(BASS, 1), 0, 100, 0 }, { "swing", V_SWING, 0, 80, 0 },
    { "kick tune", V_P(KICK, 0), 0, 100, 0 }, { "voice pitch", V_P(VOX, 0), 0, 100, 0 },
};

#if XUI
#include <stdio.h>
#include "kernel.h"
#include "uikit.h"

static int cur_step, cur_track = BASS;
static const uint8_t FRESH[TRACKS] = { 2, 2, 2, 1, 8, 1 };

static void value(int d)                                     /* the cell's value: level, degree, word */
{
    uint8_t v = pat[pattern][cur_track][cur_step];
    if (!v) { change(cur_track, cur_step, FRESH[cur_track]); return; }
    if (cur_track <= HAT) v = (uint8_t)xclamp(v + d, 1, 3);
    else if (cur_track == VOX) v = (uint8_t)(((v - 1 + d) % WORD_COUNT + WORD_COUNT) % WORD_COUNT + 1);
    else v = (uint8_t)((v & ~DEGREE) | xclamp((v & DEGREE) + d, 1, DEGREES));
    change(cur_track, cur_step, v);
}

static void toggle(int t, int s)
{
    uint8_t v = pat[pattern][t][s];
    change(t, s, v ? 0 : FRESH[t]);
}

static void steps_draw(void)                                 /* 6 rows of 6 px, then the cell's line */
{
    static const char *const LV[4] = { "-", "soft", "norm", "acc" };
    static const char *const NN[7] = { "A", "B", "C", "D", "E", "F", "G" };
    int s, t;
    uint8_t v = pat[pattern][cur_track][cur_step];
    char line[28], val[16];
    for (t = 0; t < TRACKS; t++) {
        int y = 8 + t * 6;
        for (s = 0; s < STEPS; s++) {
            uint8_t c = pat[pattern][t][s];
            int x = s * 8;
            if (c) {
                int h = t <= HAT ? 1 + (c & 3) : 4;
                gfx_fill(x + 1, y + 5 - h, 6, h, 1);
                if (t >= BASS && t <= LEAD && (c & ACCENT)) gfx_pixel(x + 1, y, 1);
                if (t >= BASS && t <= LEAD && (c & SLIDE)) gfx_fill(x + 6, y + 1, 2, 1, 1);
            } else gfx_pixel(x + 4, y + 3, 1);
        }
        if (V[V_MUTE0 + t]) gfx_fill(0, y + 2, 1, 1, 0);
    }
    gfx_invert(cur_step * 8, 8 + cur_track * 6, 8, 6);
    if (!v) snprintf(val, sizeof val, "-");
    else if (cur_track <= HAT) snprintf(val, sizeof val, "%s", LV[v & 3]);
    else if (cur_track == VOX) snprintf(val, sizeof val, "%.10s", WORD_NAMES[(v - 1) % WORD_COUNT]);
    else {
        int d = (v & DEGREE) - 1;
        snprintf(val, sizeof val, "%s%d%s%s", NN[d % 7], d / 7 + 1, v & ACCENT ? " A" : "", v & SLIDE ? " S" : "");
    }
    snprintf(line, sizeof line, "%02d %-5s %s", cur_step + 1, TRACK_NAMES[cur_track], val);
    gfx_text(0, 48, line);
}

static int steps_event(const struct panel_event *e)
{
    if (e->type == EV_JOG && e->value) { cur_step = (cur_step + e->value + 16 * 4) & 15; return 0; }
    if (ui_pressed_rep(e, K_REW)) { cur_track = (cur_track + TRACKS - 1) % TRACKS; return 0; }
    if (ui_pressed_rep(e, K_FFWD)) { cur_track = (cur_track + 1) % TRACKS; return 0; }
    if (e->type == EV_PRESS && e->code == K_REC) { toggle(cur_track, cur_step); return 1; }
    if (ui_pressed_rep(e, K_UNREDO)) { value(1); return 1; }
    if (ui_pressed_rep(e, K_IO)) { value(-1); return 1; }
    if (e->type == EV_PRESS && e->code == K_REPEAT) {         /* accent, slide, both, neither */
        uint8_t v = pat[pattern][cur_track][cur_step];
        if (v && cur_track >= BASS && cur_track <= LEAD)
            change(cur_track, cur_step, (uint8_t)((v & DEGREE) | (((v >> 6) + 1) & 3) << 6));
        return 1;
    }
    if (e->type == EV_PRESS && e->code >= K_REC1 && e->code <= K_REC8) {
        int s = (cur_step & 8) + (e->code - K_REC1);
        cur_step = s;
        toggle(cur_track, s);
        return 1;
    }
    if (e->code >= K_REC1 && e->code <= K_REC8) return 1;
    return 0;
}

static void gr_status(char *b, int n)
{
    snprintf(b, (size_t)n, "pat %d %dbpm %s", (queued >= 0 ? queued : pattern) + 1, V[V_BPM], playing ? "play" : "stop");
}

static void gr_draw(int y0, int y1)                          /* HOME: the six tracks */
{
    int s, t, h = (y1 - y0 + 1) / TRACKS;
    for (t = 0; t < TRACKS; t++)
        for (s = 0; s < STEPS; s++)
            if (pat[pattern][t][s]) gfx_fill(s * 8 + 1, y0 + t * h, 6, V[V_MUTE0 + t] ? 1 : h - 1, 1);
}
#define GR_UI gr_status, gr_draw
#define STEPS_PAGE { "STEPS", 0, 0, steps_draw, steps_event }
#else
#define GR_UI 0, 0
#define STEPS_PAGE { "STEPS", 0, 0, 0, 0 }
#endif

static const struct xeng_page PAGES[] = {
    XPAGE("SEQ", SEQ_ITEMS), STEPS_PAGE, XPAGE("DRUMS", DRUM_ITEMS), XPAGE("SYNTH", SYNTH_ITEMS),
    { 0, 0, 0, 0, 0 }, XPAGE("MIX", MIX_ITEMS),                /* METRO: none; EQ: MIX */
};

const struct xeng xeng_groove = {
    "GROOVE", PAGES, XNPAGES(PAGES), PAT_NAMES, PATTERNS, V, NV + 1,
    gr_init, xh_preset, xh_apply, xh_post, xh_render, gr_busy, gr_fx, GR_UI, gr_save, gr_load, 1,
    REV_KNOBS, 8, FADERS, 6, XENG_NO_FILTER, V_BPM + 1, line_save, line_load, gr_pad_leds,
};
