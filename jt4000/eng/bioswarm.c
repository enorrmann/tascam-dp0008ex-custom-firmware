/*
 * BIOSWARM: the JT-4000 SDK's examples/bioswarm (an alien forest: FAUNA, a
 * Kelly-Lochbaum vocal tract on a mass-spring glottis; SYNSECT, clocked
 * clicks through 4 chitin resonators; CHIMERA, noise through 3 singing
 * bandpasses; SWARM, the three; a Bode frequency shifter and the canopy
 * reverb; the "ecosystem" that calls by itself) in fixed point, 32 kHz,
 * through eng/xhost.c.  The sound follows the example's render.
 *
 * The panel: HOME's jog = the engine.  Pads: the scale (1-8 or 9-16).
 * PLAY: the ecosystem; STOP: silence.  MIDI notes play the creature.
 */
#include <string.h>
#include "xport.h"

#define KEYS 16
#define KL_SEGS 6
#define KL_BUF 16
#define KL_MASK (KL_BUF - 1)
enum { ENG_FAUNA, ENG_SYNSECT, ENG_CHIMERA, ENG_SWARM, ENGINES };
enum { SPECIES = 6 };
enum { SC_HIJAZ, SC_HIRA, SC_WHOLE, SC_CHROM, SCALES };

static const char *const ENG_NAME[ENGINES] = { "fauna", "synsect", "chimera", "swarm" };
static const char *const SCALE_NAME[SCALES] = { "hijaz", "hira", "whole", "chrom" };
static const char *const MORPH_NAME[SPECIES * 4] = {
    "bird", "bird+25", "bird+50", "bird+75", "frog", "frog+25", "frog+50", "frog+75",
    "worm", "worm+25", "worm+50", "worm+75", "howl", "howl+25", "howl+50", "howl+75",
    "alien", "alien+25", "alien+50", "alien+75", "click", "click+25", "click+50", "click+75",
};
static const uint8_t SC_HIJAZ_T[7] = { 0, 1, 4, 5, 7, 8, 10 };
static const uint8_t SC_HIRA_T[5] = { 0, 2, 3, 7, 8 };
static const uint8_t SC_WHOLE_T[6] = { 0, 2, 4, 6, 8, 10 };

typedef struct {
    int32_t k_base[5], k_peak[5];
    int32_t len_mul, pitch_off, pitch_env, syll_hz, grit_bias;   /* Q24 */
} fauna_spec_t;
#define K5(a, b, c, d, e) { XF(a), XF(b), XF(c), XF(d), XF(e) }
static const fauna_spec_t FAUNA_SPECS[SPECIES] = {
    { K5(0.62, -0.45, 0.54, -0.36, 0.42), K5(0.22, 0.48, -0.58, 0.44, -0.52), XF(0.44), XF(10.0), XF(7.5), XF(15.0), XF(0.22) },
    { K5(-0.70, -0.28, 0.66, 0.44, -0.38), K5(-0.32, 0.54, 0.72, -0.52, 0.30), XF(1.04), XF(-6.0), XF(-4.5), XF(21.0), XF(0.72) },
    { K5(-0.58, 0.60, -0.56, 0.52, -0.48), K5(0.54, -0.60, 0.58, -0.46, 0.40), XF(1.56), XF(-12.0), XF(-7.5), XF(6.2), XF(0.80) },
    { K5(0.34, 0.40, -0.24, -0.46, 0.56), K5(-0.40, 0.18, 0.44, -0.20, -0.58), XF(1.24), XF(0.0), XF(5.0), XF(4.0), XF(0.30) },
    { K5(-0.74, 0.68, -0.64, 0.66, -0.54), K5(0.70, -0.66, 0.72, -0.60, 0.62), XF(0.88), XF(2.0), XF(10.5), XF(11.0), XF(0.46) },
    { K5(0.78, -0.74, 0.72, -0.68, 0.66), K5(-0.68, 0.72, -0.74, 0.62, -0.58), XF(0.54), XF(4.0), XF(-13.0), XF(26.0), XF(0.86) },
};
#define R4(a, b, c, d) { XF(a), XF(b), XF(c), XF(d) }
static const int32_t SYN_RATIOS[SPECIES][4] = {
    R4(1.00, 1.48, 2.09, 3.12), R4(1.00, 1.21, 1.83, 2.74), R4(1.00, 1.62, 2.41, 3.85),
    R4(1.00, 1.33, 2.67, 4.05), R4(1.00, 1.13, 1.94, 3.41), R4(1.00, 1.77, 2.91, 4.42),
};
static const int32_t SYN_BASE_MUL[SPECIES] = { XF(2.4), XF(3.1), XF(1.35), XF(2.7), XF(2.0), XF(1.75) };
static const int32_t SYN_STRID_HZ[SPECIES] = { 46 << 16, 112 << 16, 24 << 16, 72 << 16, 138 << 16, 32 << 16 };   /* Q16 */
#define R3(a, b, c) { XF(a), XF(b), XF(c) }
static const int32_t CHIM_RATIOS[SPECIES][3] = {
    R3(1.000, 1.498, 2.000), R3(1.000, 1.414, 2.000), R3(1.000, 1.059, 1.498),
    R3(1.000, 1.189, 1.782), R3(1.000, 1.335, 2.245), R3(1.000, 1.260, 1.587),
};
static const int32_t HILB_A[4] = { C31(0.47940087), C31(0.87621849), C31(0.97659759), C31(0.99749926) };
static const int32_t HILB_B[4] = { C31(0.16175850), C31(0.73302893), C31(0.94534970), C31(0.99059756) };

/* ---- the values ---- */
enum {
    V_MORPH, V_THROAT, V_GRIT, V_PADR, V_CALL, V_SCALE, V_OCT,
    V_ARTIC, V_ARATE, V_ADEPTH, V_GLIDE,
    V_BODE, V_BSHIFT, V_RMIX, V_RSIZE,
    V_ECO, V_DENSE, V_CHAOS, V_BPM,
    V_ATTACK, V_RELEASE, V_DRONE, V_RSEND, V_DSEND, NV
};
static int16_t V[NV + 1];
#define PRESET_V NV                                          /* the engine */
static int16_t seen_call;

