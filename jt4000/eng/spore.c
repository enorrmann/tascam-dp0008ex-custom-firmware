/*
 * SPORE: the JT-4000 SDK's examples/spore (a Synplant: a 16-gene DNA, 2-op
 * FM, phase distortion / wavefolder, LFSR grit, pitch sweep, comb, a
 * 16-stage allpass disperser, a morphing SVF, an alien LFO; 3 voices, a
 * 16 kHz reverb) in fixed point, 32 kHz, through eng/xhost.c.  The sound
 * follows the example's render.
 *
 * The panel: HOME's jog = the 8 starter spores.  Pads: GROW, the mutant
 * branches around the seed (1-8 or 9-16); PLAY, the bred seed on the
 * scale.  PLAY: the spore arp.  F1 GROW: growth, mutate, plant the last
 * branch heard, undo, hear the seed; F2 / F3 the seed's 16 genes; F4 ARP;
 * EQ: the space and the sends.  MIDI notes play the seed.
 */
#include <string.h>
#include "xport.h"

#define VOICES 3
#define BRANCHES 16
#define COMB_LEN 256
#define COMB_MASK (COMB_LEN - 1)
#define DISP_STAGES 16
#define UNDO_DEPTH 4
enum {
    G_OSC_RATIO, G_FM_DEPTH, G_FM_ENV, G_OSC_WAVE, G_NOISE, G_PITCH_ENV, G_COMB_MIX, G_COMB_FB,
    G_DISP_AMT, G_DISP_FREQ, G_SVF_CUT, G_SVF_RES, G_SVF_MODE, G_ENV_ATT, G_ENV_DEC, G_LFO_MOD, GENES
};
typedef struct { int32_t g[GENES]; } dna_t;                 /* Q24, 0..1 */
enum { STARTERS = 8 };
enum { SCALE_HIJAZ, SCALE_MINOR, SCALE_PENTA, SCALE_CHROM, SCALES };
enum { ARP_UP, ARP_DOWN, ARP_ZIGZAG, ARP_RAND, ARP_BLOOM, ARP_PULSE, ARP_PATS };

static const char *const STARTER_NAME[STARTERS] = { "laser", "bubble", "alien", "goa", "swarm", "crystal", "acid", "void" };
static const char *const SCALE_NAME[SCALES] = { "hijaz", "minor", "penta", "chrom" };
static const char *const ARP_NAME[ARP_PATS] = { "up", "down", "zigzag", "random", "bloom", "pulse" };

/* the starters, percent: {ratio, fm_d, fm_e, wave, noise, p_env, comb_m, comb_f,
 *                         disp_a, disp_f, svf_c, svf_r, svf_m, att, dec, lfo} */
static const uint8_t STARTER_DNA[STARTERS][GENES] = {
    { 43, 20, 74, 34, 8, 10, 22, 78, 86, 42, 76, 56, 16, 1, 40, 22 },
    { 8, 64, 68, 46, 5, 30, 32, 24, 58, 30, 48, 78, 48, 3, 46, 76 },
    { 68, 42, 56, 62, 14, 86, 62, 14, 78, 54, 62, 64, 34, 7, 56, 52 },
    { 43, 30, 50, 72, 4, 50, 26, 72, 34, 58, 68, 62, 8, 1, 50, 26 },
    { 86, 68, 42, 58, 46, 54, 72, 88, 46, 72, 64, 58, 42, 4, 48, 86 },
    { 75, 32, 62, 16, 2, 50, 54, 82, 40, 76, 86, 34, 10, 1, 74, 14 },
    { 43, 16, 38, 52, 3, 46, 12, 62, 22, 36, 44, 82, 4, 1, 38, 18 },
    { 28, 46, 28, 38, 14, 54, 56, 18, 64, 28, 56, 46, 22, 38, 88, 34 },
};
static const uint8_t HIJAZ_INT[7] = { 0, 1, 4, 5, 7, 8, 10 };
static const uint8_t MINOR_INT[7] = { 0, 2, 3, 5, 7, 8, 10 };
static const uint8_t PENTA_INT[5] = { 0, 3, 5, 7, 10 };

/* ---- the values ---- */
enum {
    V_GENE0, V_GROWTH = V_GENE0 + GENES, V_MODE, V_PADR, V_MUTATE, V_PLANT, V_UNDO, V_HEAR,
    V_ARP, V_ARPPAT, V_GATE, V_BPM, V_SCALE, V_OCT,
    V_RMIX, V_RSIZE, V_DECAY, V_LOOP, V_BOOST, V_RSEND, V_DSEND, NV
};
static int16_t V[NV + 1];
#define PRESET_V NV                                          /* the starter */

/* ---- the organism ---- */
static dna_t seed;
static uint32_t mut_seed = 0x51C0DE17u;
static uint16_t gen = 1;
static int32_t growth;                                       /* Q24 */
static dna_t mut[BRANCHES];                                  /* -1..1 */
static int32_t branch_mag[BRANCHES];
static struct { dna_t seed; uint32_t mut_seed; uint16_t gen; uint8_t starter; int16_t growth; } undo_stack[UNDO_DEPTH];
static int undo_count;
static int16_t shown[GENES];                                 /* the genes as last put in V */
static int16_t seen_act[4];                                  /* the action rows as last seen */
static volatile int8_t last_branch = -1;

static uint32_t xorshift32(uint32_t *s)
{
    uint32_t x = *s;
    if (!x) x = 0x9E3779B9u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    *s = x;
    return x;
}
static int32_t bipolar(uint32_t *s) { return (int32_t)xorshift32(s) >> 7; }   /* -1..1, Q24 */

