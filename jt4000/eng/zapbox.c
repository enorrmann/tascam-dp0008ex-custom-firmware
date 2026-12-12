/*
 * ZAPBOX: the JT-4000 SDK's examples/zapbox (psy / goa FX: six engines,
 * DARKFM, LASER, FROG, BOUNCE, ATARI, YOW, one voice; a 16 kHz Bode
 * Hilbert frequency-shifter spiral delay; the "alien chatter" S&H
 * sequencer) in fixed point, 32 kHz, through eng/xhost.c.  The sound
 * follows the example's render.
 *
 * The panel: HOME's jog = the engine (its warp, grit, decay, sweep).  Pads:
 * SHOTS, the 16 curated FX (1-8 or 9-16); GOA, the engine on the Hijaz
 * scale.  PLAY: the chatter; STOP: zap-kill.  MIDI notes play the engine.
 */
#include <string.h>
#include "xport.h"

#define SPIRAL_LEN 4096
#define SPIRAL_MASK (SPIRAL_LEN - 1)
#define DISP_STAGES 24
enum { ENG_DARKFM, ENG_LASER, ENG_FROG, ENG_BOUNCE, ENG_ATARI, ENG_YOW, ENGINES };
enum { LW_SH, LW_SINE, LW_DOWN, LW_CHAOS, LFO_WAVES };
enum { LT_PITCH, LT_FILT, LT_BOTH, LT_WARP, LFO_TARGETS };
enum { CH_DARK, CH_FOREST, CH_LASER, CH_GOA, CHAT_STYLES };

static const char *const ENG_NAME[ENGINES] = { "darkfm", "laser", "frog", "bounce", "atari", "yow" };
static const char *const LFO_WNAME[LFO_WAVES] = { "s&h", "sine", "down", "chaos" };
static const char *const LFO_TNAME[LFO_TARGETS] = { "pitch", "filter", "both", "warp" };
static const char *const CHAT_NAME[CHAT_STYLES] = { "dark", "forest", "laser", "goa" };
static const uint8_t GOA_SCALE[7] = { 0, 1, 4, 5, 7, 8, 10 };

typedef struct {
    const char *name;
    uint8_t engine, note, lfo_wave, lfo_target;
    int8_t warp, grit, decay, sweep, lfo_rate, lfo_depth;   /* percent (sweep -100..100) */
} shot_t;
static const shot_t SHOTS[16] = {
    { "zap!", ENG_DARKFM, 64, LW_SH, LT_BOTH, 74, 16, 30, -88, 72, 42 },
    { "bubl", ENG_DARKFM, 54, LW_SH, LT_FILT, 66, 86, 54, -55, 52, 68 },
    { "elec", ENG_DARKFM, 72, LW_CHAOS, LT_BOTH, 92, 48, 46, 64, 85, 65 },
    { "pew!", ENG_LASER, 68, LW_SINE, LT_PITCH, 78, 34, 38, -82, 25, 18 },
    { "slnk", ENG_LASER, 52, LW_SH, LT_WARP, 92, 84, 74, -35, 32, 45 },
    { "upzr", ENG_LASER, 74, LW_SINE, LT_WARP, 22, 68, 50, 86, 42, 30 },
    { "frog", ENG_FROG, 50, LW_SH, LT_FILT, 78, 38, 44, -76, 48, 55 },
    { "fart", ENG_FROG, 42, LW_DOWN, LT_FILT, 64, 18, 58, -92, 22, 48 },
    { "zipr", ENG_FROG, 62, LW_CHAOS, LT_BOTH, 88, 88, 56, 72, 82, 62 },
    { "ball", ENG_BOUNCE, 60, LW_SINE, LT_FILT, 82, 35, 70, -60, 28, 25 },
    { "rmod", ENG_BOUNCE, 67, LW_SH, LT_BOTH, 94, 68, 58, 48, 66, 48 },
    { "stut", ENG_BOUNCE, 54, LW_CHAOS, LT_FILT, 52, 88, 74, -82, 54, 52 },
    { "atri", ENG_ATARI, 65, LW_SH, LT_PITCH, 36, 18, 40, -78, 78, 58 },
    { "xswp", ENG_ATARI, 70, LW_SINE, LT_WARP, 88, 62, 66, -90, 34, 40 },
    { "yow!", ENG_YOW, 56, LW_SINE, LT_FILT, 82, 76, 50, -72, 44, 52 },
    { "nuke", ENG_YOW, 48, LW_CHAOS, LT_BOTH, 96, 90, 86, 94, 74, 68 },
};
static const uint8_t ENG_DEF[ENGINES][4] = {                 /* warp, grit, decay, sweep */
    { 72, 42, 45, 78 }, { 80, 62, 52, 75 }, { 76, 44, 48, 80 }, { 82, 45, 65, 65 }, { 68, 38, 46, 82 }, { 84, 76, 54, 74 },
};
static const int32_t HILB_CA[4] = { C31(0.4794009), C31(0.8762185), C31(0.9765976), C31(0.9974993) };
static const int32_t HILB_CB[4] = { C31(0.1617585), C31(0.7330289), C31(0.9453497), C31(0.9905992) };

/* ---- the values ---- */
enum {
    V_MODE, V_PADR, V_OCT, V_WARP, V_GRIT, V_DECAY, V_SWEEP, V_SWUP,
    V_LWAVE, V_LTARGET, V_LRATE, V_LDEPTH,
    V_SPON, V_SPMIX, V_SPFB, V_SPTIME, V_SPDF,
    V_CHAT, V_STYLE, V_DENSE, V_CHAOS, V_BPM,
    V_E2AF, V_RSEND, V_DSEND, NV
};
static int16_t V[NV + 1];
#define PRESET_V NV                                          /* the engine */