/* ---- the state ---- */
static uint32_t rng_state; /* set by reset: here in the SRAM1 overlay (tools/mkld.py) */
static volatile uint8_t eco_on;
static uint8_t key_notes[KEYS];
static int32_t k_live[5];
static struct {
    int32_t target_note, cur_note, vel, morph_off, pitch_kick;   /* Q24 */
    uint8_t gate, call_mode;
    int32_t call_hold;
    struct xd_env amp_env, artic_env;
} Vc;
static struct {
    struct { int32_t f[KL_SEGS], b[KL_SEGS]; } ring[KL_BUF];   /* a row a sample: each segment's waves */
    uint8_t w;
    uint32_t glot_ph, syll_ph;
    int32_t ms_x, ms_v, breath_lp, lip_lp, dc_x, dc_y, throat_fb;
} fauna;
static struct {
    uint32_t imp1_ph, imp2_ph, burst_ph, sub_ph;
    int32_t click1, click2, burst_env;
    struct xd_svf chitin[4];
} synsect;
static struct {
    struct xd_svf bp[3];
    uint32_t lfo1_ph, lfo2_ph;
    int32_t lp_noise;
} chimera;
typedef struct { int32_t x1, x2, y1, y2; } ap2_t;
static struct {
    ap2_t a[4], b[4];
    int32_t b_delay, mix;
    uint32_t ph;
} bode;
static struct {
    uint32_t lfo_ph, sh_ph;
    int32_t sh_val, sh_smooth, sh_k[5];
} artic;
static struct {
    int32_t next_fauna, next_syn, next_wind;
    int32_t syn_boost, wind_note, wind_swell;
} eco;
static struct xd_reverb reverb;

static volatile struct {
    uint8_t engine, artic_on, bode_on, drone_mode;
    int32_t morph, throat_size, grit, artic_depth, rev_mix, eco_density, eco_chaos;   /* Q24 */
    int32_t artic_rate16;                                    /* Hz Q16 */
    int32_t glide31;                                         /* Q31 */
    int32_t bode_hz16;                                       /* Hz Q16, signed */
    int32_t k_chim, chim_sq;                                 /* CHIMERA's damping and its sqrt x 0.92, Q24 */
    int32_t beat_samples;
} P;

static uint32_t fast_u32(void)
{
    uint32_t x = rng_state;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    rng_state = x;
    return x;
}
static int32_t noise(void) { return (int32_t)fast_u32() >> 7; }   /* -1..1, Q24 */
static int32_t lerp(int32_t a, int32_t b, int32_t f) { return a + mx(b - a, f); }

static void rebuild_scale(void)
{
    int k, oct = V[V_OCT] * 12, base = 48 + oct;
    for (k = 0; k < KEYS; k++) {
        int p;
        switch (V[V_SCALE]) {
        case SC_HIJAZ: p = base + (k / 7) * 12 + SC_HIJAZ_T[k % 7]; break;
        case SC_HIRA: p = base + (k / 5) * 12 + SC_HIRA_T[k % 5]; break;
        case SC_WHOLE: p = base + (k / 6) * 12 + SC_WHOLE_T[k % 6]; break;
        default: p = 47 + k + oct; break;
        }
        key_notes[k] = (uint8_t)xclamp(p, 28, 96);
    }
}

static void trigger_note(int32_t note, int32_t vel, int one_shot, int32_t hold, int32_t morph_off, int32_t pitch_kick)
{
    int was_idle = Vc.amp_env.level < (int32_t)(0.02 * (1 << 30)) && !Vc.gate, j;
    Vc.target_note = xclamp(note, 24 * X1, 100 * X1);
    if (was_idle) Vc.cur_note = Vc.target_note;
    Vc.vel = xclamp(vel, XF(0.25), X1);
    Vc.morph_off = morph_off;
    Vc.pitch_kick = pitch_kick;
    Vc.gate = 1;
    Vc.call_mode = (uint8_t)one_shot;
    Vc.call_hold = hold;
    xd_env_gate(&Vc.amp_env, 1);
    xd_env_gate(&Vc.artic_env, 1);
    for (j = 0; j < 5; j++) artic.sh_k[j] = noise();
    synsect.burst_env = X1;
}

static void trigger_random_call(int32_t chaos)
{
    uint32_t r = fast_u32();
    int k = (int)(r % KEYS);
    int32_t vel = XF(0.68) + (int32_t)(((r >> 8) & 255u) * (uint32_t)(XF(0.30) / 255));
    int32_t hold = 4480 + (int32_t)((11520u * ((r >> 16) & 255u)) / 255u);
    int32_t moff = mx(noise(), XF(0.4) + mx(XF(2.2), chaos));
    int32_t pkick = mx(noise(), XF(2.5) + mx(XF(9.0), chaos));
    trigger_note(key_notes[k] * X1, vel, 1, hold, moff, pkick);
}

static void release_voice(void)
{
    Vc.gate = 0;
    xd_env_gate(&Vc.amp_env, 0);
    xd_env_gate(&Vc.artic_env, 0);
}

/* 1 / d (Q28, 1 <= d < 8) in Q31: Newton from 48/17 - 32/17 m, m = d / 2^e in 0.5..1 */
static int32_t recip31(int32_t d28)
{
    int32_t m = d28, r, e;
    int sh = 0, k;
    while (m < 0x40000000) { m <<= 1; sh++; }                /* m Q31, d = m 2^(3 - sh) */
    r = C30(16.0 / 17) + m31(0x7fffffff - m, C30(32.0 / 17));   /* 48/17 - 32/17 m, Q30 */
    for (k = 0; k < 3; k++) {
        e = C30(1.0) - m31(m, r);
        r += m31(r, e) * 2;
    }
    return r >> (2 - sh);                                    /* 1 / d = r 2^(sh - 3): Q31 */
}