static void rebuild_mutations(void)
{
    uint32_t s = mut_seed;
    int32_t ph1[GENES], ph2[GENES];
    int g, k;
    for (g = 0; g < GENES; g++) {
        ph1[g] = X1 / 2 + bipolar(&s) / 2;
        ph2[g] = X1 / 2 + bipolar(&s) / 2;
    }
    for (k = 0; k < BRANCHES; k++) {
        int32_t ang = k * (X1 / BRANCHES), sum = 0;
        for (g = 0; g < GENES; g++) {
            int32_t radial = mx(XF(0.52), xd_sin((uint32_t)(ang + ph1[g]) << 8)) + mx(XF(0.24), xd_sin((uint32_t)(2 * ang + ph2[g]) << 8));
            int32_t leap = bipolar(&s), r;
            r = mx(radial, XF(0.60)) + mx(leap, xabs(leap) > XF(0.45) ? XF(0.65) : XF(0.22));
            r = xclamp(r, -X1, X1);
            mut[k].g[g] = r;
            sum += xabs(r);
        }
        branch_mag[k] = xclamp(mx(sum / GENES, XF(1.45)), XF(0.25), X1);
    }
}

static void branch_dna(dna_t *out, int k)
{
    int g;
    int32_t gr = mx(growth, XF(0.78));
    if (k < 0 || k >= BRANCHES) { *out = seed; return; }
    for (g = 0; g < GENES; g++) out->g[g] = xclamp(seed.g[g] + mx(gr, mut[k].g[g]), 0, X1);
}

static int scale_note(int k)
{
    int base = 50 + V[V_OCT] * 12, pitch;
    switch (V[V_SCALE]) {
    case SCALE_HIJAZ: pitch = base + (k / 7) * 12 + HIJAZ_INT[k % 7]; break;
    case SCALE_MINOR: pitch = base + (k / 7) * 12 + MINOR_INT[k % 7]; break;
    case SCALE_PENTA: pitch = base + (k / 5) * 12 + PENTA_INT[k % 5]; break;
    default: pitch = 47 + k + V[V_OCT] * 12; break;
    }
    return xclamp(pitch, 33, 92);
}

/* ---- the voices ---- */
typedef struct {
    dna_t dna;
    int32_t comb[COMB_LEN];
    int32_t disp_z[DISP_STAGES + 1];                         /* the last input, each stage's last output */
    struct xd_svf svf;
    uint16_t comb_w, lfsr;
    uint32_t lfsr_ph, car_ph, mod_ph, lfo_ph;
    int32_t lfsr_out, lfo_held, amp_env, fm_env, p_env, comb_lp, disp_fb, dc_x, dc_y, note, energy;   /* Q24 */
    int32_t vel31;                                           /* Q31 */
    uint32_t age;
    int8_t branch_idx;
    uint8_t midi_note, env_stage, active, held, is_arp;
    /* the coefficients (kept: a voice started within a block plays on the last ones, as the example);
     * those of the DNA alone when epoch says they are stale, the rest every block */
    uint8_t epoch;
    uint32_t car_inc, mod_inc, lfsr_inc, lfo_inc;
    int32_t comb_delay;                                      /* Q16 */
    int32_t att_c, dec_c, rel_c, fm_dec, p_dec;              /* Q31 */
    int32_t sustain, fm_a, lfo_sh, lfo_depth, lfo_semi, sweep_f, ratio, lfsr_mult, svf_res, pd_k;   /* Q24 */
    int32_t fm_b, pd_hi, n1, n2, comb_fb, cg1, cg2, ap_a, dfb, dg1, dg2;   /* Q31 */
    int32_t pd_lo, fold;                                     /* Q28 (fold 0: none) */
    int32_t gl, gb, gh;                                      /* the SVF's morph, Q30 */
    uint8_t n_on, comb_on, disp_on;
} voice_t;

static voice_t voices[VOICES];
static struct xd_reverb reverb;
static volatile uint32_t samples;
static volatile uint8_t arp_on;
static uint32_t audio_rng, voice_clock; /* set by reset: here in the SRAM1 overlay (tools/mkld.py) */

static volatile struct {
    int32_t rev_mix, decay_mul, loop_env;                    /* Q24 */
    int32_t step_samples, gate_samples;
    uint8_t fx_boost, arp_pat, play_mode;
} P;

static int32_t q31(int32_t x24) { return x24 >= X1 ? 0x7fffffff : x24 <= -X1 ? -0x7fffffff : x24 * 128; }

static int32_t noise(void)                                   /* the example's audio_noise, Q24 */
{
    uint32_t x = audio_rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    audio_rng = x;
    return (int32_t)x >> 7;
}

