/*
 * ACID: the JT-4000 SDK's examples/acid (a TB-303 style bass line with a kick
 * and a hat) in fixed point, 32 kHz, through eng/xhost.c.
 *
 * The sound follows the example line by line (render below).  The panel is
 * the DP-008EX's: pages of values as the JT-4000 engine's, and STEPS, a grid
 * of the 16 steps by six layers (note, accent, slide, octave, kick, hat).
 * Pads 1..3 turn the bass, the kick and the hats on and off (lit: on); the
 * transpose is SEQ's.  Each pattern keeps its own bass sound, as in the
 * example: SOUND shows the one of the pattern playing.
 *
 * The DSP effects (REVERB key, as everywhere) get the output on the send
 * bus (the bass and its echo, not the drums), besides the example's own
 * echo: MIX (the EQ key) has the levels (also faders 1..4: bass, kick, hat,
 * kick duck; 5, 6 kick tune, length; 7, 8 the bass filter's cutoff, resonance)
 * and the sends.  The REVERB knobs: rev send,
 * dly send, echo, drive, slide time, hat dly (the hats into the DSP
 * delay, send B), hat length, hat tone.
 * SEQ has all the pattern's rows: which, random bass line / kick / hats
 * (REC: a new one in the factory's style), save and load (/JT4000/ACID/).
 */
#include <string.h>
#include "xport.h"

enum { NOTE, ACC, SLD, OCT, KICK, HAT, LAYERS };
#define STEPS 16
#define PATTERNS 16
#define TAPE 8192

#define GATE 0x10
#define ACCENT 0x20
#define SLIDE 0x40
#define UP 0x01
#define DOWN 0x02
typedef struct { uint8_t note, flags, octave, kick, hat; } step_t;
static step_t pat[PATTERNS][STEPS];

static const struct { const char *note, *accent, *slide, *octave, *kick, *hat; } FACTORY[] = {
    {"cc.cDc.ccGc.Acd.", "..x...x..x....x.", "....x....x......", "..^....^..^.....", "x...x...x...x...", "..x...x...x...X."},
    {"c.cc.Dcc.cgc.fDc", "x.....x...x....x", "...x.....x..x...", ".^..v......^....", "x...x...x...x...", "oxoxoxoXoxoxoxoX"},
    {"aaaa.aga.aaC.aea", "...x....x..x....", "..x...x......x..", "....^......^..v.", "x...x...x...x.o.", "..X...X...X...X."},
    {"c.D.f.c.c.A.g.D.", "x.......x.x.....", "..x.......x...x.", "......^.....v...", "x..x..x...x..x..", "x.x.x.x.x.x.x.xX"},
    {"ccccDDffggffDDcc", "x...x...x...x...", ".x.x.x.x.x.x.x.x", "........^^......", "x...x...x...x...", "..x...x...x...x."},
    {"e.eE.eb.e.ed.egA", "..x....x...x...x", "...x......x...x.", ".^....v...^.....", "x.....x...x.....", "x.o.x.o.x.o.x.oX"},
    {"f.ff.fGf.fCf.fDf", "x..x..x..x..x..x", ".....x.....x....", "..^.....^.....v.", "x...x...x...x...", "oxoXoxoXoxoXoxoX"},
    {"d.d.d.dd.d.dFdad", "......x.....x.x.", "......x.......x.", "..v...^...v.....", "x...x...x...x..x", "..x...x...x.X.x."},
};

static void factory(void)
{
    static const char LETTERS[] = "cCdDefFgGaAbx";
    unsigned p;
    int s, i;
    memset(pat, 0, sizeof pat);
    for (p = 0; p < sizeof FACTORY / sizeof FACTORY[0]; p++)
        for (s = 0; s < STEPS; s++) {
            step_t *st = &pat[p][s];
            char k = FACTORY[p].kick[s], h = FACTORY[p].hat[s];
            for (i = 0; i < 13; i++)
                if (FACTORY[p].note[s] == LETTERS[i]) { st->note = (uint8_t)i; st->flags = GATE; }
            if (FACTORY[p].accent[s] == 'x') st->flags |= ACCENT;
            if (FACTORY[p].slide[s] == 'x') st->flags |= SLIDE;
            st->octave = FACTORY[p].octave[s] == '^' ? UP : FACTORY[p].octave[s] == 'v' ? DOWN : 0;
            st->kick = k == 'o' ? 1 : k == 'x' ? 2 : k == 'X' ? 3 : 0;
            st->hat = h == 'o' ? 1 : h == 'x' ? 2 : h == 'X' ? 3 : 0;
        }
}

/* ---- the values the pages edit ---- */
enum {
    V_TUNE, V_WAVE, V_CUT, V_RESO, V_ENV, V_DECAY, V_ACC, V_SLIDE, V_DRIVE, V_ECHO,   /* the bass sound */
    V_KTUNE, V_KLEN, V_HTONE, V_HLEN, V_KMUTE, V_HMUTE,
    V_PLAY, V_PAT, V_BPM, V_SWING, V_TRANS, V_FILT,
    V_RSEND, V_DSEND, V_RSYN, V_RKICK, V_RHAT, V_LSAVE, V_LLOAD,
    V_LBASS, V_LKICK, V_LHAT, V_DUCK, V_BMUTE,
    V_HDLY,                                                             /* the hats into the DSP delay (send B) */                         /* MIX: levels, the kick pushing the bass down */               /* the DSP effects' sends; random bass line, kick, hat (actions) */
    NV
};
#define SOUND_V 10
static int16_t V[NV + 1];                   /* + the sound number (the "preset") */
#define PRESET_V NV