/* the SVF's band output only (as xd_svf_next's) */
static int32_t svf_band(struct xd_svf *f, int32_t x)
{
    int32_t v3 = x - f->s2, v1 = m31_2(f->s1, f->a1, v3, f->a2), v2 = f->s2 + m31_2(f->s1, f->a2, v3, f->a3);
    f->s1 = 2 * v1 - f->s1;
    f->s2 = 2 * v2 - f->s2;
    return v1;
}

/* the SVF with its damping given (the example's svf_set_k): k Q28 */
static void svf_set_k(struct xd_svf *f, int32_t hz16, int32_t k28)
{
    int32_t x = m31(hz16, C31(0.402123859659)), x2, g, den;
    if (x > C28(1.22)) x = C28(1.22);
    if (x < C28(0.002)) x = C28(0.002);
    x2 = m28(x, x);
    g = C28(0.05396825);
    g = C28(0.13333333) + m28(x2, g);
    g = C28(0.33333333) + m28(x2, g);
    g = C28(1.0) + m28(x2, g);
    g = m28(x, g);
    f->k = xclamp(k28, C28(0.022), C28(1.8));
    den = C28(1.0) + m28(g, g + f->k);
    f->a1 = recip31(den);
    f->a2 = m31(g, f->a1) * 8;
    f->a3 = m31(g, f->a2) * 8;
}

/* xd_softclip, its product kept in Q31 (x 1.5 needs the room) */
static inline int32_t sclip(int32_t x)
{
    if (x >= X1) return X1;
    if (x <= -X1) return -X1;
    return m31(x, (XF(1.5) - (m31(x, x * 128) >> 1)) * 64) * 2;
}

static int32_t run_ap2(ap2_t *st, int32_t c, int32_t x)
{
    int32_t y = m31(x - st->y2, c) + st->x2;
    st->x2 = st->x1;
    st->x1 = x;
    st->y2 = st->y1;
    st->y1 = y;
    return y;
}

/* Hz Q16 of a note (Q24), x a factor (Q24), within lo .. hi Hz */
static int32_t note_hz_x(int32_t note, int32_t mul, int lo, int hi)
{
    int32_t h = xd_note_hz(xclamp(note, 0, 127 * X1)) >> 4;   /* Q12, room for the factor */
    return xclamp(mx(mul, h), lo << 12, hi << 12) << 4;   /* h as b: exact below 4 kHz */
}

static int32_t wet_now, wet_prev, half_in, master_env;
static int alt;

static void bs_fx(struct xeng_fx *o)                /* the reverb / delay, on the DSP */
{
    o->rev_size = xh_rev_size(reverb.decay);
    o->rev_damp = 28;
}