static void trigger_voice(int branch_idx, int midi_note, int32_t vel, const dna_t *dna, int is_arp)
{
    int best = -1, i;
    voice_t *v;
    if (branch_idx >= 0)
        for (i = 0; i < VOICES; i++)
            if (voices[i].active && voices[i].branch_idx == branch_idx && voices[i].is_arp == is_arp) { best = i; break; }
    if (best < 0) {
        int32_t best_score = 0x7fffffff;
        for (i = 0; i < VOICES; i++) {
            voice_t *c = &voices[i];
            int32_t score;
            if (!c->active) score = -2 * X1;
            else if (c->env_stage == 3) score = -X1 + c->amp_env;
            else score = c->amp_env + (int32_t)(c->age & 0xFFFFu) * 17;
            if (score < best_score) { best_score = score; best = i; }
        }
    }
    v = &voices[best];
    v->dna = *dna;
    memset(v->comb, 0, sizeof v->comb);
    memset(v->disp_z, 0, sizeof v->disp_z);
    v->svf.s1 = v->svf.s2 = 0;
    v->comb_w = 0;
    v->comb_lp = v->disp_fb = v->dc_x = v->dc_y = 0;
    v->car_ph = v->mod_ph = v->lfo_ph = 0;
    v->lfo_held = noise();
    v->lfsr = (uint16_t)(0x15Au ^ (uint16_t)(midi_note * 7u));
    if (!v->lfsr) v->lfsr = 0x15Au;
    v->lfsr_ph = 0;
    v->lfsr_out = X1;
    v->note = midi_note * X1;
    v->midi_note = (uint8_t)midi_note;
    v->vel31 = q31(xclamp(vel, XF(0.25), X1));
    v->branch_idx = (int8_t)branch_idx;
    v->amp_env = 0;
    v->fm_env = v->p_env = X1;
    v->env_stage = 1;
    v->active = v->held = 1;
    v->is_arp = (uint8_t)is_arp;
    v->energy = XF(0.85);
    v->age = ++voice_clock;
    v->epoch = 0;                                            /* its DNA's coefficients: at the next block */
    if (branch_idx >= 0) last_branch = (int8_t)branch_idx;
}

static void let_go(voice_t *v) { v->held = 0; if (v->env_stage) v->env_stage = 3; }
static void release_branch(int k)
{
    int i;
    for (i = 0; i < VOICES; i++) if (voices[i].active && !voices[i].is_arp && voices[i].branch_idx == k) let_go(&voices[i]);
}
static void release_midi_note(int note)
{
    int i;
    for (i = 0; i < VOICES; i++) if (voices[i].active && voices[i].branch_idx == -2 && voices[i].midi_note == note) let_go(&voices[i]);
}
static void arp_release_voices(void)
{
    int i;
    for (i = 0; i < VOICES; i++) if (voices[i].active && voices[i].is_arp) let_go(&voices[i]);
}

static struct { int32_t step_left, gate_left; uint8_t step; uint32_t rng; } arp = { 0, 0, 0, 0x7A3B91C5u };

static void arp_trigger_step(void)
{
    static const uint8_t ZIG_SEQ[16] = { 0, 8, 2, 10, 4, 12, 6, 14, 1, 9, 3, 11, 5, 13, 7, 15 };
    static const uint8_t BLOOM_SEQ[16] = { 7, 8, 6, 9, 5, 10, 4, 11, 3, 12, 2, 13, 1, 14, 0, 15 };
    static const uint8_t PULSE_SEQ[16] = { 0, 0, 7, 0, 4, 0, 11, 3, 0, 0, 8, 2, 5, 12, 7, 14 };
    int s = arp.step, k;
    dna_t d;
    arp.step = (uint8_t)((s + 1) & 15);
    switch (P.arp_pat) {
    case ARP_UP: k = s; break;
    case ARP_DOWN: k = 15 - s; break;
    case ARP_ZIGZAG: k = ZIG_SEQ[s]; break;
    case ARP_RAND: k = (int)(xorshift32(&arp.rng) & 15u); break;
    case ARP_BLOOM: k = BLOOM_SEQ[s]; break;
    default: k = PULSE_SEQ[s]; break;
    }
    if (P.play_mode) d = seed;
    else branch_dna(&d, k);
    trigger_voice(k, scale_note(k), (s & 3) == 0 ? XF(0.96) : XF(0.78), &d, 1);
    arp.gate_left = P.gate_samples < 64 ? 64 : P.gate_samples;
}

/* tan(x) as the example's series (two terms), x Q28 */
static int32_t tan28(int32_t x)
{
    int32_t x2 = m28(x, x);
    return m28(x, C28(1.0) + m28(x2, C28(0.33333333) + m28(x2, C28(0.13333333))));
}

/* a phase step times r (Q24, below 16), within lo .. hi */
static uint32_t scale_inc(uint32_t inc, int32_t r, uint32_t lo, uint32_t hi)
{
    uint32_t u = dsp_umulh(inc, (uint32_t)r << 4);           /* inc r / 16 */
    u = u > hi >> 4 ? hi : u << 4;
    return u < lo ? lo : u;
}

static volatile uint8_t epoch = 1;                           /* the global settings' version */