/* ---- the voice ---- */
static struct {
    uint8_t active, held, engine, lfo_wave, lfo_target, midi_note, stage, laser_imp;
    int8_t shot_idx;
    int32_t note, vel, warp, grit, decay, sweep, lfo_rate, lfo_depth;   /* Q24 (note: semitones) */
    int32_t amp_env, mod_env, amp_atk, sustain;                         /* Q24 */
    int32_t amp_dec, amp_rel, mod_dec;                                  /* Q31, a block */
    uint32_t car_ph, mod_ph, aux_ph, lfo_ph, lfsr_ph, crush_ph;
    int32_t mod_prev, bounce_t, lfo_held, lfo_slew, lfsr_out, crush_hold;   /* Q24 */
    uint16_t lfsr;
    int32_t laser_fb_z, laser_dc_x, laser_dc_y, dc_x, dc_y;             /* Q24 */
    struct xd_svf svf;
} Z;
static int32_t disp_z[DISP_STAGES + 1];                      /* the last input, each stage's last output */
static int16_t spiral_buf[SPIRAL_LEN];
static struct {
    uint16_t w;
    int32_t sa1[4], sa2[4], sb1[4], sb2[4], az1, hp_x, hp_y, lp_y;     /* Q24 */
    uint32_t q_ph;
} spiral;
static struct { int32_t step_left; uint8_t step; } chat;
static uint32_t rng_state; /* set by reset: here in the SRAM1 overlay (tools/mkld.py) */
static volatile uint8_t arp_on;
static volatile int32_t master_env;

static volatile struct {
    uint8_t engine, goa_mode, lfo_wave, lfo_target, spiral_on, sweep_up, chat_style;
    int8_t octave;
    int32_t warp, grit, decay, sweep, lfo_rate, lfo_depth;   /* Q24 */
    int32_t spiral_mix, spiral_fb, arp_dense, arp_chaos;     /* Q24 */
    int32_t spiral_delay;                                    /* Q16 samples at 16 kHz */
    int32_t spiral_df_inc;                                   /* a phase step (signed) at 16 kHz */
    int32_t step_samples;                                    /* Q16 */
} P;

static uint32_t fast_u32(void)
{
    uint32_t x = rng_state;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    rng_state = x;
    return x;
}
static int32_t rand01(void) { return (int32_t)(fast_u32() >> 8); }        /* 0..1, Q24 */
static int32_t noise(void) { return (int32_t)fast_u32() >> 7; }            /* -1..1, Q24 */

static int goa_key_note(int k, int octave)
{
    return xclamp(52 + octave * 12 + (k / 7) * 12 + GOA_SCALE[k % 7], 28, 96);
}

static void clear_disperser(void)
{
    memset(disp_z, 0, sizeof disp_z);
    Z.laser_fb_z = Z.laser_dc_x = Z.laser_dc_y = 0;
}
static void clear_spiral_tail(void)
{
    uint16_t w = spiral.w;
    uint32_t q = spiral.q_ph;
    memset(spiral_buf, 0, sizeof spiral_buf);
    memset(&spiral, 0, sizeof spiral);
    spiral.w = w;
    spiral.q_ph = q;
}

/* a block's factor to fall 60 dB in sec (Q24) seconds, at 500 blocks a second */
static int32_t block_decay(int32_t sec)
{
    if (sec < XF(0.03)) sec = XF(0.03);
    return (int32_t)xd_fall_n(m31(sec, C31(500.0 / 65536)));   /* blocks, Q8 */
}

static void trigger_voice(int engine, int32_t note, int32_t vel, int32_t warp, int32_t grit, int32_t decay, int32_t sweep,
                          int lfo_wave, int lfo_target, int32_t lfo_rate, int32_t lfo_depth, int held, int shot_idx)
{
    int32_t dec_sec;
    if (Z.engine != engine) { clear_disperser(); Z.svf.s1 = Z.svf.s2 = 0; }
    Z.active = 1;
    Z.held = (uint8_t)held;
    Z.engine = (uint8_t)engine;
    Z.note = xclamp(note, 24 * X1, 102 * X1);
    Z.midi_note = (uint8_t)((Z.note + X1 / 2) >> 24);
    Z.vel = xclamp(vel, XF(0.25), X1);
    Z.warp = xclamp(warp, 0, X1);
    Z.grit = xclamp(grit, 0, X1);
    Z.decay = xclamp(decay, 0, X1);
    Z.sweep = xclamp(sweep, -X1, X1);
    Z.lfo_wave = (uint8_t)lfo_wave;
    Z.lfo_target = (uint8_t)lfo_target;
    Z.lfo_rate = xclamp(lfo_rate, 0, X1);
    Z.lfo_depth = xclamp(lfo_depth, 0, X1);
    Z.shot_idx = (int8_t)shot_idx;
    dec_sec = XF(0.055) + mx(XF(2.15), mx(Z.decay, Z.decay));
    Z.amp_atk = engine == ENG_LASER ? X1 : XF(0.65);
    Z.amp_dec = block_decay(dec_sec);
    Z.amp_rel = block_decay(XF(0.06) + mx(XF(0.35), Z.decay));
    Z.mod_dec = block_decay(mx(dec_sec, XF(0.68)));
    Z.sustain = engine == ENG_LASER && shot_idx >= 0 ? XF(0.25) : XF(0.72);
    Z.stage = 1;
    Z.mod_env = X1;
    if (engine == ENG_LASER) { Z.amp_env = X1; Z.stage = 2; Z.laser_imp = 2; }
    else if (Z.amp_env < XF(0.15)) Z.amp_env = XF(0.15);
    Z.aux_ph = 0;
    Z.bounce_t = 0;
    Z.lfo_held = noise();
    if (Z.lfsr == 0) Z.lfsr = 0x155u;
    Z.lfsr ^= (uint16_t)(fast_u32() & 0x1FFu);
    if (Z.lfsr == 0) Z.lfsr = 0x1A5u;
}

static void trigger_shot(int idx, int held)
{
    const shot_t *s = &SHOTS[idx & 15];
    trigger_voice(s->engine, (s->note + P.octave * 12) * X1, XF(0.95), xpct(s->warp), xpct(s->grit), xpct(s->decay), xpct(s->sweep),
                  s->lfo_wave, s->lfo_target, xpct(s->lfo_rate), xpct(s->lfo_depth), held, idx & 15);
}

static void trigger_goa_note(int32_t note, int32_t vel, int held)
{
    trigger_voice(P.engine, note, vel, P.warp, P.grit, P.decay, P.sweep_up ? P.sweep : -P.sweep,
                  P.lfo_wave, P.lfo_target, P.lfo_rate, P.lfo_depth, held, -1);
}

static void zap_kill(void)
{
    Z.active = Z.held = 0;
    Z.amp_env = Z.mod_env = 0;
    Z.stage = 0;
    clear_disperser();
    clear_spiral_tail();
    Z.svf.s1 = Z.svf.s2 = 0;
}