XO_CODE static void render(int16_t *out, int n)
{
    int32_t a_env, lfo_s, mod_sig, eff_morph, spf, len_mul, pitch_off, pitch_env, syll_hz, grit_bias, syll_osc;
    int32_t k31[5], seg_q16, seg_c0, seg_c1, fauna_note, eff_grit, w31, stiff31, damp31, cubic31, breath_k31;
    int32_t ex_pulse, ex_ms, ex_breath, syn_amp_mod = 0, chim_g[3] = { 0, 0, 0 }, syn_gain[4] = { 0, 0, 0, 0 };
    int32_t bode_target, block_peak = 0, vel_g;
    uint32_t fauna_inc, syn_inc1 = 0, syn_inc2 = 0, bode_inc;
    int sp0, sp1, j, i, eng = P.engine, seg_d0, bode_neg;
    int run_fauna = eng == ENG_FAUNA || eng == ENG_SWARM, run_synsect = eng == ENG_SYNSECT || eng == ENG_SWARM;
    int run_chimera = eng == ENG_CHIMERA || eng == ENG_SWARM;
    const fauna_spec_t *s0, *s1;

    if (!xh_int_fx) xh_fx_send(P.rev_mix, 0);
    if (eco_on) {                                            /* the ecosystem */
        eco.next_fauna -= n;
        if (eco.next_fauna <= 0) {
            int32_t dens, base_gap, jitter;
            if (!Vc.gate || Vc.call_mode) trigger_random_call(P.eco_chaos);
            dens = XF(0.20) + mx(XF(0.80), P.eco_density);
            base_gap = mx(XF(2.6) - mx(XF(2.1), dens), P.beat_samples);   /* the count as b: exact */
            jitter = XF(0.45) + mx(mx(XF(1.15), X1 / 2 + noise() / 2), XF(0.4) + mx(XF(0.8), P.eco_chaos));
            eco.next_fauna = xclamp(mx(jitter, base_gap), 4480, 144000);
        }
        eco.next_syn -= n;
        if (eco.next_syn <= 0) {
            int32_t gap;
            eco.syn_boost = XF(0.55) + mx(XF(0.45), X1 / 2 + noise() / 2);
            synsect.burst_env = X1;
            gap = mx(XF(1.2) - mx(XF(0.85), P.eco_density), P.beat_samples);
            eco.next_syn = xclamp(mx(XF(0.5) + X1 / 2 + noise() / 2, gap), 3840, 96000);
        }
        eco.next_wind -= n;
        if (eco.next_wind <= 0) {
            eco.wind_note = key_notes[fast_u32() % KEYS] * X1;
            eco.wind_swell = XF(0.65) + mx(XF(0.35), X1 / 2 + noise() / 2);
            eco.next_wind = mx(XF(2.0) + mx(XF(3.0), X1 / 2 + noise() / 2), P.beat_samples);
        }
        eco.syn_boost = m31(eco.syn_boost, C31(0.988));
        eco.wind_swell += m31(XF(0.45) - eco.wind_swell, C31(0.006));
    } else {
        eco.syn_boost = m31(eco.syn_boost, C31(0.94));
        eco.wind_swell = m31(eco.wind_swell, C31(0.94));
    }
    if (Vc.call_mode && Vc.gate) {                           /* a call's end */
        Vc.call_hold -= n;
        if (Vc.call_hold <= 0) {
            Vc.gate = 0;
            Vc.call_mode = 0;
            if (!P.drone_mode) { xd_env_gate(&Vc.amp_env, 0); xd_env_gate(&Vc.artic_env, 0); }
        }
    }

    /* the block: glide, articulation, the species' morph */
    Vc.cur_note += m31(Vc.target_note - Vc.cur_note, P.glide31);
    a_env = xd_env_next(&Vc.artic_env);
    artic.lfo_ph += 64 * xd_hz_inc(P.artic_rate16);
    lfo_s = xd_sin(artic.lfo_ph);
    {
        uint32_t ph = artic.sh_ph + 64 * xd_hz_inc(mx(P.artic_rate16, XF(0.65)));
        if (ph < artic.sh_ph) {
            artic.sh_val = noise();
            for (j = 0; j < 5; j++) artic.sh_k[j] = noise();
        }
        artic.sh_ph = ph;
    }
    artic.sh_smooth += m31(artic.sh_val - artic.sh_smooth, C31(0.14));
    mod_sig = P.artic_on ? mx(mx(XF(0.55), lfo_s) + mx(XF(0.45), artic.sh_smooth), P.artic_depth) : 0;

    eff_morph = P.morph + (Vc.call_mode ? Vc.morph_off : 0);
    while (eff_morph < 0) eff_morph += SPECIES * X1;
    while (eff_morph >= SPECIES * X1) eff_morph -= SPECIES * X1;
    sp0 = eff_morph >> 24;
    sp1 = (sp0 + 1) % SPECIES;
    spf = eff_morph & (X1 - 1);
    s0 = &FAUNA_SPECS[sp0];
    s1 = &FAUNA_SPECS[sp1];
    len_mul = lerp(s0->len_mul, s1->len_mul, spf);
    pitch_off = lerp(s0->pitch_off, s1->pitch_off, spf);
    pitch_env = lerp(s0->pitch_env, s1->pitch_env, spf);
    syll_hz = lerp(s0->syll_hz, s1->syll_hz, spf);
    grit_bias = lerp(s0->grit_bias, s1->grit_bias, spf);
    /* syll_hz (0.7 + 0.035 artic Hz), a block's phase step */
    fauna.syll_ph += 64 * xd_hz_inc(mx(XF(0.7) + mx(P.artic_rate16 << 8, XF(0.035)), syll_hz >> 8));
    syll_osc = mx(xd_sin(fauna.syll_ph), XF(0.25) + mx(XF(0.75), a_env));
    for (j = 0; j < 5; j++) {
        int32_t kb = lerp(s0->k_base[j], s1->k_base[j], spf), kp = lerp(s0->k_peak[j], s1->k_peak[j], spf), kv;
        kv = kb + mx(kp - kb, xclamp(a_env + mx(XF(0.30), syll_osc), 0, X1));
        if (P.artic_on) {
            int32_t ls = mx(XF(0.45), lfo_s), m_j = mx(XF(0.55), artic.sh_k[j]) + ((j & 1) ? -ls : ls);
            kv += mx(m_j, mx(XF(0.55), P.artic_depth));
        }
        kv += mx(P.throat_size - X1 / 2, j >= 3 ? -XF(0.35) : XF(0.22));
        k_live[j] = xclamp(kv, -XF(0.95), XF(0.95));
        k31[j] = k_live[j] * 128;
    }
    seg_q16 = xclamp(mx(mx(XF(3.4), len_mul), XF(0.42) + mx(XF(1.55), P.throat_size)), XF(1.15), XF(10.5)) >> 8;
    seg_d0 = seg_q16 >> 16;
    seg_c1 = m31((seg_q16 & 0xffff) << 15, C31(0.986));        /* the read between two taps, x 0.986 */
    seg_c0 = C31(0.986) - seg_c1;

    /* the glottis: its note (halves, no overflow), Hz, the mass-spring */
    fauna_note = (Vc.cur_note >> 1) + (mx(pitch_off, XF(0.45)) >> 1) + (mx(pitch_env + Vc.pitch_kick, a_env) >> 1)
               + (mx(mod_sig, XF(5.0)) >> 1) + (mx(syll_osc, XF(1.4)) >> 1);
    {
        int32_t hz16 = xclamp(xd_note_hz(xclamp(fauna_note, 0, 63 * X1) * 2), 42 << 16, 2600 << 16), w;
        fauna_inc = xd_hz_inc(hz16);
        eff_grit = xclamp(mx(XF(0.55), P.grit) + mx(XF(0.45), grit_bias), XF(0.05), XF(0.98));
        w = xclamp(m31(hz16, C31(0.0502654825)), XF(0.015), XF(0.52));   /* 2 pi hz / 32000, Q24 */
        w31 = w * 128;
        stiff31 = mx(m31(w31, w31), X1 + mx(XF(0.55), eff_grit));
        damp31 = m31(w31, (XF(0.28) - mx(XF(0.14), eff_grit)) * 128);
        cubic31 = m31(stiff31, mx(XF(0.22), eff_grit) * 128);
        breath_k31 = (XF(0.28) + mx(XF(0.55), eff_grit)) * 128;
        ex_pulse = XF(0.64) - mx(XF(0.22), eff_grit);
        ex_ms = XF(0.36) + mx(XF(0.44), eff_grit);
        ex_breath = XF(0.10) + mx(XF(0.34), eff_grit);
    }

    if (run_synsect) {
        int32_t bm = lerp(SYN_BASE_MUL[sp0], SYN_BASE_MUL[sp1], spf), shz = lerp(SYN_STRID_HZ[sp0], SYN_STRID_HZ[sp1], spf);
        int32_t base16 = note_hz_x(Vc.cur_note + mx(mod_sig, XF(3.0)), mx(bm, XF(1.65) - mx(XF(1.10), P.throat_size)), 260, 4800);
        int32_t q_damp = XF(0.14) - mx(XF(0.095), xclamp(XF(0.35) + mx(XF(0.65), P.grit), 0, X1)), burst_rate16, b1, b2, pulse, chirp, strid;
        int c;
        for (c = 0; c < 4; c++) {
            int32_t r = lerp(SYN_RATIOS[sp0][c], SYN_RATIOS[sp1][c], spf);
            int32_t cf = xclamp(mx(r, base16 >> 4), 220 << 12, 11800 << 12) << 4;
            svf_set_k(&synsect.chitin[c], cf, q_damp * 16);
            syn_gain[c] = XF(0.28) + mx(XF(0.72), synsect.chitin[c].k >> 4);
            if (c & 1) syn_gain[c] = -syn_gain[c];
        }
        burst_rate16 = (int32_t)(XF(0.8) >> 8) + mx(P.artic_rate16, XF(0.44)) + (eco_on ? mx(XF(1.2), P.eco_density) >> 8 : 0);
        synsect.burst_ph += 64 * xd_hz_inc(burst_rate16);
        synsect.sub_ph += 64 * xd_hz_inc(mx(burst_rate16, XF(2.73)));
        b1 = xd_sin(synsect.burst_ph);
        b2 = xd_sin(synsect.sub_ph);
        pulse = b1 > -XF(0.15) ? mx(b1 + XF(0.15), XF(0.87)) : 0;
        chirp = mx(pulse, XF(0.45) + mx(XF(0.55), b2 > 0 ? b2 : 0));
        synsect.burst_env += m31(chirp - synsect.burst_env, C31(0.22));
        syn_amp_mod = xclamp(synsect.burst_env + mx(eco.syn_boost, XF(0.65)) + mx(a_env, XF(0.45)), XF(0.12), X1);
        /* the Hz (Q16) as mx's b: exact while under 256 Hz */
        strid = mx(XF(0.7) + mx(XF(0.6), syn_amp_mod), mx(XF(0.55) + mx(XF(1.25), X1 - P.throat_size), shz));
        strid = xclamp(mx(X1 + mx(XF(0.35), mod_sig), strid), 14 << 16, 340 << 16);
        syn_inc1 = xd_hz_inc(strid);
        syn_inc2 = xd_hz_inc(mx(XF(1.13) + mx(XF(0.24), P.grit), strid));
    }

    if (run_chimera) {
        int32_t c_lfo1, c_lfo2, c_note, root16, k_chim = P.k_chim, sq = P.chim_sq;
        int b;
        chimera.lfo1_ph += 64 * xd_hz_inc((int32_t)(XF(0.18) >> 8) + mx(P.artic_rate16, XF(0.039)));
        chimera.lfo2_ph += 64 * xd_hz_inc((int32_t)(XF(0.29) >> 8) + mx(P.artic_rate16, XF(0.0288)));
        c_lfo1 = xd_sin(chimera.lfo1_ph);
        c_lfo2 = xd_sin(chimera.lfo2_ph);
        c_note = eng == ENG_SWARM && eco_on && !Vc.gate && eco.wind_note > 20 * X1 ? eco.wind_note : Vc.cur_note;
        root16 = note_hz_x(c_note + mx(mod_sig, XF(1.6)), XF(0.65) + mx(XF(1.15), X1 - P.throat_size), 85, 3200);
        for (b = 0; b < 3; b++) {
            int32_t ratio = lerp(CHIM_RATIOS[sp0][b], CHIM_RATIOS[sp1][b], spf), det, fh, pan;
            det = b == 0 ? X1 + mx(XF(0.008), c_lfo1) : b == 1 ? X1 - mx(XF(0.011), c_lfo2) : X1 + mx(XF(0.013), mx(c_lfo1, c_lfo2));
            fh = xclamp(mx(det, mx(ratio, root16 >> 4)), 70 << 12, 9500 << 12) << 4;
            svf_set_k(&chimera.bp[b], fh, k_chim * 16);
            pan = b == 0 ? XF(0.78) + mx(XF(0.22), c_lfo1) : b == 1 ? XF(0.72) + mx(XF(0.28), c_lfo2) : XF(0.65) - mx(XF(0.35), c_lfo1);
            chim_g[b] = mx(pan, sq);
        }
    }

    bode_inc = xd_hz_inc(xabs(P.bode_hz16));
    bode_neg = P.bode_hz16 >= 0;                             /* the sign of the sine path: - for an upward shift */
    bode_target = P.bode_on ? X1 : 0;
    vel_g = XF(0.55) + mx(XF(0.45), Vc.vel);

    for (i = 0; i < n; i++) {
        int32_t amp = xd_env_next(&Vc.amp_env), v_env, nz = noise(), y_fauna = 0, y_syn = 0, y_chim = 0, dry, y, ay;
        if (P.drone_mode && amp < XF(0.72)) amp = XF(0.72);
        v_env = mx(amp, vel_g);
        if (run_fauna && v_env > XF(0.0005)) {
            int32_t gp, pulse, drive, force, breath, exc, f_in[KL_SEGS], b_in[KL_SEGS], *wf;
            int32_t lip_in, raw_lip, yv, x3;
            int s;
            uint8_t w = fauna.w;
            fauna.glot_ph += fauna_inc;
            gp = (int32_t)(fauna.glot_ph >> 8);
            if (gp < XF(0.42)) {
                int32_t u = mx(gp, XF(1.0 / 0.42));
                pulse = mx(mx(u, u), XF(3.0) - 2 * u);
            } else if (gp < XF(0.58)) {
                int32_t u = mx(gp - XF(0.42), XF(1.0 / 0.16));
                pulse = X1 - mx(u, u);
            } else pulse = 0;
            pulse = mx(pulse, XF(1.85)) - XF(0.52);
            drive = pulse + mx(XF(0.28), fauna.throat_fb);
            x3 = mx(mx(fauna.ms_x, fauna.ms_x), fauna.ms_x);
            force = m31(drive - fauna.ms_x, stiff31) - m31(fauna.ms_v, damp31) - m31(x3, cubic31);
            fauna.ms_v = xclamp(fauna.ms_v + force, -XF(1.4), XF(1.4));
            fauna.ms_x = xclamp(fauna.ms_x + fauna.ms_v, -XF(1.4), XF(1.4));
            fauna.breath_lp += m31(nz - fauna.breath_lp, breath_k31);
            breath = nz - fauna.breath_lp;
            exc = mx(mx(pulse, ex_pulse) + mx(fauna.ms_x, ex_ms) + mx(breath, ex_breath), v_env);
            const int32_t *r0f = fauna.ring[(w - seg_d0) & KL_MASK].f, *r1f = fauna.ring[(w - seg_d0 - 1) & KL_MASK].f;
            for (s = 0; s < KL_SEGS; s++) {
                f_in[s] = m31_2(r0f[s], seg_c0, r1f[s], seg_c1);
                b_in[s] = m31_2(r0f[s + KL_SEGS], seg_c0, r1f[s + KL_SEGS], seg_c1);
            }
            wf = fauna.ring[w].f;                            /* the new waves straight into the row (not one read) */
            wf[0] = sclip(exc + m31(b_in[0], C31(0.62)));
            fauna.throat_fb = b_in[0];
            for (j = 0; j < 5; j++) {
                int32_t wj = m31(f_in[j] - b_in[j + 1], k31[j]);
                wf[j + 1] = sclip(f_in[j] + wj);
                wf[KL_SEGS + j] = sclip(b_in[j + 1] + wj);
            }
            lip_in = f_in[KL_SEGS - 1];
            fauna.lip_lp += m31(lip_in - fauna.lip_lp, C31(0.42));
            wf[2 * KL_SEGS - 1] = sclip(-m31(fauna.lip_lp, C31(0.78)));
            fauna.w = (uint8_t)((w + 1u) & KL_MASK);
            raw_lip = lip_in - m31(fauna.lip_lp, C31(0.72));
            yv = raw_lip - fauna.dc_x + m31(fauna.dc_y, C31(0.992));
            fauna.dc_x = raw_lip;
            fauna.dc_y = yv;
            y_fauna = mx(yv, XF(1.18));
        } else if (run_fauna) {
            fauna.ms_x = m31(fauna.ms_x, C31(0.995));
            fauna.ms_v = m31(fauna.ms_v, C31(0.995));
            fauna.throat_fb = m31(fauna.throat_fb, C31(0.99));
        }
        if (run_synsect) {
            int32_t gate = eng == ENG_SWARM ? xclamp(mx(v_env, XF(0.75)) + (eco_on ? XF(0.45) + mx(XF(0.45), eco.syn_boost) : 0), 0, X1)
                                            : xclamp(v_env + (eco_on ? mx(eco.syn_boost, XF(0.75)) : 0), 0, X1);
            if (gate > XF(0.002)) {
                uint32_t ph = synsect.imp1_ph + syn_inc1;
                int32_t imp, body = 0, anz = xabs(nz);
                int c;
                if (ph < synsect.imp1_ph) synsect.click1 = XF(0.85) + mx(XF(0.30), anz);
                synsect.imp1_ph = ph;
                ph = synsect.imp2_ph + syn_inc2;
                if (ph < synsect.imp2_ph) synsect.click2 = -(XF(0.72) + mx(XF(0.30), anz));
                synsect.imp2_ph = ph;
                imp = mx(synsect.click1 + synsect.click2, syn_amp_mod) + mx(mx(nz, XF(0.04) + mx(XF(0.10), P.grit)), syn_amp_mod);
                synsect.click1 = m31(synsect.click1, C31(0.62));
                synsect.click2 = m31(synsect.click2, C31(0.62));
                for (c = 0; c < 4; c++) {
                    body += mx(svf_band(&synsect.chitin[c], imp), syn_gain[c]);
                }
                y_syn = mx(mx(body, XF(1.35)), gate);
            }
        }
        if (run_chimera) {
            int32_t gate = eng == ENG_SWARM ? xclamp(mx(v_env, XF(0.55)) + (eco_on ? XF(0.40) + mx(XF(0.38), eco.wind_swell) : 0), 0, X1)
                                            : xclamp(v_env + (eco_on ? mx(eco.wind_swell, XF(0.65)) : 0), 0, X1);
            if (gate > XF(0.002)) {
                int32_t c_in, c_sum = 0;
                int b;
                chimera.lp_noise += m31(nz - chimera.lp_noise, C31(0.55));
                c_in = mx(XF(0.65), nz) + mx(XF(0.35), chimera.lp_noise);
                for (b = 0; b < 3; b++) {
                    c_sum += mx(svf_band(&chimera.bp[b], c_in), chim_g[b]);
                }
                y_chim = mx(mx(c_sum, XF(0.95)), gate);
            }
        }
        switch (eng) {
        case ENG_FAUNA: dry = mx(y_fauna, XF(0.88)); break;
        case ENG_SYNSECT: dry = mx(y_syn, XF(0.86)); break;
        case ENG_CHIMERA: dry = mx(y_chim, XF(0.88)); break;
        default: dry = mx(y_fauna, XF(0.74)) + mx(y_syn, XF(0.48)) + mx(y_chim, XF(0.42)); break;
        }
        bode.mix += m31(bode_target - bode.mix, C31(0.004));
        if (bode.mix > XF(0.001)) {
            int32_t xa = dry, xb = bode.b_delay, sv, cv, shifted;
            int s;
            bode.b_delay = dry;
            for (s = 0; s < 4; s++) {
                xa = run_ap2(&bode.a[s], HILB_A[s], xa);
                xb = run_ap2(&bode.b[s], HILB_B[s], xb);
            }
            bode.ph += bode_inc;
            sv = xd_sin(bode.ph);
            cv = xd_sin(bode.ph + 0x40000000u);
            shifted = mx(xa, cv) + (bode_neg ? -mx(xb, sv) : mx(xb, sv));
            dry += mx(shifted - dry, bode.mix);
        }
        if (!xh_int_fx) y = dry;                                /* the reverb / echo: the DSP's (xh_fx_send) */
        else if ((alt ^= 1)) {
            half_in = dry;
            y = dry + mx((wet_prev + wet_now) / 2, P.rev_mix);
        } else {
            wet_prev = wet_now;
            wet_now = xd_reverb_next(&reverb, (half_in + dry) / 2);
            y = dry + mx(wet_prev, P.rev_mix);
        }
        y = xd_softclip(mx(y, XF(0.94)));
        ay = xabs(y);
        if (ay > block_peak) block_peak = ay;
        out[i] = (int16_t)m31(y, 29000 << 7);
    }
    if (block_peak > master_env) master_env += m31(block_peak - master_env, C31(0.30));
    else master_env = m31(master_env, C31(0.92));
}