/* what the voice's DNA (and the global settings) alone give, as the example's per-block setup */
static void voice_static(voice_t *v)
{
    const dna_t *d = &v->dna;
    int32_t lfo_g = d->g[G_LFO_MOD], ps, rg, att, dec, rel, dg = d->g[G_ENV_DEC], ag = d->g[G_ENV_ATT], w, t, cfb, damt, k, cm, sm;
    v->epoch = epoch;
    v->lfo_inc = 64 * xd_hz_inc((int32_t)xd_exp2u((mx(lfo_g, XF(6.4)) >> 8) - 75498, 16));   /* 0.45 x 2^(6.4 g), a block */
    v->lfo_sh = xclamp(mx(lfo_g - XF(0.58), XF(2.6)), 0, X1);
    v->lfo_depth = lfo_g > XF(0.06) ? mx(lfo_g, lfo_g) : 0;
    v->lfo_semi = XF(2.4) + mx(XF(4.0), v->lfo_sh);
    ps = (d->g[G_PITCH_ENV] - X1 / 2) * 2;
    if (xabs(ps) < XF(0.07)) ps = 0;
    v->sweep_f = ps < 0 ? mx(-ps, XF(36.0 / 64)) * 64 : -mx(ps, XF(24.0 / 64)) * 64;   /* semitones at p_env 1 */
    rg = d->g[G_OSC_RATIO];
    v->ratio = rg < XF(0.12) ? XF(0.14) + rg * 2 : (int32_t)xd_exp2u((mx(rg, XF(4.70)) >> 8) - 131072, 24);   /* 0.25 x 2^(4.7 g) */
    v->lfsr_mult = XF(3.5) + mx(XF(10.0), d->g[G_NOISE]);
    /* the envelopes (ms Q8) */
    att = 256 + (mx(XF(520.0 / 256), mx(ag, ag)) >> 8);
    dec = mx((45 << 8) + (mx(XF(2200.0 / 256), mx(dg, dg)) >> 8), P.decay_mul);
    if (P.loop_env > XF(0.15)) {
        int32_t speed = xd_div(X1, X1 + 5 * P.loop_env, 24);
        att = xclamp(mx(att, speed), 256, 180 << 8);
        dec = xclamp(mx(dec, speed), 28 << 8, 600 << 8);
        v->sustain = 0;
    } else v->sustain = XF(0.52);
    rel = xclamp(mx(dec, XF(0.72)), 35 << 8, 1800 << 8);
    v->att_c = xd_glide(att);
    v->dec_c = xd_glide(dec);
    v->rel_c = xd_glide(rel);
    v->fm_dec = 0x7fffffff - xd_glide((22 << 8) + (mx(XF(580.0 / 256), mx(dg, dg)) >> 8));
    v->p_dec = 0x7fffffff - xd_glide((26 << 8) + (mx(XF(140.0 / 256), dg) >> 8));
    v->fm_a = mx(mx(d->g[G_FM_DEPTH], XF(2.1)), XF(0.16));  /* the index x 0.16 */
    v->fm_b = q31(mx(mx(d->g[G_FM_ENV], XF(3.2)), XF(0.16)));
    w = d->g[G_OSC_WAVE];
    k = w <= X1 / 2 ? X1 / 2 - mx(w, XF(0.84)) : XF(0.08);
    v->pd_k = k;
    v->pd_lo = xd_div(X1 / 2, k, 28);
    v->pd_hi = xd_div(X1 / 2, X1 - k, 31);
    v->fold = w <= X1 / 2 ? 0 : (X1 + mx(w - X1 / 2, XF(4.6))) * 16;
    t = mx(d->g[G_NOISE], XF(0.58));
    v->n_on = t > XF(0.01);
    v->n1 = q31(X1 - mx(t, XF(0.45)));
    v->n2 = q31(t);
    cfb = d->g[G_COMB_FB];
    v->comb_fb = q31(cfb < X1 / 2 ? -(XF(0.32) + mx(X1 / 2 - cfb, XF(1.08))) : XF(0.32) + mx(cfb - X1 / 2, XF(1.08)));
    cm = mx(d->g[G_COMB_MIX], XF(0.78));
    v->comb_on = cm > XF(0.015);
    v->cg1 = q31(X1 - cm / 2);
    v->cg2 = q31(mx(cm, XF(0.72)));
    t = m31((int32_t)xd_exp2u((XF(7.409391) + mx(d->g[G_DISP_FREQ], XF(4.8))) >> 8, 16), C31(0.402123859659));   /* pi 170 x 2^(4.8 g) / 32000, Q28 */
    t = tan28(t);
    v->ap_a = xclamp(xd_div(C28(1.0) - t, C28(1.0) + t, 31), -C31(0.88), C31(0.90));
    damt = xclamp(d->g[G_DISP_AMT] + (P.fx_boost ? XF(0.30) : 0), 0, X1);
    v->disp_on = damt > XF(0.02);
    v->dfb = q31(damt > XF(0.30) ? mx(damt - XF(0.30), XF(0.56)) : 0);
    v->dg1 = q31(X1 - damt);
    v->dg2 = q31(damt);
    v->svf_res = xclamp(mx(d->g[G_SVF_RES], XF(0.88)), 0, XF(0.88));
    sm = d->g[G_SVF_MODE];
    if (sm <= X1 / 2) { t = sm * 2; v->gl = (X1 - t) * 64; v->gb = mx(t, XF(1.25)) * 64; v->gh = 0; }
    else { t = (sm - X1 / 2) * 2; v->gl = 0; v->gb = (XF(1.25) - mx(XF(0.95), t)) * 64; v->gh = mx(XF(0.85), t) * 64; }
}

/* the block's: the LFO, the pitch, the steps, the comb's length, the SVF */
static void voice_block(voice_t *v)
{
    int32_t lfo_val, nn, cut;
    uint32_t ph;
    if (v->epoch != epoch) voice_static(v);
    ph = v->lfo_ph + v->lfo_inc;
    if (ph < v->lfo_ph) v->lfo_held = noise();
    v->lfo_ph = ph;
    lfo_val = mx(mx(xd_sin(ph), X1 - v->lfo_sh) + mx(v->lfo_held, v->lfo_sh), v->lfo_depth);
    nn = xclamp(v->note + mx(v->p_env, v->sweep_f) + mx(lfo_val, v->lfo_semi), 18 * X1, 114 * X1);   /* 23 .. 5900 Hz */
    v->car_inc = xd_hz_inc(xd_note_hz(nn));
    v->mod_inc = scale_inc(v->car_inc, v->ratio, PH(4.0 / 32000), PH(11500.0 / 32000));
    v->lfsr_inc = scale_inc(v->car_inc, v->lfsr_mult, PH(0.01), PH(0.49));
    /* the comb: 32000 / hz = 72.73 x 2^((69 - n) / 12) samples, within 6 .. 246 by octaves */
    {
        int32_t c_per = (int32_t)xd_exp2u(405303 - ((nn - 69 * X1) / 12 >> 8), 16);
        while (c_per > 246 << 16) c_per /= 2;
        while (c_per < 6 << 16) c_per *= 2;
        v->comb_delay = c_per;
    }
    cut = xclamp(v->dna.g[G_SVF_CUT] + mx(XF(0.28), v->fm_env) + mx(XF(0.26), lfo_val), XF(0.04), XF(0.99));
    xd_svf_set(&v->svf, (int32_t)xd_exp2u((XF(6.491853) + mx(cut, XF(6.95))) >> 8, 16), v->svf_res);
}