static void chat_step(void)
{
    int s = chat.step;
    int32_t prob = P.arp_dense, ch = P.arp_chaos;
    chat.step = (uint8_t)((s + 1) & 15);
    if ((s & 3) == 0) prob = xclamp(prob + XF(0.18), 0, X1);
    if (rand01() > prob) return;
    if (P.chat_style == CH_GOA || P.goa_mode) {
        static const uint8_t GOA_PAT[16] = { 0, 0, 7, 1, 0, 4, 7, 5, 0, 1, 4, 8, 7, 5, 1, 10 };
        int k = GOA_PAT[s] + (rand01() < mx(ch, XF(0.45)) ? (int)(fast_u32() % 6u) : 0), n, eng;
        int32_t w, g, d, sw;
        if (k > 15) k -= 7;
        n = goa_key_note(k, P.octave);
        w = xclamp(P.warp + mx(rand01() - X1 / 2, mx(ch, XF(0.7))), XF(0.1), X1);
        g = xclamp(P.grit + mx(rand01() - X1 / 2, mx(ch, XF(0.7))), XF(0.05), X1);
        d = xclamp(XF(0.18) + mx(XF(0.40), P.decay) + mx(rand01() - X1 / 2, mx(ch, XF(0.3))), XF(0.08), XF(0.75));
        sw = rand01() < mx(ch, XF(0.35)) ? P.sweep : -P.sweep;
        eng = P.chat_style == CH_GOA ? P.engine : (int)((P.engine + (rand01() < mx(ch, XF(0.35)) ? fast_u32() % ENGINES : 0u)) % ENGINES);
        trigger_voice(eng, n * X1, (s & 3) == 0 ? XF(0.98) : XF(0.78), w, g, d, sw, LW_SH, LT_BOTH,
                      XF(0.45) + mx(XF(0.45), ch), XF(0.35) + mx(XF(0.55), ch), 0, -1);
    } else {
        static const uint8_t DARK_POOL[8] = { 0, 1, 2, 12, 13, 14, 1, 0 };
        static const uint8_t FOREST_POOL[8] = { 6, 7, 8, 1, 9, 11, 6, 14 };
        static const uint8_t LASER_POOL[8] = { 3, 4, 5, 9, 10, 13, 3, 15 };
        const uint8_t *pool = P.chat_style == CH_FOREST ? FOREST_POOL : P.chat_style == CH_LASER ? LASER_POOL : DARK_POOL;
        int idx = pool[(fast_u32() ^ (uint32_t)s) & 7u];
        const shot_t *sh;
        int32_t p_jit, w, g, d, sw;
        if (rand01() < mx(ch, XF(0.35))) idx = (int)(fast_u32() & 15u);
        sh = &SHOTS[idx];
        p_jit = mx(rand01() - X1 / 2, XF(6.0) + mx(XF(20.0), ch));
        w = xclamp(xpct(sh->warp) + mx(rand01() - X1 / 2, mx(ch, XF(0.45))), XF(0.10), X1);
        g = xclamp(xpct(sh->grit) + mx(rand01() - X1 / 2, mx(ch, XF(0.45))), XF(0.08), X1);
        d = xclamp(mx(xpct(sh->decay), XF(0.45) + mx(XF(0.55), P.decay)), XF(0.10), XF(0.70));
        sw = rand01() < mx(ch, XF(0.25)) ? -xpct(sh->sweep) : xpct(sh->sweep);
        trigger_voice(sh->engine, (sh->note + P.octave * 12) * X1 + p_jit, (s & 3) == 0 ? XF(0.96) : XF(0.78), w, g, d, sw,
                      LW_SH, sh->lfo_target, xclamp(xpct(sh->lfo_rate) + mx(XF(0.25), ch), XF(0.1), X1),
                      xclamp(xpct(sh->lfo_depth) + mx(XF(0.25), ch), XF(0.1), X1), 0, idx);
    }
}

/* the spiral delay, a 16 kHz sample */
static int32_t spiral_next(int32_t x)
{
    int32_t d = P.spiral_delay, del, xa, xb, hq, hi, qc, qs, shifted, hp, fb, a0, a1;
    uint32_t whole = (uint32_t)d >> 16, i0 = (spiral.w - whole) & SPIRAL_MASK, i1 = (i0 - 1u) & SPIRAL_MASK;
    int k;
    a0 = spiral_buf[i0];
    a1 = spiral_buf[i1];
    del = a0 * 512 + (a0 >> 6);                              /* / 32767, Q24 */
    del += m31((a1 - a0) * 512 + ((a1 - a0) >> 6), (d & 0xffff) << 15);
    xa = del;
    for (k = 0; k < 4; k++) {                                /* path A: the quadrature */
        int32_t v = xa + m31(spiral.sa2[k], HILB_CA[k]), y = spiral.sa2[k] - m31(v, HILB_CA[k]);
        spiral.sa2[k] = spiral.sa1[k];
        spiral.sa1[k] = v;
        xa = y;
    }
    hq = spiral.az1;
    spiral.az1 = xa;
    xb = del;
    for (k = 0; k < 4; k++) {                                /* path B: the reference */
        int32_t v = xb + m31(spiral.sb2[k], HILB_CB[k]), y = spiral.sb2[k] - m31(v, HILB_CB[k]);
        spiral.sb2[k] = spiral.sb1[k];
        spiral.sb1[k] = v;
        xb = y;
    }
    hi = xb;
    spiral.q_ph += (uint32_t)P.spiral_df_inc;
    qc = xd_sin(spiral.q_ph + 0x40000000u);
    qs = xd_sin(spiral.q_ph);
    shifted = mx(hi, qc) - mx(hq, qs);
    hp = m31(spiral.hp_y + shifted - spiral.hp_x, C31(0.978));
    spiral.hp_x = shifted;
    spiral.hp_y = hp;
    spiral.lp_y += m31(hp - spiral.lp_y, C31(0.68));
    fb = xd_softclip(mx(spiral.lp_y, XF(1.15)));
    spiral_buf[spiral.w] = (int16_t)xclamp(m31(xd_softclip(mx(x + mx(fb, P.spiral_fb), XF(0.85))), 32767 << 7), -32767, 32767);
    spiral.w = (uint16_t)((spiral.w + 1u) & SPIRAL_MASK);
    return fb;
}