/* the example's 16 bass sounds, its bytes 0..255 (tune 128 = as written) */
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

/* per pattern: its sound, as the example's bytes */
typedef struct { uint8_t v[SOUND_V], number; } sound_t;
static sound_t psound[PATTERNS];

static void choose_sound(int p, int n)
{
    memcpy(psound[p].v, SOUND[n], SOUND_V);
    psound[p].number = (uint8_t)n;
}

/* ---- what the render reads: the example's P[], Q24 0..1 ---- */
enum { TUNE, WAVE, CUTOFF, RESO, ENVMOD, DECAY, ACCENT_AMT, SLIDE_TIME, DRIVE, ECHO,
       KICK_TUNE, KICK_LEN, HAT_TONE, HAT_LEN, PARAMS };
static volatile int32_t P[PARAMS] XO_DATA;
static volatile uint8_t mute, playing;
static volatile int32_t lv_bass = X1, lv_kick = X1, lv_hat = X1, duck = XF(0.4);   /* MIX, Q24 */
static volatile int32_t hat_dly;                                   /* the hats' delay send, Q24 */
static volatile int pattern, queued = -1, transpose, shown_pattern = -1;
static volatile int32_t tempo_samples = 3809 << 16, swing;          /* Q16 samples, Q24 0..0.4 */

static void use_sound(int p)
{
    int i;
    for (i = 0; i < SOUND_V; i++) P[i] = psound[p].v[i] * (X1 / 255);
}

static struct {
    struct xd_osc osc;
    int32_t hz, goal;                        /* Q16 */
    int32_t env, amp, level, wow;            /* Q24 */
    uint32_t env_fall;                       /* Q31 */
    int32_t z[4], g, g_goal;                 /* Q24, G Q31 */
    int gate;
    uint8_t tied, accent;
} bass XO_DATA;
static struct { uint32_t ph; int32_t bend, amp; uint32_t decay; } kick XO_DATA;
static struct { int32_t amp, last, last2; uint32_t decay; } hat XO_DATA;
static struct { int32_t left; int step; } seq = { 0, -1 };
static int16_t tape_buf[TAPE];
static struct xd_tape tape;

static uint32_t fall(int32_t sec) { return xd_fall(sec); }

/* the bass tuning in semitones (Q24): within 6 cents of one, that one */
static int32_t tuning(void)
{
    int32_t st = mx(P[TUNE] - X1 / 2, 24 * X1), n = (st + (st < 0 ? -X1 / 2 : X1 / 2)) / X1 * X1, off = st - n;
    return off > -XF(0.06) && off < XF(0.06) ? n : st;
}

static void next_step(void)
{
    static const int32_t LEVEL[4] = { 0, XF(0.45), XF(0.8), X1 };
    const step_t *st;
    int32_t len;
    seq.step = (seq.step + 1) & (STEPS - 1);
    if (seq.step == 0 && queued >= 0) { pattern = queued; queued = -1; use_sound(pattern); }
    len = m31(tempo_samples, (X1 + (seq.step & 1 ? -swing : swing)) * 64) * 2;   /* x (1 -+ swing) */
    seq.left += len;
    st = &pat[pattern][seq.step];

    if (st->flags & GATE) {
        int note = 36 + transpose + st->note + (st->octave & UP ? 12 : 0) - (st->octave & DOWN ? 12 : 0);
        bass.goal = xd_note_hz(note * X1 + tuning());
        bass.accent = (st->flags & ACCENT) != 0;
        bass.level = bass.accent ? X1 : XF(0.62);
        if (!bass.tied) {
            int32_t d = P[DECAY];
            bass.hz = bass.goal;
            bass.env = X1;
            bass.env_fall = fall(bass.accent ? XF(0.2) : XF(0.2) + mx(XF(2.3), mx(d, d)));
        }
        if (bass.accent) bass.wow += mx(X1 - bass.wow, XF(0.6));
        bass.tied = (st->flags & SLIDE) != 0;
        bass.gate = (int)(m31(len, bass.tied ? C31(0.7) : C31(0.275)) * 2 >> 16);   /* x 1.4, x 0.55 */
    }
    if (st->kick && !(mute & 16)) {
        kick.amp = LEVEL[st->kick & 3];
        kick.bend = 0x7fffffff;
        kick.ph = 0;
        kick.decay = fall(XF(0.06) + mx(XF(0.6), P[KICK_LEN]));
    }
    if (st->hat && !(mute & 32)) {
        hat.amp = LEVEL[st->hat & 3];
        hat.decay = fall(st->hat == 3 ? XF(0.1) + mx(XF(0.5), P[HAT_LEN]) : XF(0.015) + mx(XF(0.1), P[HAT_LEN]));
    }
}