/* ---- the panel's side ---- */
static int32_t blk_glide(int32_t ms16) { return xd_div(6 << 16, (6 << 16) + ms16, 31); }   /* Q31 */

static void bs_apply(void)
{
    int32_t g = xpct(V[V_GLIDE]), u, a = xpct(V[V_ATTACK]), r = xpct(V[V_RELEASE]), ar = xpct(V[V_ARATE]);
    int32_t glide_ms8 = 768 + (mx(XF(320.0 / 256), mx(g, g)) >> 8);   /* 3 + 320 g^2 ms, Q8 */
    P.engine = (uint8_t)xclamp(V[PRESET_V], 0, ENGINES - 1);
    P.artic_on = (uint8_t)V[V_ARTIC];
    P.bode_on = (uint8_t)V[V_BODE];
    P.drone_mode = (uint8_t)V[V_DRONE];
    P.morph = V[V_MORPH] * (X1 / 4);
    P.throat_size = xpct(V[V_THROAT]);
    P.grit = xpct(V[V_GRIT]);
    P.artic_rate16 = (int32_t)(XF(0.8) >> 8) + (mx(XF(18.0), mx(ar, ar)) >> 8);
    P.artic_depth = xpct(V[V_ADEPTH]);
    P.glide31 = xd_glide(glide_ms8 / 64);                    /* at the block rate: 500 a second */
    u = 2 * xpct(V[V_BSHIFT]) - X1;
    P.bode_hz16 = mx(u, XF(25.0) + mx(XF(95.0), xabs(u))) >> 8;
    P.rev_mix = mx(xpct(V[V_RMIX]), XF(0.88));
    P.eco_density = xpct(V[V_DENSE]);
    P.k_chim = xclamp(XF(0.024) + mx(XF(0.055), P.grit), XF(0.024), XF(0.085));
    P.chim_sq = mx(xd_sqrt(P.k_chim), XF(0.92));
    P.eco_chaos = xpct(V[V_CHAOS]);
    P.beat_samples = 1920000 / xclamp(V[V_BPM], 50, 180);
    reverb.decay = XF(0.25) + mx(XF(0.70), xpct(V[V_RSIZE]));
    reverb.damp = XF(0.28);
    {
        int32_t atk_ms = XF(4.0 / 256) + mx(XF(460.0 / 256), mx(a, a)), rel_ms = XF(45.0 / 256) + mx(XF(1650.0 / 256), mx(r, r));   /* ms / 256, Q24 = ms Q16 */
        xd_env_set(&Vc.amp_env, atk_ms >> 8, 180 * 256, XF(0.82), rel_ms >> 8);
        /* the articulation at the block rate (500 a second): 1 / (1 + ms / 6) */
        Vc.artic_env.a = blk_glide((6 << 16) + mx(XF(90.0 / 256), a));
        Vc.artic_env.d = blk_glide((140 << 16) + mx(XF(380.0 / 256), r));
        Vc.artic_env.r = blk_glide(160 << 16);
        Vc.artic_env.s = XF(0.15) * 64;
    }
    rebuild_scale();
    if (V[V_ECO] && !eco_on) eco.next_fauna = eco.next_syn = eco.next_wind = 0;
    eco_on = (uint8_t)V[V_ECO];
    if (V[V_CALL] != seen_call) trigger_random_call(XF(0.65));
    seen_call = V[V_CALL];
    xh_send(1, V[V_RSEND] * 32767 / 100, V[V_DSEND] * 32767 / 100);
}