#define L2(f) XF(f)                                          /* a log2 constant, Q24 */
/* 2^oct (Q24 octaves) x base Hz, as Hz Q16, within lo .. hi Hz */
static int32_t hz_oct(int32_t log2_base, int32_t oct, int lo, int hi)
{
    int32_t e = log2_base + oct, h;
    if (e > L2(14.5)) e = L2(14.5);
    h = (int32_t)xd_exp2u(e >> 8, 16);
    return xclamp(h, lo << 16, hi << 16);
}

static int32_t wet_now, wet_prev, half_in;
static int alt;
static uint32_t blocks;
static void control(void);

XO_CODE static void render(int16_t *out, int n)
{
    int32_t lfo_val = 0, lfo_m, pitch_lfo, filt_lfo, warp_eff, sw_semi, block_peak = 0;
    uint32_t car_inc, mod_inc = 0, aux_inc = 0, lfsr_inc = 0, crush_inc = 0, slave_inc = 0;
    int32_t fm_idx = 0, drive = X1, disp_a = -XF(0.78), laser_fb = 0, bounce_fm = 0, bounce_am = 0, yow_drive = 0, nn;
    int lfsr_bits = 5, i;
    if ((blocks++ & 3) == 0) control();
    if (Z.active) {                                          /* the envelopes and the LFO, a block at a time */
        if (Z.stage == 1) {
            Z.amp_env += mx(XF(1.15) - Z.amp_env, Z.amp_atk);
            if (Z.amp_env >= X1) { Z.amp_env = X1; Z.stage = 2; }
        } else if (Z.stage == 2) {
            if (Z.held) Z.amp_env += m31(Z.sustain - Z.amp_env, 0x7fffffff - Z.amp_dec);
            else {
                Z.amp_env = m31(Z.amp_env, Z.amp_dec);
                if ((Z.amp_env < XF(0.0008) && Z.engine != ENG_LASER) || Z.amp_env < XF(0.0003)) { Z.amp_env = 0; Z.active = 0; Z.stage = 0; }
            }
        } else if (Z.stage == 3) {
            Z.amp_env = m31(Z.amp_env, Z.amp_rel);
            if (Z.amp_env < XF(0.0005)) { Z.amp_env = 0; Z.active = 0; Z.stage = 0; }
        }
        Z.mod_env = m31(Z.mod_env, Z.mod_dec);
        if (Z.mod_env < XF(0.0001)) Z.mod_env = 0;
        {
            uint32_t ph = Z.lfo_ph + 64 * xd_hz_inc(32768 + mx(XF(37.5 / 256), mx(Z.lfo_rate, Z.lfo_rate)));   /* 0.5 + 37.5 r^2 Hz */
            if (ph < Z.lfo_ph) Z.lfo_held = noise();
            Z.lfo_ph = ph;
        }
        switch (Z.lfo_wave) {
        case LW_SH: lfo_val = Z.lfo_held; break;
        case LW_SINE: lfo_val = xd_sin(Z.lfo_ph); break;
        case LW_DOWN: lfo_val = X1 - (int32_t)(Z.lfo_ph >> 7); break;
        default:
            Z.lfo_slew += m31(Z.lfo_held - Z.lfo_slew, C31(0.35));
            lfo_val = xclamp(mx(Z.lfo_slew, XF(1.4)), -X1, X1);
            break;
        }
    }
    lfo_m = mx(lfo_val, Z.lfo_depth);
    pitch_lfo = Z.lfo_target == LT_PITCH || Z.lfo_target == LT_BOTH ? mx(lfo_m, XF(14.0)) : 0;
    filt_lfo = Z.lfo_target == LT_FILT || Z.lfo_target == LT_BOTH ? mx(lfo_m, XF(2.2)) : 0;
    warp_eff = xclamp(Z.warp + (Z.lfo_target == LT_WARP ? mx(lfo_m, XF(0.45)) : 0), XF(0.02), X1);
    sw_semi = Z.sweep < 0 ? mx(mx(-Z.sweep, XF(30.0)), Z.mod_env) : mx(mx(Z.sweep, XF(26.0)), X1 - Z.mod_env) - mx(Z.sweep, XF(10.0));
    {
        int32_t f16;
        nn = xclamp((Z.note >> 1) + (sw_semi >> 1) + (pitch_lfo >> 1), 10 * X1, 59 * X1) << 1;   /* 20..118, no overflow */
        f16 = xd_note_hz(nn);
        car_inc = xd_hz_inc(f16);
        if (car_inc < PH(0.0003)) car_inc = PH(0.0003);
        if (car_inc > PH(0.42)) car_inc = PH(0.42);
        if (Z.active) {
            int32_t mod = Z.mod_env, w = warp_eff, g = Z.grit, sw_curve = Z.sweep < 0 ? mod : X1 - mod;
            switch (Z.engine) {
            case ENG_DARKFM: {
                int32_t sub_blend = xclamp(mx(g - XF(0.25), XF(1.0 / 0.75)), 0, X1);
                int32_t f_sub16 = (5 << 16) + (mx(XF(37.0), XF(0.12) + mx(XF(0.88), mod)) >> 8);   /* Hz Q16 */
                int32_t f_m16 = mx(mx(f16, XF(0.25)), X1 - sub_blend) + mx(f_sub16, sub_blend);
                mod_inc = xd_hz_inc(f_m16);
                if (mod_inc < PH(0.0001)) mod_inc = PH(0.0001);
                if (mod_inc > PH(0.35)) mod_inc = PH(0.35);
                fm_idx = mx(XF(0.35) + mx(XF(4.8), w), XF(0.28) + mx(XF(0.72), mod));
                drive = XF(1.6) + mx(XF(3.2), w);
                xd_svf_set(&Z.svf, hz_oct(L2(7.781360), xclamp(mx(XF(4.6), mod) + filt_lfo + mx(XF(1.2), w), 0, XF(5.4)), 120, 9500),
                           XF(0.58) + mx(XF(0.32), g));
                break;
            }
            case ENG_LASER: {
                int32_t note_norm = xclamp((Z.note - 36 * X1) / 48, 0, X1);
                if (Z.sweep >= 0)
                    disp_a = xclamp(XF(0.32) + mx(XF(0.54), X1 - w / 2) - mx(XF(0.22), mod) + mx(XF(0.12), lfo_m), XF(0.15), XF(0.88));
                else
                    disp_a = xclamp(-XF(0.52) - mx(XF(0.40), w) + mx(XF(0.18), note_norm) - mx(XF(0.08), mod) + mx(XF(0.10), lfo_m), -XF(0.935), -XF(0.25));
                laser_fb = xclamp(XF(0.12) + mx(XF(0.72), g), 0, XF(0.85));
                if (Z.held) {
                    int32_t f_imp16 = Z.shot_idx < 0 ? xclamp(f16 / 2, 24 << 16, 420 << 16)
                                                     : (int32_t)(XF(4.5) >> 8) + (mx(mx(XF(26.0), g), XF(0.25) + mx(XF(0.75), mod)) >> 8);
                    aux_inc = xd_hz_inc(f_imp16);
                }
                break;
            }
            case ENG_FROG: {
                int32_t f_exc16 = Z.shot_idx < 0 ? xclamp(f16 / 4, 8 << 16, 160 << 16)
                                                 : (5 << 16) + (mx(mx(XF(31.0), g), XF(0.22) + mx(XF(0.78), mod)) >> 8);
                int32_t oct = xclamp(mx(mx(XF(4.2), w), sw_curve) + filt_lfo, -X1, XF(5.4)), base;
                aux_inc = xd_hz_inc(f_exc16);
                /* base: the carrier x 1.5 (a note) or 150 x 2^((note - 40) / 24) (a shot), in log2 Hz */
                if (Z.shot_idx < 0) base = L2(8.781360) + (nn - 69 * X1) / 12 + L2(0.584963);
                else base = L2(7.228819) + (Z.note - 40 * X1) / 24;
                xd_svf_set(&Z.svf, hz_oct(base, oct, 90, 8500), XF(0.89) + mx(XF(0.095), g));
                break;
            }
            case ENG_BOUNCE: {
                int32_t step = xd_div(XF(0.002), XF(0.18) + mx(XF(1.5), Z.decay), 24), b16;
                Z.bounce_t = xclamp(Z.bounce_t + step, 0, X1);
                if (g <= XF(0.75)) b16 = (int32_t)xd_exp2u((L2(1.584963) + mx(Z.bounce_t, XF(3.3) + mx(XF(1.7), w))) >> 8, 16);
                else b16 = (int32_t)xd_exp2u((L2(6.285402) - mx(Z.bounce_t, XF(3.2) + mx(XF(1.4), w))) >> 8, 16);
                aux_inc = xd_hz_inc(b16);
                if (aux_inc < PH(0.00008)) aux_inc = PH(0.00008);
                if (aux_inc > PH(0.015)) aux_inc = PH(0.015);
                bounce_fm = XF(0.25) + mx(XF(1.35), w);
                bounce_am = xclamp(mx(g, XF(1.25)), 0, X1);
                xd_svf_set(&Z.svf, hz_oct(L2(7.906891), xclamp(mx(XF(3.8), X1 - (int32_t)(Z.aux_ph >> 8)) + mx(XF(1.2), mod) + filt_lfo, 0, XF(5.2)), 120, 9000),
                           XF(0.62) + mx(XF(0.28), w));
                break;
            }
            case ENG_ATARI: {
                int32_t f12 = mx(f16 >> 4, XF(2.0) + mx(XF(7.0), XF(0.2) + mx(XF(0.8), mod))), fc16;   /* Hz Q12 */
                lfsr_bits = 4 + (int)(mx(g, XF(5.99)) >> 24);
                if (lfsr_bits > 9) lfsr_bits = 9;
                lfsr_inc = xd_hz_inc(xclamp(f12, 110 << 12, 19000 << 12) << 4);
                fc16 = (1400 << 16) + (mx(mx(XF(9800.0 / 256), X1 - mx(w, XF(0.72))), XF(0.25) + mx(XF(0.75), X1 - mod)));
                crush_inc = xd_hz_inc(xclamp(fc16, 600 << 16, 16000 << 16));
                xd_svf_set(&Z.svf, hz_oct(L2(8.022368), xclamp(mx(XF(4.6), mod) + filt_lfo, 0, XF(5.4)), 140, 10000), XF(0.70) + mx(XF(0.24), w));
                break;
            }
            default: {                                       /* YOW */
                int32_t ratio = XF(1.25) + mx(XF(1.4) + mx(XF(4.8), w), XF(0.18) + mx(XF(0.82), mod));
                uint32_t u = (uint32_t)m31((int32_t)car_inc, ratio * 8);   /* car_inc x ratio / 16 */
                slave_inc = u > PH(0.45) >> 4 ? PH(0.45) : u << 4;
                if (slave_inc < PH(0.0005)) slave_inc = PH(0.0005);
                yow_drive = mx(XF(1.5) + mx(XF(7.2), w), XF(0.15915494));
                xd_svf_set(&Z.svf, hz_oct(L2(7.714246), xclamp(mx(XF(4.4), sw_curve) + filt_lfo + mx(XF(0.8), g), 0, XF(5.3)), 110, 8800),
                           XF(0.62) + mx(XF(0.32), g));
                break;
            }
            }
        }
    }

    for (i = 0; i < n; i++) {
        int32_t dry = 0, y, ay;
        if (arp_on && --chat.step_left <= 0) {
            int32_t swing = mx(P.arp_chaos, XF(0.28));
            chat.step_left += mx(P.step_samples, (chat.step & 1) ? X1 - swing : X1 + swing) >> 16;
            if (chat.step_left < 64) chat.step_left = 64;
            chat_step();
        }
        if (Z.active) {
            int32_t amp = mx(Z.amp_env, Z.vel);
            switch (Z.engine) {
            case ENG_DARKFM: {
                int32_t m, car, bp, od, hc;
                Z.mod_ph += mod_inc;
                m = xd_sin(Z.mod_ph + ((uint32_t)mx(XF(0.20), Z.mod_prev) << 8));
                Z.mod_prev = m;
                Z.car_ph += car_inc;
                car = xd_sin(Z.car_ph + ((uint32_t)mx(fm_idx, m) << 8));
                xd_svf_next(&Z.svf, car);
                bp = Z.svf.band;
                od = xd_softclip(mx(bp, drive));
                hc = xclamp(mx(mx(bp, drive), XF(0.85)), -XF(0.92), XF(0.92));
                dry = mx(mx(XF(0.65), od) + mx(XF(0.35), hc), amp);
                break;
            }
            case ENG_LASER: {
                int32_t exc = 0, x, prev = disp_z[0], *z = disp_z + 1, dc, k;
                if (Z.laser_imp > 0) { exc = Z.laser_imp == 2 ? XF(1.85) : -XF(1.45); Z.laser_imp--; }
                else if (aux_inc) {
                    uint32_t ph = Z.aux_ph + aux_inc;
                    if (ph < Z.aux_ph) exc = mx(XF(1.45), Z.amp_env);
                    Z.aux_ph = ph;
                }
                x = exc + mx(Z.laser_fb_z, laser_fb);
                disp_z[0] = x;
                {
                    int32_t a = disp_a * 128;
#define AP_STAGE(j) { int32_t y_ap = m31(x - z[j], a) + prev; prev = z[j]; z[j] = y_ap; x = y_ap; }
                    for (k = 0; k < DISP_STAGES; k += 4, z += 4) { AP_STAGE(0) AP_STAGE(1) AP_STAGE(2) AP_STAGE(3) }
#undef AP_STAGE
                }
                dc = x - Z.laser_dc_x + m31(Z.laser_dc_y, C31(0.992));
                Z.laser_dc_x = x;
                Z.laser_dc_y = dc;
                Z.laser_fb_z = xd_softclip(mx(dc, XF(0.92)));
                dry = mx(mx(xd_softclip(mx(dc, XF(1.15))), XF(0.25) + mx(XF(0.75), Z.amp_env)), Z.vel);
                break;
            }
            case ENG_FROG: {
                int32_t raw, exc, p24;
                Z.aux_ph += aux_inc;
                p24 = (int32_t)(Z.aux_ph >> 8);
                raw = p24 < XF(0.07) ? X1 : mx(2 * p24 - X1, XF(0.22));
                exc = raw - Z.dc_x + m31(Z.dc_y, C31(0.990));
                Z.dc_x = raw;
                Z.dc_y = exc;
                xd_svf_next(&Z.svf, mx(exc, XF(0.42)));
                dry = mx(xd_softclip(mx(mx(XF(0.68), Z.svf.band) + mx(XF(0.34), Z.svf.low), XF(1.45))), amp);
                break;
            }
            case ENG_BOUNCE: {
                int32_t b_env, b_bi, f, filt, vca, saw, s_car;
                uint32_t u, inc_mod;
                Z.aux_ph += aux_inc;
                b_env = X1 - (int32_t)(Z.aux_ph >> 8);
                b_env = mx(b_env, b_env);
                b_bi = 2 * b_env - X1;
                f = X1 + mx(mx(bounce_fm, b_bi), XF(0.65));          /* -0.04 .. 2.04 */
                if (f <= 0) inc_mod = PH(0.0004);
                else {
                    u = (uint32_t)m31((int32_t)car_inc, f * 8);      /* car_inc f / 16 */
                    inc_mod = u > PH(0.44) >> 4 ? PH(0.44) : u << 4;
                    if (inc_mod < PH(0.0004)) inc_mod = PH(0.0004);
                }
                Z.car_ph += inc_mod;
                saw = (int32_t)(Z.car_ph >> 7) - X1;
                s_car = mx(XF(0.55), saw) + mx(XF(0.45), xd_sin(Z.car_ph + ((uint32_t)mx(XF(0.35), b_bi) << 8)));
                xd_svf_next(&Z.svf, s_car);
                filt = mx(XF(0.65), Z.svf.band) + mx(XF(0.45), Z.svf.low);
                vca = mx(X1 - bounce_am, XF(0.14) + mx(XF(0.86), b_env)) + mx(bounce_am, b_bi);
                dry = mx(xd_softclip(mx(mx(filt, vca), XF(1.55))), amp);
                break;
            }
            case ENG_ATARI: {
                uint32_t ph = Z.lfsr_ph + lfsr_inc;
                int32_t pre, sig;
                if (ph < Z.lfsr_ph) {
                    uint16_t r = Z.lfsr, fb;
                    switch (lfsr_bits) {
                    case 4: fb = (uint16_t)((r ^ (r >> 1)) & 1u); r = (uint16_t)((r >> 1) | (fb << 3)); break;
                    case 5: fb = (uint16_t)((r ^ (r >> 2)) & 1u); r = (uint16_t)((r >> 1) | (fb << 4)); break;
                    case 6: fb = (uint16_t)((r ^ (r >> 1)) & 1u); r = (uint16_t)((r >> 1) | (fb << 5)); break;
                    case 7: fb = (uint16_t)((r ^ (r >> 1)) & 1u); r = (uint16_t)((r >> 1) | (fb << 6)); break;
                    case 8: fb = (uint16_t)((r ^ (r >> 2) ^ (r >> 3) ^ (r >> 4)) & 1u); r = (uint16_t)((r >> 1) | (fb << 7)); break;
                    default: fb = (uint16_t)((r ^ (r >> 4)) & 1u); r = (uint16_t)((r >> 1) | (fb << 8)); break;
                    }
                    if (r == 0) r = 0x155u;
                    Z.lfsr = r;
                    Z.lfsr_out = (r & 1u) ? XF(0.9) : -XF(0.9);
                }
                Z.lfsr_ph = ph;
                xd_svf_next(&Z.svf, mx(Z.lfsr_out, XF(0.72)));
                pre = mx(XF(0.72), Z.svf.band) + mx(XF(0.30), Z.lfsr_out);
                ph = Z.crush_ph + crush_inc;
                if (ph < Z.crush_ph) Z.crush_hold = pre;
                Z.crush_ph = ph;
                sig = mx(X1 - mx(warp_eff, XF(0.75)), pre) + mx(mx(warp_eff, XF(0.75)), Z.crush_hold);
                dry = mx(xd_softclip(mx(sig, XF(1.45))), amp);
                break;
            }
            default: {                                       /* YOW: hard sync, SVF, sine fold */
                uint32_t ph = Z.car_ph + car_inc;
                int32_t saw, svf_sig, folded;
                if (ph < Z.car_ph) Z.mod_ph = 0;
                Z.car_ph = ph;
                Z.mod_ph += slave_inc;
                saw = (int32_t)(Z.mod_ph >> 7) - X1;
                xd_svf_next(&Z.svf, mx(saw, XF(0.78)));
                svf_sig = mx(XF(0.68), Z.svf.band) + mx(XF(0.42), Z.svf.low);
                folded = xd_sin((uint32_t)xclamp(mx(svf_sig, yow_drive), -6 * X1, 6 * X1) << 8);
                dry = mx(xd_softclip(mx(mx(XF(0.78), folded) + mx(XF(0.22), svf_sig), XF(1.25))), amp);
                break;
            }
            }
        }
        if (!xh_int_fx) y = dry;                             /* the spiral on the DSP ("spiral") */
        else if ((alt ^= 1)) {
            half_in = dry;
            y = dry + mx((wet_prev + wet_now) / 2, P.spiral_mix);
        } else {
            wet_prev = wet_now;
            wet_now = spiral_next((half_in + dry) / 2);
            y = dry + mx(wet_prev, P.spiral_mix);
        }
        y = xd_softclip(mx(y, XF(1.08)));
        ay = xabs(y);
        if (ay > block_peak) block_peak = ay;
        out[i] = (int16_t)m31(y, 28500 << 7);
    }
    if (!xh_int_fx) { xh_ctl = 256; xh_fx_send(X1, 0); }
    if (block_peak > master_env) master_env += m31(block_peak - master_env, C31(0.30));
    else master_env = m31(master_env, C31(0.92));
}