static int32_t wet_now, wet_prev, half_in;
static int alt;
static volatile int32_t master_env;

static void sp_fx(struct xeng_fx *o)                /* the reverb / delay, on the DSP */
{
    o->rev_size = xh_rev_size(reverb.decay);
    o->rev_damp = 32;
}

static void render(int16_t *out, int n)
{
    int i, vi, loop = P.loop_env > XF(0.15);
    int32_t block_peak = 0;
    if (!xh_int_fx) xh_fx_send(P.rev_mix, 0);
    for (vi = 0; vi < VOICES; vi++)
        if (voices[vi].active) voice_block(&voices[vi]);
    for (i = 0; i < n; i++) {
        int32_t mix = 0, dry, y, ay;
        samples++;
        if (arp_on) {
            if (arp.gate_left > 0 && --arp.gate_left == 0) arp_release_voices();
            if (--arp.step_left <= 0) {
                arp.step_left += P.step_samples;
                if (arp.step_left < 64) arp.step_left = 64;
                arp_trigger_step();
            }
        }
        for (vi = 0; vi < VOICES; vi++) {
            voice_t *v = &voices[vi];
            int32_t mod, sig, pd, p24, f_out, yv, av;
            uint32_t ph;
            if (!v->active) continue;
            switch (v->env_stage) {
            case 1:
                v->amp_env += m31(XF(1.18) - v->amp_env, v->att_c);
                if (v->amp_env >= X1) { v->amp_env = X1; v->env_stage = 2; }
                break;
            case 2:
                v->amp_env += m31(v->sustain - v->amp_env, v->dec_c);
                if (loop && v->held && v->amp_env < XF(0.07)) { v->env_stage = 1; v->fm_env = XF(0.92); v->p_env = XF(0.85); }
                break;
            case 3:
                v->amp_env -= m31(v->amp_env, v->rel_c);
                if (v->amp_env < XF(0.0004)) { v->amp_env = 0; v->env_stage = 0; v->active = 0; v->energy = 0; continue; }
                break;
            default:
                v->active = 0;
                continue;
            }
            v->fm_env = m31(v->fm_env, v->fm_dec);
            v->p_env = m31(v->p_env, v->p_dec);
            v->mod_ph += v->mod_inc;
            mod = xd_sin(v->mod_ph);
            v->car_ph += v->car_inc;
            ph = v->car_ph + ((uint32_t)m31(mod, (v->fm_a + m31(v->fm_env, v->fm_b)) * 128) << 8);
            /* phase distortion, then (past half) the wavefolder */
            p24 = (int32_t)(ph >> 8);
            pd = p24 < v->pd_k ? m31(p24, v->pd_lo) * 8 : X1 / 2 + m31(p24 - v->pd_k, v->pd_hi);
            if (pd >= X1) pd = X1 - 1678;
            sig = xd_sin((uint32_t)pd << 8);
            if (v->fold) sig = xd_sin((uint32_t)m31(sig, v->fold) << 9);
            if (v->n_on) {                                   /* the clocked 9-bit LFSR, white grit */
                uint32_t lp = v->lfsr_ph + v->lfsr_inc;
                if (lp < v->lfsr_ph) {
                    uint16_t lsb = v->lfsr & 1u;
                    v->lfsr >>= 1;
                    if (lsb) v->lfsr ^= 0x110u;
                    v->lfsr_out = (v->lfsr & 1u) ? X1 : -X1;
                }
                v->lfsr_ph = lp;
                sig = m31_2(sig, v->n1, m31(v->lfsr_out, C31(0.65)) + m31(noise(), C31(0.35)), v->n2);
            }
            if (v->comb_on) {                                /* the saturating comb */
                uint16_t cw = v->comb_w;
                int di = v->comb_delay >> 16;
                int32_t c0, c1, cr;
                c0 = v->comb[(cw - (uint16_t)di) & COMB_MASK];
                c1 = v->comb[(cw - (uint16_t)(di + 1)) & COMB_MASK];
                cr = c0 + m31(c1 - c0, (v->comb_delay & 0xffff) << 15);
                v->comb_lp += m31(cr - v->comb_lp, C31(0.55));
                v->comb[cw] = xd_softclip(sig + m31(v->comb_lp, v->comb_fb));
                v->comb_w = (uint16_t)((cw + 1u) & COMB_MASK);
                sig = m31_2(sig, v->cg1, cr, v->cg2);
            }
            if (v->disp_on) {                                /* 16 allpasses, one multiply each */
                int32_t x = sig + m31(v->disp_fb, v->dfb), a = v->ap_a, *z = v->disp_z + 1, prev = v->disp_z[0];
                int s;
                v->disp_z[0] = x;
#define AP_STAGE(j) { int32_t y_ap = m31(x - z[j], a) + prev; prev = z[j]; z[j] = y_ap; x = y_ap; }
                for (s = 0; s < DISP_STAGES; s += 4, z += 4) { AP_STAGE(0) AP_STAGE(1) AP_STAGE(2) AP_STAGE(3) }
#undef AP_STAGE
                v->disp_fb = xd_softclip(x);
                sig = m31_2(sig, v->dg1, x, v->dg2);
            }
            xd_svf_next(&v->svf, m31(sig, C31(0.75)));
            f_out = (m31_3(v->svf.low, v->gl, v->svf.band, v->gb, v->svf.high, v->gh)) * 2;
            yv = f_out - v->dc_x + m31(v->dc_y, C31(0.995));
            v->dc_x = f_out;
            v->dc_y = yv;
            yv = m31(m31(xd_softclip(mx(yv, XF(1.25))), v->vel31), v->amp_env) * 128;
            av = xabs(yv);
            if (av > v->energy) v->energy += m31(av - v->energy, C31(0.22));
            else v->energy = m31(v->energy, C31(0.9985));
            mix += yv;
        }
        dry = mx(mix, XF(0.62));
        if (!xh_int_fx) y = dry;                                /* the reverb / echo: the DSP's (xh_fx_send) */
        else if ((alt ^= 1)) {
            half_in = dry;
            y = dry + mx((wet_prev + wet_now) / 2, P.rev_mix);
        } else {
            wet_prev = wet_now;
            wet_now = xd_reverb_next(&reverb, (half_in + dry) / 2);
            y = dry + mx(wet_prev, P.rev_mix);
        }
        y = xd_softclip(mx(y, XF(1.05)));
        ay = xabs(y);
        if (ay > block_peak) block_peak = ay;
        out[i] = (int16_t)m31(y, 28800 << 7);
    }
    if (block_peak > master_env) master_env += m31(block_peak - master_env, C31(0.30));
    else master_env = m31(master_env, C31(0.93));
}