static void bs_preset(int n) { V[PRESET_V] = (int16_t)xclamp(n, 0, ENGINES - 1); bs_apply(); }

static int midi_note = -1;
static uint8_t pads_down;

static void bs_key(int note, int vel)
{
    if (vel) { midi_note = note; trigger_note(note * X1, xd_div(vel, 127, 24), 0, 0, 0, 0); }
    else if (note == midi_note) {
        midi_note = -1;
        if (!pads_down && !P.drone_mode) release_voice();
    }
}

static void bs_stop(void)
{
    V[V_ECO] = 0;
    eco_on = 0;
    midi_note = -1;
    release_voice();
}

static void bs_control(int c, int v)
{
    if (c == XC_PLAY) {
        V[V_ECO] = !V[V_ECO];
        if (V[V_ECO]) eco.next_fauna = eco.next_syn = eco.next_wind = 0;
        eco_on = (uint8_t)V[V_ECO];
    }
    if (c == XC_PAD) {
        int p = v & 7;
        if (v & 0x100) {
            pads_down |= (uint8_t)(1 << p);
            trigger_note(key_notes[p + (V[V_PADR] ? 8 : 0)] * X1, XF(0.88), 0, 0, 0, 0);
        } else {
            pads_down &= (uint8_t)~(1 << p);
            if (!pads_down && midi_note < 0 && !P.drone_mode) release_voice();
        }
    }
}