/* ---- the panel's side ---- */
static void control(void)                                    /* the analog filter: the faders, opened by the level */
{
    int fc, fr, mv = xh_fader(&fc, &fr);
    int32_t e = xpct(V[V_E2AF]), cut = mv & 1 ? fc * (X1 / 1000) : XF(0.92), res = mv & 2 ? fr : 140;
    cut = xclamp(mx(cut, X1 - mx(XF(0.35), e)) + mx(mx(e, XF(0.45)), master_env), 0, X1);
    xd_filter(cut / (X1 / 1000), res);
}

static void zb_apply(void)
{
    int e = xclamp(V[PRESET_V], 0, ENGINES - 1);
    P.engine = (uint8_t)e;
    P.goa_mode = (uint8_t)V[V_MODE];
    P.lfo_wave = (uint8_t)V[V_LWAVE];
    P.lfo_target = (uint8_t)V[V_LTARGET];
    P.spiral_on = (uint8_t)V[V_SPON];
    P.sweep_up = (uint8_t)V[V_SWUP];
    P.chat_style = (uint8_t)V[V_STYLE];
    P.octave = (int8_t)V[V_OCT];
    P.warp = xpct(V[V_WARP]);
    P.grit = xpct(V[V_GRIT]);
    P.decay = xpct(V[V_DECAY]);
    P.sweep = xpct(V[V_SWEEP]);
    P.lfo_rate = xpct(V[V_LRATE]);
    P.lfo_depth = xpct(V[V_LDEPTH]);
    P.spiral_mix = V[V_SPON] ? mx(xpct(V[V_SPMIX]), XF(0.85)) : 0;
    P.spiral_fb = V[V_SPON] ? XF(0.10) + mx(XF(0.78), xpct(V[V_SPFB])) : 0;
    P.spiral_delay = (240 << 16) + mx(XF(3700.0 / 256), xpct(V[V_SPTIME]));   /* Q16 */
    P.spiral_df_inc = (int32_t)(V[V_SPDF] * 268435);         /* df / 16000 x 2^32 */
    P.step_samples = (int32_t)dsp_udiv64(480000u >> 16, 480000u << 16, (uint32_t)V[V_BPM]);
    P.arp_dense = XF(0.18) + mx(XF(0.82), xpct(V[V_DENSE]));
    P.arp_chaos = xpct(V[V_CHAOS]);
    if (V[V_CHAT] && !arp_on) { chat.step = 0; chat.step_left = 0; }
    arp_on = (uint8_t)V[V_CHAT];
    xh_own_filter = 1;
    xh_send(1, V[V_RSEND] * 32767 / 100, V[V_DSEND] * 32767 / 100);
}