/* ---- the panel's side ---- */
static void show_genes(void)
{
    int g;
    for (g = 0; g < GENES; g++) V[V_GENE0 + g] = shown[g] = (int16_t)((seed.g[g] * 100 + X1 / 2) >> 24);
    V[V_GROWTH] = (int16_t)((growth * 100 + X1 / 2) >> 24);
}

static void push_undo(void)
{
    int i = undo_count < UNDO_DEPTH ? undo_count++ : UNDO_DEPTH - 1;
    if (i == UNDO_DEPTH - 1 && undo_count == UNDO_DEPTH) memmove(undo_stack, undo_stack + 1, sizeof undo_stack[0] * (UNDO_DEPTH - 1));
    undo_stack[i].seed = seed;
    undo_stack[i].mut_seed = mut_seed;
    undo_stack[i].gen = gen;
    undo_stack[i].starter = (uint8_t)V[PRESET_V];
    undo_stack[i].growth = V[V_GROWTH];
}

static void load_starter(int idx)
{
    int g;
    idx = xclamp(idx, 0, STARTERS - 1);
    V[PRESET_V] = (int16_t)idx;
    for (g = 0; g < GENES; g++) seed.g[g] = xpct(STARTER_DNA[idx][g]);
    gen = 1;
    growth = XF(0.42);
    mut_seed = 0x51C0DE17u ^ ((uint32_t)(idx + 1) * 0x9E3779B9u) ^ samples;
    rebuild_mutations();
    show_genes();
}

static void hear_seed(int32_t vel) { trigger_voice(-1, scale_note(0), vel, &seed, 0); }

static void sp_sync(void)
{
    int32_t d = xpct(V[V_DECAY]), step16;
    P.rev_mix = xclamp(mx(xpct(V[V_RMIX]), XF(0.72)) + (V[V_BOOST] ? XF(0.18) : 0), 0, XF(0.88));
    P.decay_mul = XF(0.30) + mx(XF(2.20), mx(d, d));
    P.loop_env = xpct(V[V_LOOP]);
    P.fx_boost = (uint8_t)V[V_BOOST];
    P.arp_pat = (uint8_t)V[V_ARPPAT];
    P.play_mode = (uint8_t)V[V_MODE];
    step16 = (int32_t)dsp_udiv64(480000u >> 16, 480000u << 16, (uint32_t)V[V_BPM]);   /* 32000 x 15 / bpm, Q16 */
    P.step_samples = step16 >> 16;
    P.gate_samples = mx(step16, XF(0.18) + mx(XF(0.77), xpct(V[V_GATE]))) >> 16;
    reverb.decay = xclamp(XF(0.28) + mx(XF(0.62), xpct(V[V_RSIZE])) + (V[V_BOOST] ? XF(0.10) : 0), XF(0.20), XF(0.94));
    reverb.damp = XF(0.32);
    if (++epoch == 0) epoch = 1;                              /* the voices' coefficients again */
}

static void sp_apply(void)
{
    int g;
    for (g = 0; g < GENES; g++)                               /* a gene edited: the seed's */
        if (V[V_GENE0 + g] != shown[g]) { seed.g[g] = xpct(V[V_GENE0 + g]); shown[g] = V[V_GENE0 + g]; }
    growth = xpct(V[V_GROWTH]);
    if (V[V_MUTATE] != seen_act[0]) {                         /* new branch directions, the seed kept */
        mut_seed ^= samples ^ 0xA341316Cu;
        xorshift32(&mut_seed);
        rebuild_mutations();
    }
    if (V[V_PLANT] != seen_act[1] && last_branch >= 0) {      /* the last branch heard: the new seed */
        int k = last_branch;
        dna_t next;
        branch_dna(&next, k);
        push_undo();
        seed = next;
        if (gen < 999) gen++;
        growth = XF(0.35);
        mut_seed ^= samples ^ ((uint32_t)(k + 1) * 0x45D9F3Bu);
        xorshift32(&mut_seed);
        rebuild_mutations();
        show_genes();
        hear_seed(XF(0.96));
    }
    if (V[V_UNDO] != seen_act[2] && undo_count > 0) {
        int i = --undo_count;
        seed = undo_stack[i].seed;
        mut_seed = undo_stack[i].mut_seed;
        gen = undo_stack[i].gen;
        V[PRESET_V] = undo_stack[i].starter;
        V[V_GROWTH] = undo_stack[i].growth;
        growth = xpct(V[V_GROWTH]);
        rebuild_mutations();
        show_genes();
        hear_seed(XF(0.88));
    }
    if (V[V_HEAR] != seen_act[3]) hear_seed(XF(0.95));
    seen_act[0] = V[V_MUTATE]; seen_act[1] = V[V_PLANT]; seen_act[2] = V[V_UNDO]; seen_act[3] = V[V_HEAR];
    if (V[V_ARP] && !arp_on) { arp.step = 0; arp.step_left = 0; arp.gate_left = 0; }
    if (!V[V_ARP] && arp_on) arp_release_voices();
    arp_on = (uint8_t)V[V_ARP];
    sp_sync();
    xh_send(1, V[V_RSEND] * 32767 / 100, V[V_DSEND] * 32767 / 100);
}