static void quiet(void)
{
    bass.gate = 0;
    bass.tied = 0;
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

static int32_t wet_now, wet_prev, half_send, echo_step;
static int16_t synth[64];                                  /* the bass and its echo, for the DSP sends */
static int16_t hats[64];                                   /* the hats x their delay send: send B as well */
static int alt;

static void ac_fx(struct xeng_fx *o)                /* the echo, on the DSP */
{
    o->bpm = V[V_BPM];
    o->dly_sync = 6;                                    /* 1/8. = 1.5 steps */
    o->dly_fb = 50;
    o->dly_damp = 20;
    o->rev_size = 60;
    o->rev_damp = 40;
}

static void render(int16_t *out, int n)
{
    int i;
    int run = playing;
    uint32_t glide = 0x7fffffff - fall(XF(0.03) + mx(XF(0.25), P[SLIDE_TIME]));    /* Q31 */
    int32_t reso = P[RESO], k = mx(XF(4.1), reso);                                  /* Q24 */
    int32_t drive = X1 + mx(XF(7.0), mx(P[DRIVE], P[DRIVE])), send = P[ECHO];
    if (!xh_int_fx) xh_fx_send(0, mx(send, XF(0.7)));
    int32_t kick_hz = XF(34.0) + mx(XF(50.0), P[KICK_TUNE]), hat_tone = P[HAT_TONE];
    uint32_t kick_inc0 = xd_hz_inc(kick_hz >> 8);                                   /* Q16 Hz */
    int32_t open, g_step, echo, drift, gain, norm;
    bass.osc.wave = P[WAVE] < X1 / 2 ? XW_SAW : XW_SQUARE;

    drift = tempo_samples - echo_step;
    if (drift > m31(echo_step, C31(0.02)) || drift < -m31(echo_step, C31(0.02))) echo_step = tempo_samples;
    echo = echo_step + echo_step / 2;
    if (echo > (TAPE - 2) << 16) echo = echo_step;
    if (echo > (TAPE - 2) << 16) echo = (TAPE - 2) << 16;

    open = mx(mx(bass.env, P[ENVMOD]), XF(4.5)) + mx(mx(bass.wow, P[ACCENT_AMT]), XF(2.2));
    {   /* the bass's own ladder only (no analog filter after it: xsdk dry) */
        /* hz = 45 x 2^(6.2 cutoff + open), <= 10500; g = tan(pi hz / SR); G = g / (1 + g) */
        int32_t e = (mx(XF(6.2), P[CUTOFF]) + open) >> 8;                           /* octaves, Q16 */
        uint32_t hz16 = xd_exp2u(e + (int32_t)(5.4918530963 * 65536), 16);          /* log2 45 */
        int32_t g;
        if (hz16 > (10500u << 16)) hz16 = 10500u << 16;
        g = tangent(m31((int32_t)hz16, C31(0.402123859659)));                        /* Q28 */
        bass.g_goal = xd_div(g, C28(1.0) + g, 31);
    }
    g_step = n == 64 ? (bass.g_goal - bass.g) / 64 : (bass.g_goal - bass.g) / n;
    {                                                                               /* 1 / (1 + k G^4), this block */
        int32_t G2 = m31(bass.g, bass.g);
        norm = xd_div(X1, X1 + mx(k, m31(G2, G2) >> 7), 31);
    }
    gain = bass.accent ? X1 + P[ACCENT_AMT] : X1;
    gain = mx(drive, gain);                                                          /* drive x (1 + accent) */

    for (i = 0; i < n; i++) {
        int32_t white, G, G2, G3, x, back, u, b, kk, h1, h2, h, dry, y, kenv, bp, w;
        int s;
        if (run) {
            seq.left -= 65536;
            if (seq.left <= 0) next_step();
        }
        white = xd_rand();

        if (bass.gate > 0) bass.gate--;
        if (bass.tied || bass.hz != bass.goal) bass.hz += m31(bass.goal - bass.hz, (int32_t)glide);
        else bass.hz = bass.goal;
        bass.osc.inc = xd_hz_inc(bass.hz);
        bass.amp += m31((bass.gate > 0 ? bass.level : 0) - bass.amp, bass.gate > 0 ? C31(0.02) : C31(0.004));
        bass.env = m31(bass.env, (int32_t)bass.env_fall);
        bass.wow = m31(bass.wow, C31(0.99994));
        bass.g += g_step;
        G = bass.g;
        G2 = m31(G, G);
        G3 = m31(G2, G);
        x = mx(xd_osc_next(&bass.osc), XF(0.6));
        back = m31_3(bass.z[0], G3, bass.z[1], G2, bass.z[2], G) + bass.z[3];
        back -= m31(back, G);
        u = x + mx(x, k / 2) - mx(back, k);
        u = xd_softclip(m31(u, norm));
        for (s = 0; s < 4; s++) {
            int32_t v = m31(u - bass.z[s], G);
            u = v + bass.z[s];
            bass.z[s] = u + v;
        }
        b = mute & 1 ? 0 : mx(xd_softclip(mx(u, gain)), bass.amp);   /* muted: its echo rings out */

        /* kick and hat */
        kick.bend = m31(kick.bend, C31(0.9985));
        kick.ph += kick_inc0 + 4 * (uint32_t)m31((int32_t)kick_inc0, kick.bend);
        kk = xd_softclip(mx(mx(xd_sin(kick.ph), kick.amp), XF(1.6)));
        kick.amp = m31(kick.amp, (int32_t)kick.decay);
        h1 = white - hat.last;
        h2 = h1 - hat.last2;
        hat.last = white;
        hat.last2 = h1;
        h = mx(h1 + mx(h2 - h1, hat_tone), hat.amp);
        hat.amp = m31(hat.amp, (int32_t)hat.decay);

        kenv = kick.amp > X1 ? X1 : kick.amp;
        bp = mx(mx(mx(XF(0.6), b), lv_bass), X1 - mx(duck, kenv));
        h = mx(mx(XF(0.26), h), lv_hat);
        dry = mx(mx(XF(0.7), kk), lv_kick) + h + bp;
        hats[i] = (int16_t)xclamp(m31(mx(mx(h, hat_dly), XF(0.8)), 30000 << 7), -32768, 32767);
        if (!xh_int_fx) w = 0;                                                       /* the echo: the DSP's (xh_fx_send) */
        else if ((alt ^= 1)) {                                                       /* the echo: every second sample */
            half_send = mx(b, send);
            w = (wet_prev + wet_now) / 2;
        } else {
            int32_t d;
            wet_prev = wet_now;
            d = xd_tape_read(&tape, echo);
            xd_tape_write(&tape, (half_send + mx(b, send)) / 2 + d / 2);
            wet_now = mx(d, XF(0.7));
            w = wet_prev;
        }
        y = dry + w;
        out[i] = (int16_t)m31(xd_softclip(mx(y, XF(0.8))), 30000 << 7);
        synth[i] = (int16_t)xclamp(m31(mx(bp + w, XF(0.8)), 30000 << 7), -32768, 32767);   /* the DSP sends: no drums */
    }
}

/* ---- the host's calls ---- */
static uint32_t rnd_s = 0x5EED;
static int16_t rand_seen[3];
static void ac_random(uint32_t seed, int part);

static void ac_reset(void)
{
    int p;
    memset(&bass, 0, sizeof bass);
    memset(&kick, 0, sizeof kick);
    memset(&hat, 0, sizeof hat);
    bass.osc.wave = XW_SAW;
    seq.left = 0;
    seq.step = -1;
    wet_now = wet_prev = half_send = echo_step = 0;
    alt = 0;
    xd_tape_init(&tape, tape_buf, TAPE);
    factory();
    for (p = 0; p < PATTERNS; p++) choose_sound(p, 0);        /* every pattern on sound 1, as the example */
    pattern = 0;
    queued = -1;
    transpose = 0;
    mute = 0;
    playing = 0;
    swing = 0;
    tempo_samples = (int32_t)(32000.0 * 15.0 / 126 * 65536);
    P[KICK_TUNE] = XF(0.4); P[KICK_LEN] = XF(0.4); P[HAT_TONE] = XF(0.5); P[HAT_LEN] = XF(0.4);
    use_sound(0);
    /* the values: this pattern's sound, the drums, the sequencer */
    V[V_KTUNE] = 40; V[V_KLEN] = 40; V[V_HTONE] = 50; V[V_HLEN] = 40;
    V[V_KMUTE] = V[V_HMUTE] = 0;
    V[V_PLAY] = 0; V[V_PAT] = 0; V[V_BPM] = 126; V[V_SWING] = 0; V[V_TRANS] = 0; V[V_FILT] = 0;
    V[V_RSEND] = 15; V[V_DSEND] = 0;
    V[V_LBASS] = V[V_LKICK] = V[V_LHAT] = 100; V[V_DUCK] = 40;    /* the example's mix */
    lv_bass = lv_kick = lv_hat = X1; duck = XF(0.4);
    for (p = 0; p < 3; p++) V[V_RSYN + p] = rand_seen[p] = 0;
    xh_send(1, V[V_RSEND] * 32767 / 100, V[V_DSEND] * 32767 / 100);
    shown_pattern = -1;
}

/* a sound byte as the page shows it: tune in semitones, wave, 0..100 */
static int shown(int i, int b)
{
    return i == V_TUNE ? ((b * 24 + 127) / 255) - 12 : i == V_WAVE ? b >= 128 : (b * 100 + 127) / 255;
}

/* the playing pattern's sound into the values (UI side) */
static void show_sound(void)
{
    const sound_t *s = &psound[pattern];
    int i;
    for (i = 0; i < SOUND_V; i++) V[i] = (int16_t)shown(i, s->v[i]);
    V[PRESET_V] = s->number;
    shown_pattern = pattern;
}

static void ac_apply(void)
{
    sound_t *s = &psound[pattern];
    int i;
    if (shown_pattern != pattern) show_sound();
    if (V[PRESET_V] != s->number) {                         /* SOUND's "sound" row: a factory sound */
        choose_sound(pattern, xclamp(V[PRESET_V], 0, 15));
        show_sound();
    }
    for (i = 0; i < SOUND_V; i++)                           /* the values changed into this pattern's sound */
        if (V[i] != shown(i, s->v[i]))
            s->v[i] = (uint8_t)(i == V_TUNE ? xclamp(((V[i] + 12) * 255 + 12) / 24, 0, 255)
                                : i == V_WAVE ? (V[i] ? 255 : 0) : (V[i] * 255 + 50) / 100);
    use_sound(pattern);
    P[KICK_TUNE] = V[V_KTUNE] * (X1 / 100);
    P[KICK_LEN] = V[V_KLEN] * (X1 / 100);
    P[HAT_TONE] = V[V_HTONE] * (X1 / 100);
    P[HAT_LEN] = V[V_HLEN] * (X1 / 100);
    mute = (uint8_t)((V[V_BMUTE] ? 1 : 0) | (V[V_KMUTE] ? 16 : 0) | (V[V_HMUTE] ? 32 : 0));
    lv_bass = xpct(V[V_LBASS]);
    lv_kick = xpct(V[V_LKICK]);
    lv_hat = xpct(V[V_LHAT]);
    duck = xpct(V[V_DUCK]);
    hat_dly = xpct(V[V_HDLY]);
    xh_send_b(V[V_HDLY] > 0);
    V[V_FILT] = 0;                                          /* gone (the analog filter mode): kept in the list for the files */
    swing = V[V_SWING] * (X1 / 200);                        /* 0..80 % = 0..0.4 */
    tempo_samples = (int32_t)(((uint32_t)32000 * 15 << 8) / (uint32_t)V[V_BPM] << 8);
    transpose = V[V_TRANS];
    xh_send(1, V[V_RSEND] * 32767 / 100, V[V_DSEND] * 32767 / 100);
    for (i = 0; i < 3; i++)                                 /* SEQ's random rows: pressed */
        if (V[V_RSYN + i] != rand_seen[i]) {
            rand_seen[i] = V[V_RSYN + i];
            if (rand_seen[i]) ac_random(rnd_s ^ tape.w * 2654435761u ^ (uint32_t)seq.left, 1 << i);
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

static void ac_preset(int n)                                /* a bass sound into this pattern */
{
    choose_sound(pattern, n);
    show_sound();
    use_sound(pattern);
}

static void ac_key(int note, int vel)                       /* the 303's transpose: it stays */
{
    if (!vel) return;
    transpose = xclamp(note - 60, -24, 24);
    V[V_TRANS] = (int16_t)transpose;
}

static void ac_stop(void)
{
    playing = 0;
    V[V_PLAY] = 0;
    quiet();
}

static void ac_control(int c, int v)
{
    static const uint8_t MV[3] = { V_BMUTE, V_KMUTE, V_HMUTE };
    if (c == XC_PLAY) {
        if (playing) ac_stop();
        else { seq.step = -1; seq.left = 0; playing = 1; V[V_PLAY] = 1; }
    }
    if (c == XC_PAD && (v & 0x100) && (v & 0xff) < 3) {           /* pads 1..3: bass, kick, hats on / off */
        V[MV[v & 0xff]] = (int16_t)!V[MV[v & 0xff]];
        mute = (uint8_t)((V[V_BMUTE] ? 1 : 0) | (V[V_KMUTE] ? 16 : 0) | (V[V_HMUTE] ? 32 : 0));
    }
}

static int ac_pad_leds(void)                                    /* lit: the part sounds */
{
    return (V[V_BMUTE] ? 0 : 1) | (V[V_KMUTE] ? 0 : 2) | (V[V_HMUTE] ? 0 : 4);
}

static const struct xsdk SDK = { ac_reset, ac_preset, ac_apply, ac_key, ac_stop, render, ac_control, synth, 0, 1, hats };   /* the sends: the bass alone (+ the hats into the delay); dry: no analog filter */

static void ac_init(uint32_t rate) { (void)rate; xh_start(&SDK); }
static int ac_busy(void) { return playing; }

/* patterns and their sounds: saved with the values */
static int ac_save(uint8_t *b, int max)
{
    int n = (int)(sizeof pat + sizeof psound);
    if (n > max) return 0;
    memcpy(b, pat, sizeof pat);
    memcpy(b + sizeof pat, psound, sizeof psound);
    return n;
}

static void ac_load(const uint8_t *b, int n)
{
    if (n < (int)(sizeof pat + sizeof psound)) return;
    memcpy(pat, b, sizeof pat);
    memcpy(psound, b + sizeof pat, sizeof psound);
    pattern = V[V_PAT];
    use_sound(pattern);
    shown_pattern = -1;
}

/* ---- one pattern on its own: the menu's Random / Save / Load pattern ---- */
static int rnd(int n) { rnd_s ^= rnd_s << 13; rnd_s ^= rnd_s >> 17; rnd_s ^= rnd_s << 5; return (int)((rnd_s >> 8) % (uint32_t)n); }
static int chance(int pct) { return rnd(100) < pct; }

/* the selected pattern, part (1 bass line, 2 kick, 4 hat) new, as the
 * factory's: a root it keeps coming back to, minor-pentatonic notes around
 * it, gaps, accents, slides into the next note, octave jumps; four on the
 * floor or broken kicks; off-beat or running hats.  The rest and the sound stay. */
/* hats (0 none, 1 soft, 2 closed, 3 open) as techno, house or trance play
 * them: a style, one of its figures, ghost notes, an accent or a roll at
 * the end of the bar, now and then a step moved */
static void rand_hats(uint8_t *h)
{
    int style = rnd(3), mode = rnd(style ? 4 : 5), s;
    memset(h, 0, STEPS);
    for (s = 0; s < STEPS; s++) {
        int q = s & 3, off = q == 2, odd = s & 1;            /* off: the off-beat eighth */
        uint8_t c = 0;
        if (style == 0) {                                     /* techno */
            if (mode == 0) c = odd ? 1 : off ? 3 : 2;                              /* sixteenths, open off-beats */
            else if (mode == 1) c = off ? 3 : odd && chance(25) ? 1 : 0;           /* off-beat, a few ghosts */
            else if (mode == 2) c = odd ? 0 : off ? 2 : chance(30) ? 1 : 0;        /* eighths */
            else if (mode == 3) c = chance(70) ? (off ? 3 : odd ? 1 : 2) : 0;      /* broken sixteenths */
            else c = odd ? 2 : q == 0 ? 1 : 3;                                     /* driving: closed on the e and a */
        } else if (style == 1) {                              /* house */
            if (mode == 0) c = off ? 3 : 0;                                        /* the open off-beat */
            else if (mode == 1) c = off ? 3 : odd ? 0 : 2;                         /* closed on the beat, open off */
            else if (mode == 2) c = off ? 3 : q == 3 ? 1 : q == 1 && chance(40) ? 1 : 0;   /* shuffled ghosts */
            else c = off ? 3 : odd ? (chance(60) ? 1 : 0) : 0;                     /* off-beat with a skip */
        } else {                                              /* trance */
            if (mode == 0) c = off ? 3 : 0;                                        /* off-beat only */
            else if (mode == 1) c = off ? 3 : odd ? 1 : 2;                         /* x o X o: rolling */
            else if (mode == 2) c = off ? 3 : chance(55) ? (odd ? 1 : 2) : 0;
            else c = off ? 3 : q == 3 ? 2 : 0;                                     /* off-beat and the a */
        }
        h[s] = c;
    }
    if (chance(35)) {                                         /* the end of the bar */
        static const uint8_t ROLL[4][4] = { { 2, 2, 2, 3 }, { 1, 2, 1, 3 }, { 0, 2, 2, 3 }, { 2, 1, 2, 2 } };
        memcpy(h + 12, ROLL[rnd(4)], 4);
    } else if (chance(40)) h[15] = 3;
    if (chance(50)) {                                         /* one step moved: a ghost or a gap */
        s = rnd(STEPS);
        h[s] = h[s] ? 0 : 1;
    }
}

static void ac_random(uint32_t seed, int part)
{
    static const uint8_t ROOTS[5] = { 0, 2, 4, 5, 9 };            /* c d e f a, as the factory's */
    static const uint8_t STEP_I[8] = { 0, 0, 0, 3, 5, 7, 10, 12 };   /* the root most */
    static const char *const KICKS[5] = { "x...x...x...x...", "x...x...x...x.o.", "x..x..x...x..x..", "x.....x...x.....",
                                          "x...x...x...x..x" };
    step_t *row = pat[V[V_PAT]];
    const char *k;
    uint8_t h[STEPS];
    int s, root, dens;
    rnd_s = seed | 1;
    rnd(2);
    root = ROOTS[rnd(5)];
    dens = 55 + rnd(35);                                          /* how many steps play */
    k = KICKS[rnd(5)];
    if (part & 4) rand_hats(h);
    for (s = 0; s < STEPS; s++) {
        step_t *st = &row[s];
        int i = s ? STEP_I[rnd(8)] : 0, n = root + (i == 12 ? 0 : i);   /* the first: the root */
        if (part & 2) st->kick = k[s] == 'o' ? 1 : k[s] == 'x' ? 2 : k[s] == 'X' ? 3 : 0;
        if (part & 4) st->hat = h[s];
        if (!(part & 1)) continue;
        st->note = 0;
        st->flags = 0;
        st->octave = 0;
        if (s == 0 || chance(dens)) {
            st->flags = GATE;
            st->octave = i == 12 ? UP : 0;                        /* the octave: a jump */
            if (n > 12) n -= 12;                                  /* within the octave the notes are */
            st->note = (uint8_t)n;
            if (chance(25)) st->flags |= ACCENT;
            if (chance(18)) st->flags |= SLIDE;
            if (!st->octave && chance(12)) st->octave = chance(70) ? UP : DOWN;
        }
    }
    for (s = 0; s < STEPS && (part & 1); s++)                                   /* a slide goes into a note */
        if ((row[s].flags & SLIDE) && !(row[(s + 1) & 15].flags & GATE)) row[s].flags &= (uint8_t)~SLIDE;
}

/* "ACL1", the 16 steps (note, flags, octave, kick, hat), the sound (10 bytes, number) */
static int line_save(uint8_t *b, int max)
{
    int n = 4 + (int)sizeof pat[0] + (int)sizeof psound[0];
    if (n > max) return 0;
    memcpy(b, "ACL1", 4);
    memcpy(b + 4, pat[V[V_PAT]], sizeof pat[0]);
    memcpy(b + 4 + sizeof pat[0], &psound[V[V_PAT]], sizeof psound[0]);
    return n;
}

static int line_load(const uint8_t *b, int n)
{
    int p = V[V_PAT], s;
    if (n < 4 + (int)sizeof pat[0] + (int)sizeof psound[0] || memcmp(b, "ACL1", 4)) return 0;
    memcpy(pat[p], b + 4, sizeof pat[0]);
    memcpy(&psound[p], b + 4 + sizeof pat[0], sizeof psound[0]);
    for (s = 0; s < STEPS; s++) {                                 /* nothing out of range */
        step_t *st = &pat[p][s];
        if (st->note > 12) st->note = 12;
        st->flags &= GATE | ACCENT | SLIDE;
        if (st->octave > DOWN) st->octave = 0;
        st->kick &= 3;
        st->hat &= 3;
    }
    if (psound[p].number > 15) psound[p].number = 0;
    shown_pattern = -1;                                           /* its sound into the values */
    if (p == pattern) use_sound(p);
    return 1;
}

/* ---- pages ---- */
static const char *const WAVES[] = { "saw", "square" };
static const char *const ONOFF[] = { "off", "on" };
static const char *const PLAYS[] = { "stop", "play" };
static const char *const PATS[16] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" };

static const struct xeng_item SOUND_ITEMS[] = {
    { "tune", V_TUNE, -12, 12, 0 }, { "wave", V_WAVE, 0, 1, WAVES },
    { "cutoff", V_CUT, 0, 100, 0 }, { "resonance", V_RESO, 0, 100, 0 }, { "env mod", V_ENV, 0, 100, 0 },
    { "decay", V_DECAY, 0, 100, 0 }, { "accent", V_ACC, 0, 100, 0 }, { "slide time", V_SLIDE, 0, 100, 0 },
    { "drive", V_DRIVE, 0, 100, 0 }, { "echo", V_ECHO, 0, 100, 0 }, { "sound", PRESET_V, 0, 15, SOUND_NAMES },
};
static const struct xeng_item DRUM_ITEMS[] = {
    { "kick tune", V_KTUNE, 0, 100, 0 }, { "kick length", V_KLEN, 0, 100, 0 }, { "kick mute", V_KMUTE, 0, 1, ONOFF },
    { "hat tone", V_HTONE, 0, 100, 0 }, { "hat length", V_HLEN, 0, 100, 0 }, { "hat mute", V_HMUTE, 0, 1, ONOFF },
    { "hat dly", V_HDLY, 0, 100, 0 },
};
static const struct xeng_item SEQ_ITEMS[] = {
    { "play", V_PLAY, 0, 1, PLAYS }, { "pattern", V_PAT, 0, 15, PATS }, { "tempo", V_BPM, 60, 200, 0 },
    { "swing", V_SWING, 0, 80, 0 }, { "transpose", V_TRANS, -24, 24, 0 },
    { "random line", V_RSYN, 0, 0, XENG_ACTION }, { "random kick", V_RKICK, 0, 0, XENG_ACTION },
    { "random hats", V_RHAT, 0, 0, XENG_ACTION }, { "save pattern", V_LSAVE, 0, 0, XENG_LSAVE },
    { "load pattern", V_LLOAD, 0, 0, XENG_LLOAD },
};

static const struct xeng_item MIX_ITEMS[] = {
    { "bass level", V_LBASS, 0, 100, 0 }, { "kick level", V_LKICK, 0, 100, 0 }, { "hat level", V_LHAT, 0, 100, 0 },
    { "kick duck", V_DUCK, 0, 100, 0 }, { "rev send", V_RSEND, 0, 100, 0 }, { "dly send", V_DSEND, 0, 100, 0 },
    { "bass mute", V_BMUTE, 0, 1, ONOFF }, { "hat dly", V_HDLY, 0, 100, 0 },
};
/* faders 1..4: the mix, over the pads that mute the parts; 5, 6: the kick; 7, 8: the bass filter */
static const struct xeng_item FADERS[] = {
    { "bass level", V_LBASS, 0, 100, 0 }, { "kick level", V_LKICK, 0, 100, 0 }, { "hat level", V_LHAT, 0, 100, 0 },
    { "kick duck", V_DUCK, 0, 100, 0 }, { "kick tune", V_KTUNE, 0, 100, 0 }, { "kick length", V_KLEN, 0, 100, 0 },
    { "cutoff", V_CUT, 0, 100, 0 }, { "resonance", V_RESO, 0, 100, 0 },
};
/* the REVERB knobs: the sends, then what the pages' first eight rows leave out; 6..8 the hats */
static const struct xeng_item REV_KNOBS[] = {
    { "rev send", V_RSEND, 0, 100, 0 }, { "dly send", V_DSEND, 0, 100, 0 }, { "echo", V_ECHO, 0, 100, 0 },
    { "drive", V_DRIVE, 0, 100, 0 }, { "slide time", V_SLIDE, 0, 100, 0 }, { "hat dly", V_HDLY, 0, 100, 0 },
    { "hat length", V_HLEN, 0, 100, 0 }, { "hat tone", V_HTONE, 0, 100, 0 },
};

#if defined(__mcoldfire__) && !defined(XBENCH)
#include <stdio.h>
#include "kernel.h"
#include "uikit.h"

/* STEPS: the grid.  jog = step, REW / FFWD = layer, REC = on / off,
 * UNDO-REDO key = its value (note pitch, level), pads 1-8 = steps 1-8 or
 * 9-16 (the cursor's half) on / off */
static int cur_step, cur_layer;
static const char *const LAYER_NAMES[LAYERS] = { "note", "accent", "slide", "octave", "kick", "hat" };
static const char *const NOTE_NAMES[13] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B", "C'" };

static int has(int layer, const step_t *st)
{
    switch (layer) {
    case NOTE: return st->flags & GATE;
    case ACC:  return st->flags & ACCENT;
    case SLD:  return st->flags & SLIDE;
    case OCT:  return st->octave;
    case KICK: return st->kick;
    default:   return st->hat;
    }
}

static void toggle(int layer, int step)
{
    step_t *st = &pat[pattern][step];
    switch (layer) {
    case NOTE: st->flags ^= GATE; break;
    case ACC:  st->flags ^= ACCENT; break;
    case SLD:  st->flags ^= SLIDE; break;
    case OCT:  st->octave = st->octave == 0 ? UP : st->octave == UP ? DOWN : 0; break;
    case KICK: st->kick = st->kick ? 0 : 2; break;
    default:   st->hat = st->hat ? 0 : 2;
    }
}

static void value(int d)                                     /* the cell's value: pitch or level */
{
    step_t *st = &pat[pattern][cur_step];
    switch (cur_layer) {
    case NOTE: st->note = (uint8_t)xclamp(st->note + d, 0, 12); st->flags |= GATE; break;
    case KICK: st->kick = (uint8_t)xclamp(st->kick + d, 0, 3); break;
    case HAT:  st->hat = (uint8_t)xclamp(st->hat + d, 0, 3); break;
    default:   toggle(cur_layer, cur_step);
    }
}

static void steps_draw(void)                                 /* 6 rows of 6 px, then the cell's line */
{
    int s, l;
    const step_t *row = pat[pattern];
    const step_t *st = &row[cur_step];
    char t[24];
    for (l = 0; l < LAYERS; l++) {
        int y = 8 + l * 6;
        for (s = 0; s < STEPS; s++) {
            int x = s * 8;
            const step_t *c = &row[s];
            if (has(l, c)) {
                int lv = l == KICK ? c->kick : l == HAT ? c->hat : 3;
                gfx_fill(x + 1, y + 4 - lv, 6, 1 + lv, 1);
                if (l == OCT) gfx_fill(x + 3, c->octave == UP ? y + 1 : y + 4, 2, 1, 0);
            } else gfx_pixel(x + 4, y + 3, 1);
        }
    }
    gfx_invert(cur_step * 8, 8 + cur_layer * 6, 8, 6);
    snprintf(t, sizeof t, "%02d %-6s %-3s IO- UN+", cur_step + 1, LAYER_NAMES[cur_layer],
             cur_layer == NOTE ? (st->flags & GATE ? NOTE_NAMES[st->note] : "-")
             : cur_layer == KICK ? (const char *[]){ "-", "lo", "mid", "hi" }[st->kick & 3]
             : cur_layer == HAT ? (const char *[]){ "-", "lo", "mid", "op" }[st->hat & 3]
             : cur_layer == OCT ? (st->octave == UP ? "up" : st->octave == DOWN ? "dn" : "-")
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

static void ac_status(char *b, int n)
{
    if (shown_pattern != pattern) { show_sound(); }          /* a queued pattern began */
    snprintf(b, (size_t)n, "pat %d %dbpm tr%+d %s", pattern + 1, V[V_BPM], transpose, playing ? "play" : "stop");
}

static void ac_draw(int y0, int y1)                         /* HOME: the line */
{
    int s, h = y1 - y0;
    for (s = 0; s < STEPS; s++) {
        const step_t *st = &pat[pattern][s];
        int x = s * 8;
        if (st->flags & GATE) {
            int top = y0 + h - 2 - (st->note + (st->octave & UP ? 12 : 0) - (st->octave & DOWN ? 12 : 0) + 12) * (h - 4) / 36;
            gfx_fill(x + 1, top, 6, (st->flags & ACCENT) ? 3 : 2, 1);
            if (st->flags & SLIDE) gfx_fill(x + 6, top, 2, 1, 1);
        }
        if (st->kick) gfx_fill(x + 3, y1 - 1, 2, 2, 1);
    }
}
#define AC_UI ac_status, ac_draw
#define STEPS_PAGE { "STEPS", 0, 0, steps_draw, steps_event }
#else
#define AC_UI 0, 0
#define STEPS_PAGE { "STEPS", 0, 0, 0, 0 }
#endif

#define PAGE(t, it) { t, it, (int)(sizeof it / sizeof it[0]), 0, 0 }
static const struct xeng_page PAGES[] = {
    PAGE("SOUND", SOUND_ITEMS), PAGE("DRUMS", DRUM_ITEMS), PAGE("SEQ", SEQ_ITEMS), STEPS_PAGE, { 0, 0, 0, 0, 0 }, PAGE("MIX", MIX_ITEMS),   /* METRO: none; EQ: MIX */
};

const struct xeng xeng_acid = {
    "ACID", PAGES, (int)(sizeof PAGES / sizeof PAGES[0]), SOUND_NAMES, 16, V, NV + 1,
    ac_init, xh_preset, xh_apply, xh_post, xh_render, ac_busy, ac_fx, AC_UI, ac_save, ac_load, 1, REV_KNOBS, 8, FADERS, 8, XENG_NO_FILTER, V_BPM + 1,
    line_save, line_load, ac_pad_leds,
};

#ifndef __mcoldfire__
void acid_test_state(int32_t *o)                             /* host tests */
{
    o[0] = bass.hz; o[1] = bass.env; o[2] = (int32_t)(kick.ph >> 8); o[3] = kick.amp; o[4] = bass.amp;
    o[5] = bass.g; o[6] = hat.amp; o[7] = seq.left; o[8] = bass.z[3];
}
#endif