static void zb_preset(int n)                                 /* an engine, with its warp, grit, decay, sweep */
{
    int e = xclamp(n, 0, ENGINES - 1);
    V[PRESET_V] = (int16_t)e;
    V[V_WARP] = ENG_DEF[e][0]; V[V_GRIT] = ENG_DEF[e][1]; V[V_DECAY] = ENG_DEF[e][2]; V[V_SWEEP] = ENG_DEF[e][3];
    zb_apply();
}

static void zb_key(int note, int vel)
{
    if (vel) trigger_goa_note(note * X1, xd_div(vel, 127, 24), 1);
    else if (Z.active && Z.midi_note == note) { Z.held = 0; Z.stage = 3; }
}

static void zb_stop(void) { V[V_CHAT] = 0; arp_on = 0; zap_kill(); }

static uint8_t pads_down;

static void zb_control(int c, int v)
{
    if (c == XC_PLAY) {
        V[V_CHAT] = !V[V_CHAT];
        if (V[V_CHAT]) { chat.step = 0; chat.step_left = 0; }
        arp_on = (uint8_t)V[V_CHAT];
    }
    if (c == XC_PAD) {
        int p = v & 7, k = p + (V[V_PADR] ? 8 : 0);
        if (v & 0x100) {
            pads_down |= (uint8_t)(1 << p);
            if (P.goa_mode) trigger_goa_note(goa_key_note(k, P.octave) * X1, XF(0.94), 1);
            else trigger_shot(k, 1);
        } else {
            pads_down &= (uint8_t)~(1 << p);
            if (!pads_down && Z.active && Z.held) { Z.held = 0; Z.stage = 3; }   /* all lifted: released */
        }
    }
}