static int bs_pad_leds(void) { return pads_down; }

static void bs_reset(void)
{
    memset(&Vc, 0, sizeof Vc);
    memset(&fauna, 0, sizeof fauna);
    memset(&synsect, 0, sizeof synsect);
    memset(&chimera, 0, sizeof chimera);
    memset(&bode, 0, sizeof bode);
    memset(&artic, 0, sizeof artic);
    memset(&eco, 0, sizeof eco);
    memset(&reverb, 0, sizeof reverb);
    eco.wind_note = 55 * X1;
    rng_state = 0x2468ACE1u;
    wet_now = wet_prev = half_in = master_env = 0;
    alt = 0;
    pads_down = 0;
    midi_note = -1;
    memset(V, 0, sizeof V);
    V[V_MORPH] = 16; V[V_THROAT] = 50; V[V_GRIT] = 45; V[V_ARTIC] = 1; V[V_ARATE] = 44; V[V_ADEPTH] = 58;
    V[V_GLIDE] = 28; V[V_BODE] = 1; V[V_BSHIFT] = 64; V[V_RMIX] = 38; V[V_RSIZE] = 68; V[V_ATTACK] = 16;
    V[V_RELEASE] = 46; V[V_DENSE] = 58; V[V_CHAOS] = 48; V[V_BPM] = 112;
    seen_call = 0;
    eco_on = 0;
    bs_apply();
}