static void sp_preset(int n)
{
    push_undo();
    load_starter(n);
    sp_apply();
}

static void sp_key(int note, int vel)
{
    if (vel) trigger_voice(-2, note, xd_div(vel, 127, 24), &seed, 0);
    else release_midi_note(note);
}

static void sp_stop(void)
{
    int i;
    V[V_ARP] = 0;
    arp_on = 0;
    for (i = 0; i < VOICES; i++) if (voices[i].active) { voices[i].held = 0; voices[i].env_stage = 3; }
}

static void sp_control(int c, int v)
{
    if (c == XC_PLAY) {
        V[V_ARP] = !V[V_ARP];
        if (V[V_ARP]) { arp.step = 0; arp.step_left = 0; arp.gate_left = 0; }
        else arp_release_voices();
        arp_on = (uint8_t)V[V_ARP];
    }
    if (c == XC_PAD) {
        int k = (v & 0xff) + (V[V_PADR] ? 8 : 0);
        if (v & 0x100) {
            dna_t d;
            if (P.play_mode) d = seed;
            else branch_dna(&d, k);
            trigger_voice(k, scale_note(k), XF(0.94), &d, 0);
        } else release_branch(k);
    }
}

static int sp_pad_leds(void)                                  /* lit: the pad's branch sounds */
{
    int m = 0, i, base = V[V_PADR] ? 8 : 0;
    for (i = 0; i < VOICES; i++) {
        int b = voices[i].branch_idx;
        if (voices[i].active && b >= base && b < base + 8) m |= 1 << (b - base);
    }
    return m;
}

static int sp_save(uint8_t *b, int max)                       /* the bred seed, exactly */
{
    int n = (int)(sizeof seed + sizeof mut_seed + sizeof gen);
    if (n > max) return 0;
    memcpy(b, &seed, sizeof seed);
    memcpy(b + sizeof seed, &mut_seed, sizeof mut_seed);
    memcpy(b + sizeof seed + sizeof mut_seed, &gen, sizeof gen);
    return n;
}

static void sp_load(const uint8_t *b, int n)
{
    int g;
    if (n < (int)(sizeof seed + sizeof mut_seed + sizeof gen)) return;
    memcpy(&seed, b, sizeof seed);
    memcpy(&mut_seed, b + sizeof seed, sizeof mut_seed);
    memcpy(&gen, b + sizeof seed + sizeof mut_seed, sizeof gen);
    for (g = 0; g < GENES; g++) seed.g[g] = xclamp(seed.g[g], 0, X1);
    rebuild_mutations();
    for (g = 0; g < GENES; g++) shown[g] = V[V_GENE0 + g];     /* the rows saved with them: the seed's */
    seen_act[0] = V[V_MUTATE]; seen_act[1] = V[V_PLANT]; seen_act[2] = V[V_UNDO]; seen_act[3] = V[V_HEAR];
    growth = xpct(V[V_GROWTH]);
}

static void sp_reset(void)
{
    memset(voices, 0, sizeof voices);
    memset(&reverb, 0, sizeof reverb);
    memset(&arp, 0, sizeof arp);
    arp.rng = 0x7A3B91C5u;
    audio_rng = 0x2468ACE1u;
    voice_clock = 0;
    samples = 0;
    wet_now = wet_prev = half_in = 0;
    alt = 0;
    master_env = 0;
    undo_count = 0;
    last_branch = -1;
    memset(V, 0, sizeof V);
    memset(seen_act, 0, sizeof seen_act);
    V[V_MODE] = 0; V[V_SCALE] = SCALE_HIJAZ; V[V_ARPPAT] = ARP_UP; V[V_BOOST] = 0; V[V_OCT] = 0; V[V_BPM] = 128;
    V[V_RMIX] = 34; V[V_RSIZE] = 58; V[V_DECAY] = 50; V[V_LOOP] = 0; V[V_GATE] = 55;
    load_starter(0);
    sp_apply();
}

static const struct xsdk SDK = { sp_reset, sp_preset, sp_apply, sp_key, sp_stop, render, sp_control, 0, 0, 1 };   /* dry: no analog filter */
static void sp_init(uint32_t rate) { (void)rate; xh_start(&SDK); }
static int sp_busy(void) { return arp_on; }

/* ---- pages ---- */
static const char *const MODE_NAME[2] = { "grow", "play" };
static const char *const PADR[2] = { "1-8", "9-16" };
static const char *const OCTS[3] = { "-1", "0", "+1" };