static int zb_pad_leds(void) { return pads_down | (Z.active && Z.shot_idx >= 0 && (Z.shot_idx >> 3) == V[V_PADR] ? 1 << (Z.shot_idx & 7) : 0); }

static void zb_reset(void)
{
    memset(&Z, 0, sizeof Z);
    memset(&chat, 0, sizeof chat);
    clear_disperser();
    memset(&spiral, 0, sizeof spiral);
    memset(spiral_buf, 0, sizeof spiral_buf);
    rng_state = 0x5A9B3C7Du;
    wet_now = wet_prev = half_in = 0;
    alt = 0;
    blocks = 0;
    master_env = 0;
    pads_down = 0;
    memset(V, 0, sizeof V);
    V[V_LWAVE] = LW_SH; V[V_LTARGET] = LT_BOTH; V[V_SPON] = 1; V[V_STYLE] = CH_DARK; V[V_BPM] = 142; V[V_SPDF] = 42;
    V[V_WARP] = 72; V[V_GRIT] = 42; V[V_LRATE] = 52; V[V_LDEPTH] = 45; V[V_SPMIX] = 48; V[V_SPFB] = 68;
    V[V_DECAY] = 48; V[V_SWEEP] = 78; V[V_DENSE] = 72; V[V_CHAOS] = 48; V[V_SPTIME] = 55; V[V_E2AF] = 35;
    zb_apply();
}