static const struct xsdk SDK = { bs_reset, bs_preset, bs_apply, bs_key, bs_stop, render, bs_control, 0, 0, 1 };   /* dry: no analog filter */
static void bs_init(uint32_t rate) { (void)rate; xh_start(&SDK); }
static int bs_busy(void) { return eco_on; }

/* ---- pages ---- */
static const char *const PADR[2] = { "1-8", "9-16" };

static const struct xeng_item FOREST_ITEMS[] = {
    { "engine", PRESET_V, 0, ENGINES - 1, ENG_NAME }, { "species", V_MORPH, 0, SPECIES * 4 - 1, MORPH_NAME },
    { "throat", V_THROAT, 0, 100, 0 }, { "grit", V_GRIT, 0, 100, 0 }, { "call", V_CALL, 0, 0, XENG_ACTION },
    { "pads", V_PADR, 0, 1, PADR }, { "scale", V_SCALE, 0, SCALES - 1, SCALE_NAME }, { "octave", V_OCT, -1, 1, 0 },
};
static const struct xeng_item ARTIC_ITEMS[] = {
    { "articulate", V_ARTIC, 0, 1, X_ONOFF }, { "rate", V_ARATE, 0, 100, 0 }, { "depth", V_ADEPTH, 0, 100, 0 },
    { "glide", V_GLIDE, 0, 100, 0 },
};
static const struct xeng_item BODE_ITEMS[] = {
    { "shifter", V_BODE, 0, 1, X_ONOFF }, { "shift", V_BSHIFT, 0, 100, 0 }, { "reverb", V_RMIX, 0, 100, 0 },
    { "size", V_RSIZE, 0, 100, 0 },
};
static const struct xeng_item ECO_ITEMS[] = {
    { "ecosystem", V_ECO, 0, 1, X_ONOFF }, { "density", V_DENSE, 0, 100, 0 }, { "chaos", V_CHAOS, 0, 100, 0 },
    { "tempo", V_BPM, 50, 180, 0 },
};
static const struct xeng_item MIX_ITEMS[] = {
    { "attack", V_ATTACK, 0, 100, 0 }, { "release", V_RELEASE, 0, 100, 0 }, { "drone", V_DRONE, 0, 1, X_ONOFF },
    { "rev send", V_RSEND, 0, 100, 0 }, { "dly send", V_DSEND, 0, 100, 0 },
};
static const struct xeng_item REV_KNOBS[] = {
    { "rev send", V_RSEND, 0, 100, 0 }, { "dly send", V_DSEND, 0, 100, 0 }, { "reverb", V_RMIX, 0, 100, 0 },
    { "size", V_RSIZE, 0, 100, 0 }, { "shift", V_BSHIFT, 0, 100, 0 }, { "glide", V_GLIDE, 0, 100, 0 },
    { "density", V_DENSE, 0, 100, 0 }, { "chaos", V_CHAOS, 0, 100, 0 },
};
static const struct xeng_item FADERS[] = {
    { "throat", V_THROAT, 0, 100, 0 }, { "grit", V_GRIT, 0, 100, 0 }, { "artic rate", V_ARATE, 0, 100, 0 },
    { "artic depth", V_ADEPTH, 0, 100, 0 }, { "attack", V_ATTACK, 0, 100, 0 }, { "release", V_RELEASE, 0, 100, 0 },
};

#if XUI
#include <stdio.h>
#include "kernel.h"
static void bs_status(char *b, int n)
{
    snprintf(b, (size_t)n, "%s %s%s", ENG_NAME[P.engine], MORPH_NAME[xclamp(V[V_MORPH], 0, SPECIES * 4 - 1)], eco_on ? " eco" : "");
}

#define BS_UI bs_status, 0
#else
#define BS_UI 0, 0
#endif

static const struct xeng_page PAGES[] = {
    XPAGE("FOREST", FOREST_ITEMS), XPAGE("ARTIC", ARTIC_ITEMS), XPAGE("SHIFT", BODE_ITEMS), XPAGE("ECO", ECO_ITEMS),
    { 0, 0, 0, 0, 0 }, XPAGE("MIX", MIX_ITEMS),
};

const struct xeng xeng_bioswarm = {
    "BIOSWARM", PAGES, XNPAGES(PAGES), ENG_NAME, ENGINES, V, NV + 1,
    bs_init, xh_preset, xh_apply, xh_post, xh_render, bs_busy, bs_fx, BS_UI, 0, 0, 1,
    REV_KNOBS, 8, FADERS, 6, XENG_NO_FILTER, V_BPM + 1, 0, 0, bs_pad_leds,
};

#ifndef __mcoldfire__
void bioswarm_test_set(int eco_state, int drone)              /* host tests */
{
    V[V_ECO] = (int16_t)eco_state;
    V[V_DRONE] = (int16_t)drone;
    bs_apply();
}
#endif