static const struct xeng_item GROW_ITEMS[] = {
    { "spore", PRESET_V, 0, STARTERS - 1, STARTER_NAME }, { "growth", V_GROWTH, 0, 100, 0 }, { "pads", V_MODE, 0, 1, MODE_NAME },
    { "branches", V_PADR, 0, 1, PADR }, { "mutate", V_MUTATE, 0, 0, XENG_ACTION }, { "plant", V_PLANT, 0, 0, XENG_ACTION },
    { "undo", V_UNDO, 0, 0, XENG_ACTION }, { "seed", V_HEAR, 0, 0, XENG_ACTION },
};
static const struct xeng_item OSC_ITEMS[] = {
    { "fm ratio", V_GENE0 + G_OSC_RATIO, 0, 100, 0 }, { "fm depth", V_GENE0 + G_FM_DEPTH, 0, 100, 0 },
    { "fm env", V_GENE0 + G_FM_ENV, 0, 100, 0 }, { "wave/fold", V_GENE0 + G_OSC_WAVE, 0, 100, 0 },
    { "noise", V_GENE0 + G_NOISE, 0, 100, 0 }, { "pitch env", V_GENE0 + G_PITCH_ENV, 0, 100, 0 },
    { "comb mix", V_GENE0 + G_COMB_MIX, 0, 100, 0 }, { "comb fb", V_GENE0 + G_COMB_FB, 0, 100, 0 },
};
static const struct xeng_item FILT_ITEMS[] = {
    { "disperse", V_GENE0 + G_DISP_AMT, 0, 100, 0 }, { "disp freq", V_GENE0 + G_DISP_FREQ, 0, 100, 0 },
    { "cutoff", V_GENE0 + G_SVF_CUT, 0, 100, 0 }, { "resonance", V_GENE0 + G_SVF_RES, 0, 100, 0 },
    { "lp>bp>hp", V_GENE0 + G_SVF_MODE, 0, 100, 0 }, { "attack", V_GENE0 + G_ENV_ATT, 0, 100, 0 },
    { "decay", V_GENE0 + G_ENV_DEC, 0, 100, 0 }, { "lfo", V_GENE0 + G_LFO_MOD, 0, 100, 0 },
};
static const struct xeng_item ARP_ITEMS[] = {
    { "arp", V_ARP, 0, 1, X_ONOFF }, { "pattern", V_ARPPAT, 0, ARP_PATS - 1, ARP_NAME }, { "gate", V_GATE, 0, 100, 0 },
    { "tempo", V_BPM, 70, 165, 0 }, { "scale", V_SCALE, 0, SCALES - 1, SCALE_NAME }, { "octave", V_OCT, -1, 1, OCTS },
};
static const struct xeng_item SPACE_ITEMS[] = {
    { "reverb", V_RMIX, 0, 100, 0 }, { "rev size", V_RSIZE, 0, 100, 0 }, { "decay", V_DECAY, 0, 100, 0 },
    { "loop env", V_LOOP, 0, 100, 0 }, { "fx boost", V_BOOST, 0, 1, X_ONOFF }, { "rev send", V_RSEND, 0, 100, 0 },
    { "dly send", V_DSEND, 0, 100, 0 },
};
static const struct xeng_item REV_KNOBS[] = {
    { "rev send", V_RSEND, 0, 100, 0 }, { "dly send", V_DSEND, 0, 100, 0 }, { "growth", V_GROWTH, 0, 100, 0 },
    { "fm depth", V_GENE0 + G_FM_DEPTH, 0, 100, 0 }, { "pitch env", V_GENE0 + G_PITCH_ENV, 0, 100, 0 },
    { "disperse", V_GENE0 + G_DISP_AMT, 0, 100, 0 }, { "lfo", V_GENE0 + G_LFO_MOD, 0, 100, 0 }, { "reverb", V_RMIX, 0, 100, 0 },
};
static const struct xeng_item FADERS[] = {
    { "fm ratio", V_GENE0 + G_OSC_RATIO, 0, 100, 0 }, { "wave/fold", V_GENE0 + G_OSC_WAVE, 0, 100, 0 },
    { "comb mix", V_GENE0 + G_COMB_MIX, 0, 100, 0 }, { "cutoff", V_GENE0 + G_SVF_CUT, 0, 100, 0 },
    { "resonance", V_GENE0 + G_SVF_RES, 0, 100, 0 }, { "decay", V_GENE0 + G_ENV_DEC, 0, 100, 0 },
};

#if XUI
#include <stdio.h>
#include "kernel.h"
static void sp_status(char *b, int n)
{
    snprintf(b, (size_t)n, "%s gen %d %s", STARTER_NAME[xclamp(V[PRESET_V], 0, STARTERS - 1)], gen, V[V_MODE] ? "play" : "grow");
}

#define SP_UI sp_status, 0
#else
#define SP_UI 0, 0
#endif

static const struct xeng_page PAGES[] = {
    XPAGE("GROW", GROW_ITEMS), XPAGE("OSC", OSC_ITEMS), XPAGE("FILTER", FILT_ITEMS), XPAGE("ARP", ARP_ITEMS),
    { 0, 0, 0, 0, 0 }, XPAGE("SPACE", SPACE_ITEMS),
};

const struct xeng xeng_spore = {
    "SPORE", PAGES, XNPAGES(PAGES), STARTER_NAME, STARTERS, V, NV + 1,
    sp_init, xh_preset, xh_apply, xh_post, xh_render, sp_busy, sp_fx, SP_UI, sp_save, sp_load, 1,
    REV_KNOBS, 8, FADERS, 6, XENG_NO_FILTER, V_BPM + 1, 0, 0, sp_pad_leds,
};

#ifndef __mcoldfire__
void spore_test_set(int arp_pattern)                          /* host tests: the arp on, GROW */
{
    V[V_ARP] = 1;
    V[V_ARPPAT] = (int16_t)arp_pattern;
    sp_apply();
}
#endif