static const struct xsdk SDK = { zb_reset, zb_preset, zb_apply, zb_key, zb_stop, render, zb_control, 0, 1 };

/* the DSP's "spiral" (dspfx/spiral.c), style zapbox */
static void zb_fx(struct xeng_fx *o)
{
    static const char *const N[5] = { "Style", "Time", "Shift", "Fback", "Mix" };
    int v[5], i;
    v[0] = 0;
    v[1] = (int)((P.spiral_delay >> 16) / 16);
    v[2] = V[V_SPDF];
    v[3] = (int)(((P.spiral_fb >> 8) * 1000) >> 16);
    v[4] = (int)(((P.spiral_mix >> 8) * 1000) >> 16);
    o->mod = "spiral";
    o->np = 5;
    for (i = 0; i < 5; i++) { o->p[i].name = N[i]; o->p[i].v = v[i]; }
}
static void zb_init(uint32_t rate) { (void)rate; xh_start(&SDK); }
static int zb_busy(void) { return arp_on; }

/* ---- pages ---- */
static const char *const MODE_NAME[2] = { "shots", "goa" };
static const char *const PADR[2] = { "1-8", "9-16" };
static const char *const SWDIR[2] = { "down zap", "up riser" };

static const struct xeng_item ZAP_ITEMS[] = {
    { "engine", PRESET_V, 0, ENGINES - 1, ENG_NAME }, { "pads", V_MODE, 0, 1, MODE_NAME }, { "shots", V_PADR, 0, 1, PADR },
    { "octave", V_OCT, -1, 1, 0 }, { "warp", V_WARP, 0, 100, 0 }, { "grit", V_GRIT, 0, 100, 0 },
    { "decay", V_DECAY, 0, 100, 0 }, { "sweep", V_SWEEP, 0, 100, 0 }, { "sweep dir", V_SWUP, 0, 1, SWDIR },
};
static const struct xeng_item LFO_ITEMS[] = {
    { "wave", V_LWAVE, 0, LFO_WAVES - 1, LFO_WNAME }, { "target", V_LTARGET, 0, LFO_TARGETS - 1, LFO_TNAME },
    { "rate", V_LRATE, 0, 100, 0 }, { "depth", V_LDEPTH, 0, 100, 0 },
};
static const struct xeng_item SPIRAL_ITEMS[] = {
    { "spiral", V_SPON, 0, 1, X_ONOFF }, { "mix", V_SPMIX, 0, 100, 0 }, { "feedback", V_SPFB, 0, 100, 0 },
    { "time", V_SPTIME, 0, 100, 0 }, { "shift Hz", V_SPDF, -180, 180, 0 },
};
static const struct xeng_item CHAT_ITEMS[] = {
    { "chatter", V_CHAT, 0, 1, X_ONOFF }, { "style", V_STYLE, 0, CHAT_STYLES - 1, CHAT_NAME }, { "density", V_DENSE, 0, 100, 0 },
    { "chaos", V_CHAOS, 0, 100, 0 }, { "tempo", V_BPM, 60, 200, 0 },
};
static const struct xeng_item MIX_ITEMS[] = {
    { "env>filter", V_E2AF, 0, 100, 0 }, { "rev send", V_RSEND, 0, 100, 0 }, { "dly send", V_DSEND, 0, 100, 0 },
};
static const struct xeng_item REV_KNOBS[] = {
    { "rev send", V_RSEND, 0, 100, 0 }, { "dly send", V_DSEND, 0, 100, 0 }, { "spiral mix", V_SPMIX, 0, 100, 0 },
    { "spiral fb", V_SPFB, 0, 100, 0 }, { "spiral time", V_SPTIME, 0, 100, 0 }, { "shift Hz", V_SPDF, -180, 180, 0 },
    { "density", V_DENSE, 0, 100, 0 }, { "chaos", V_CHAOS, 0, 100, 0 },
};
static const struct xeng_item FADERS[] = {
    { "warp", V_WARP, 0, 100, 0 }, { "grit", V_GRIT, 0, 100, 0 }, { "decay", V_DECAY, 0, 100, 0 },
    { "sweep", V_SWEEP, 0, 100, 0 }, { "lfo rate", V_LRATE, 0, 100, 0 }, { "lfo depth", V_LDEPTH, 0, 100, 0 },
};

#if XUI
#include <stdio.h>
#include "kernel.h"
static void zb_status(char *b, int n)
{
    snprintf(b, (size_t)n, "%s %s%s", ENG_NAME[P.engine], P.goa_mode ? "goa" : "shots", arp_on ? " chatter" : "");
}

#define ZB_UI zb_status, 0
#else
#define ZB_UI 0, 0
#endif

static const struct xeng_page PAGES[] = {
    XPAGE("ZAP", ZAP_ITEMS), XPAGE("LFO", LFO_ITEMS), XPAGE("SPIRAL", SPIRAL_ITEMS), XPAGE("CHATTER", CHAT_ITEMS),
    { 0, 0, 0, 0, 0 }, XPAGE("MIX", MIX_ITEMS),
};

const struct xeng xeng_zapbox = {
    "ZAPBOX", PAGES, XNPAGES(PAGES), ENG_NAME, ENGINES, V, NV + 1,
    zb_init, xh_preset, xh_apply, xh_post, xh_render, zb_busy, zb_fx, ZB_UI, 0, 0, 1,
    REV_KNOBS, 8, FADERS, 6, 7, V_BPM + 1, 0, 0, zb_pad_leds,
};

#ifndef __mcoldfire__
void zapbox_test_set(int goa, int chatter, int style)        /* host tests */
{
    V[V_MODE] = (int16_t)goa;
    V[V_CHAT] = (int16_t)chatter;
    V[V_STYLE] = (int16_t)style;
    if (chatter) V[V_E2AF] = 0;
    zb_apply();
}
#endif
