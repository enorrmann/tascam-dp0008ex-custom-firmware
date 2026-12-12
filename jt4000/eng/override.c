/*
 * OVERRIDE: the JT-4000 SDK's examples/override (six psy / goa source
 * grooves into a 4096-sample live buffer; 16 glitch pads: Buffer Override,
 * stutter, tape stop, reverse, Geometer, the Hilbert spiral, the laser
 * disperser; IWISH, pitched micro-loops frozen out of the groove; the
 * 16-step auto-glitch sequencer) in fixed point, 32 kHz, through
 * eng/xhost.c.  The sound follows the example's render.
 *
 * The panel: HOME's jog = the source.  PLAY: the groove.  Pads: the glitch
 * pads (1-8 or 9-16), or IWISH notes; MIDI notes: IWISH.
 */
#include <string.h>
#include "xport.h"

#define FSU_LEN 4096
#define FSU_MASK (FSU_LEN - 1)
#define HILB_LEN 2048
#define HILB_MASK (HILB_LEN - 1)
#define DISP_STAGES 24
enum { SRC_ACID, SRC_FMGRID, SRC_BREAK, SRC_ALIEN, SRC_DRONE, SRC_NOISE, SOURCES };
enum { MODE_GLITCH, MODE_IWISH };
enum { GSLOT_DRY, GSLOT_BO2, GSLOT_BO4, GSLOT_BO8, GSLOT_BO16, GSLOT_STUT, GSLOT_TAPE, GSLOT_REV, GSLOT_GEOM,
       GSLOT_SPIRAL_UP, GSLOT_SPIRAL_DN, GSLOT_DISP, GSLOTS };

static const char *const SRC_NAME[SOURCES] = { "acid", "fmgrid", "break", "alien", "drone", "noise" };
static const char *const SLOT_NAME[GSLOTS] = { "dry", "over/2", "over/4", "over/8", "over/16", "stutter", "tape",
                                               "reverse", "geometer", "spiral+", "spiral-", "disperse" };
static const uint8_t GSLOT_TO_PAD[GSLOTS] = { 0, 0, 1, 2, 3, 4, 7, 8, 10, 12, 13, 14 };
static const uint8_t ACID_NOTE[16] = { 40, 40, 52, 41, 40, 44, 47, 40, 40, 52, 48, 47, 44, 41, 40, 47 };
static const uint8_t ACID_ACC[16] = { 1, 0, 1, 0, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0, 0, 1 };
static const uint8_t FM_NOTE[16] = { 38, 38, 41, 38, 45, 38, 44, 41, 38, 50, 38, 44, 41, 38, 45, 39 };
static const uint8_t ALIEN_NOTE[16] = { 55, 67, 48, 72, 60, 51, 75, 58, 63, 46, 70, 53, 66, 79, 50, 62 };
static const uint8_t SEQ_DEFAULT[16] = {
    GSLOT_DRY, GSLOT_DRY, GSLOT_BO4, GSLOT_DRY, GSLOT_DRY, GSLOT_GEOM, GSLOT_DRY, GSLOT_STUT,
    GSLOT_DRY, GSLOT_REV, GSLOT_DRY, GSLOT_BO8, GSLOT_DRY, GSLOT_SPIRAL_UP, GSLOT_DISP, GSLOT_TAPE,
};
static const int32_t HILB_A[4] = { C31(0.6923878), C31(0.9360654), C31(0.9882295), C31(0.9987488) };
static const int32_t HILB_B[4] = { C31(0.4021921), C31(0.8561711), C31(0.9722910), C31(0.9952885) };

/* ---- the values ---- */
enum {
    V_TONE, V_DRIVE_SRC, V_MODE, V_PADR, V_OCT,
    V_BOLFO, V_BOSIZE, V_BODIV, V_BOSMOOTH, V_SCRUB,
    V_SPIRAL, V_SHIFT, V_SPFB, V_GGRIT,
    V_ARP, V_DENSE, V_SWING, V_BPM, V_SEQ0,
    V_WET = V_SEQ0 + 16, V_GRIT, V_DRIVE, V_RSEND, V_DSEND, NV
};
static int16_t V[NV + 1];
#define PRESET_V NV                                          /* the source */

/* ---- the state ---- */
static int16_t fsu_buf[FSU_LEN], hilb_buf[HILB_LEN];
static uint32_t rng_state, samples; /* set by reset: here in the SRAM1 overlay (tools/mkld.py) */
static volatile uint8_t playing;
static volatile int8_t manual_pad = -1, manual_iwish_note = -1, midi_iwish_note = -1;
static uint8_t cur_step;

static struct {
    int32_t step_left;
    uint8_t step;
    struct xd_osc osc1, osc2, osc3;
    uint32_t kick_ph, snare_ph, rim_ph, fm_car_ph, fm_mod_ph, alien_ph, drone_lfo_ph, lfsr_ph, lfsr_inc;
    /* the envelopes Q30 (their falls rounded: where they cross a threshold
     * decides when the noise is drawn, and the noise must stay in step) */
    int32_t kick_env, kick_pitch, snare_env, hat_env, rim_env, acid_env, fm_env, fm_sub_env, alien_env, noise_env;
    int32_t acid_note, acid_target, alien_f1, alien_f2, lfsr_val, hp_x, hp_y;   /* Q24 (f: Hz Q16) */
    uint16_t lfsr;
    struct xd_svf svf1, svf2;
    int8_t seq_pad;
} src;

static struct {
    uint32_t w;
    int8_t active_pad;
    uint8_t prev_iwish, tape_frozen;
    uint32_t bo_base, bo_age, bo_mini_pos, freeze_anchor, stut_pos, iw_anchor;
    struct xd_lfo bo_lfo;
    int32_t tape_delay, tape_read_pos, rev_pos, rev_len, iw_phase, scrub_pos;   /* Q16 samples */
    int32_t tape_rate, iw_env, scrub_rate;                                       /* Q24 */
    int geom_age, geom_span;
    int32_t geom_prev_y, geom_next_y, geom_slope, geom_cur_y, geom_peak_y;       /* Q24 */
    int32_t disp_z[DISP_STAGES + 1], disp_fb;
    uint32_t disp_lfo, hilb_ph, hilb_w;
    int32_t ha_x1[4], ha_x2[4], ha_y1[4], ha_y2[4], hb_x1[4], hb_x2[4], hb_y1[4], hb_y2[4];
    int32_t hb_delay, hilb_lp, hilb_hp_x, hilb_hp_y, hilb_half_in, hilb_wet_prev, hilb_wet_now;
    int hilb_alt;
    int32_t out_dc_x, out_dc_y;
} fsu;

static volatile struct {
    uint8_t source, mode, bo_lfo_on, spiral_on, grit_on, arp_on;
    int32_t src_tone, src_drive, bo_smooth, spiral_fb, geom_grit, wet_mix, drive_amt, arp_density, swing, scrub;   /* Q24 */
    int32_t bo_forced_len, bo_div_base;                      /* samples (int); Q24 */
    int32_t shift_hz16;                                      /* Hz Q16 (signed) */
    int32_t step_samples;                                    /* Q16 */
    uint8_t seq[16];
} P;

static int32_t noise(void)
{
    uint32_t x = rng_state;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    rng_state = x;
    return (int32_t)x >> 7;
}
static int32_t dec30(int32_t e, int32_t c31) { return m31_2(e, c31, 1 << 15, 1 << 15); }   /* e c, rounded */
static int32_t i16q(int16_t v) { return v * 512 + (v >> 6); }   /* / 32767, Q24 */
static uint32_t inc_x(uint32_t inc, int32_t f)               /* a phase step x f (Q24, < 4) */
{
    return (uint32_t)m31((int32_t)(inc >> 1), f * 32) << 3;
}

/* ---- the source ---- */
static void trigger_step(void)
{
    uint8_t s = src.step;
    cur_step = s;
    src.step = (uint8_t)((s + 1u) & 15u);
    if (P.arp_on) {
        uint8_t slot = P.seq[s];
        if (slot == GSLOT_DRY) {
            int32_t roll = X1 / 2 + noise() / 2;
            if (P.arp_density > XF(0.72) && roll < mx(P.arp_density - XF(0.72), XF(1.4)))
                src.seq_pad = (int8_t)GSLOT_TO_PAD[1u + ((rng_state >> 8) % (GSLOTS - 1))];
            else src.seq_pad = -1;
        } else {
            int32_t roll = X1 / 2 + noise() / 2;
            src.seq_pad = roll <= P.arp_density + XF(0.15) ? (int8_t)GSLOT_TO_PAD[slot] : -1;
        }
    } else src.seq_pad = -1;
    switch (P.source) {
    case SRC_ACID:
        src.acid_target = ACID_NOTE[s] * X1;
        src.acid_env = ACID_ACC[s] ? C30(1.0) : C30(0.62);
        if ((s & 3u) == 0u) { src.kick_env = C30(1.0); src.kick_pitch = C30(1.0); src.kick_ph = 0; }
        if ((s & 1u) == 1u) src.hat_env = (s & 3u) == 2u ? C30(0.85) : C30(0.48);
        else if ((s & 3u) == 2u) src.hat_env = C30(0.75);
        break;
    case SRC_FMGRID:
        src.acid_target = FM_NOTE[s] * X1;
        src.fm_env = (s & 3u) == 0u ? C30(1.0) : (s & 1u) ? C30(0.58) : C30(0.82);
        src.fm_sub_env = C30(1.0);
        if ((s & 3u) == 0u) { src.kick_env = C30(0.92); src.kick_pitch = C30(1.0); src.kick_ph = 0; }
        break;
    case SRC_BREAK:
        if (s == 0 || s == 3 || s == 10 || s == 11) { src.kick_env = s == 0 || s == 10 ? C30(1.0) : C30(0.78); src.kick_pitch = C30(1.0); src.kick_ph = 0; }
        if (s == 4 || s == 12 || s == 7 || s == 15) { src.snare_env = s == 4 || s == 12 ? C30(1.0) : C30(0.52); src.snare_ph = 0; }
        if (s == 2 || s == 6 || s == 9 || s == 14) { src.rim_env = C30(0.75); src.rim_ph = 0; }
        src.hat_env = (s & 1u) ? C30(0.65) : C30(0.35);
        break;
    case SRC_ALIEN:
        src.acid_target = ALIEN_NOTE[s] * X1;
        src.alien_env = C30(1.0);
        src.alien_f1 = (int32_t)(260 + ((s * 73u + (rng_state & 31u)) & 63u) * 22) << 16;
        src.alien_f2 = (int32_t)(1100 + ((s * 41u + ((rng_state >> 6) & 31u)) & 63u) * 45) << 16;
        if ((s & 3u) == 0u) { src.kick_env = C30(0.75); src.kick_pitch = C30(1.0); src.kick_ph = 0; }
        break;
    case SRC_DRONE:
        if (s == 0 || s == 8) src.acid_target = (s == 0 ? 45 : 46) * X1;
        src.hat_env = (s & 3u) == 2u ? C30(0.35) : 0;
        break;
    default:
        src.noise_env = (s & 3u) == 0u ? C30(1.0) : (s & 1u) ? C30(0.72) : C30(0.45);
        src.lfsr_inc = PH(0.025) + ((uint32_t)mx(XF(0.04) + mx(XF(0.32), P.src_tone), XF(0.25) + (int32_t)(((s * 5u + 3u) & 15u) * (uint32_t)(XF(0.75) / 15))) << 8);
        if ((s & 3u) == 0u) { src.kick_env = C30(0.88); src.kick_pitch = C30(1.0); src.kick_ph = 0; }
        break;
    }
}

static int32_t hat_step(int32_t pole31, int32_t gain, int32_t fall31)
{
    int32_t nz = noise(), hp = nz - src.hp_x + m31(src.hp_y, pole31), h;
    src.hp_x = nz;
    src.hp_y = hp;
    h = mx(mx(hp, (src.hat_env >> 6)), gain);
    src.hat_env = dec30(src.hat_env, fall31);
    return h;
}

static int32_t source_sample(uint32_t car_inc)
{
    int32_t out = 0, kick = 0, d = P.src_drive;
    if (src.kick_env > C30(0.001)) {
        src.kick_ph += xd_hz_inc((46 << 16) + mx(240 << 16, mx((src.kick_pitch >> 6), (src.kick_pitch >> 6))));
        kick = mx(xd_sin(src.kick_ph), (src.kick_env >> 6));
        src.kick_pitch = dec30(src.kick_pitch, C31(0.9968));
        src.kick_env = dec30(src.kick_env, C31(0.9992));
    }
    switch (P.source) {
    case SRC_ACID: {
        int32_t raw = xd_osc_next(&src.osc1), lp, acid, hat = 0;
        lp = xd_svf_next(&src.svf1, mx(raw, XF(0.85) + mx(XF(0.75), d)));
        acid = mx(xd_softclip(mx(lp, XF(1.1) + mx(XF(1.2), d))), XF(0.25) + mx(XF(0.75), (src.acid_env >> 6)));
        if (src.hat_env > C30(0.002)) hat = hat_step(C31(0.82), XF(0.28), C31(0.9978));
        src.acid_env = dec30(src.acid_env, C31(0.99945));
        out = mx(acid, XF(0.62)) + mx(kick, XF(0.52)) + hat;
        break;
    }
    case SRC_FMGRID: {
        int32_t mod, idx, car, sq;
        src.fm_mod_ph += inc_x(car_inc >> 2, XF(0.35) + mx(XF(1.8), (src.fm_sub_env >> 6)));
        mod = xd_sin(src.fm_mod_ph);
        idx = mx(XF(0.18) + mx(XF(0.85), d), XF(0.25) + mx(XF(0.75), (src.fm_env >> 6)));
        src.fm_car_ph += car_inc;
        car = xd_sin(src.fm_car_ph + ((uint32_t)mx(mod, idx) << 8));
        xd_svf_next(&src.svf1, mx(car, XF(1.15)));
        sq = xd_softclip(mx(mx(src.svf1.band, XF(1.35)) + mx(src.svf1.low, XF(0.55)), X1 + mx(XF(1.4), d)));
        src.fm_env = dec30(src.fm_env, C31(0.99935));
        src.fm_sub_env = dec30(src.fm_sub_env, C31(0.9988));
        out = mx(sq, XF(0.62)) + mx(kick, XF(0.48));
        break;
    }
    case SRC_BREAK: {
        int32_t sn = 0, rim = 0, hat = 0;
        if (src.snare_env > C30(0.002)) {
            int32_t body;
            src.snare_ph += xd_hz_inc((175 << 16) + mx(120 << 16, (src.snare_env >> 6)));
            body = mx(xd_sin(src.snare_ph), XF(0.55));
            xd_svf_next(&src.svf1, noise());
            sn = mx(body + mx(src.svf1.band, XF(1.25)), (src.snare_env >> 6));
            src.snare_env = dec30(src.snare_env, C31(0.9986));
        }
        if (src.rim_env > C30(0.002)) {
            src.rim_ph += xd_hz_inc((680 << 16) + mx(340 << 16, P.src_tone));
            rim = mx(mx(mx(xd_sin(src.rim_ph), src.rim_ph < 0x80000000u ? X1 : -XF(0.6)), (src.rim_env >> 6)), XF(0.55));
            src.rim_env = dec30(src.rim_env, C31(0.9972));
        }
        if (src.hat_env > C30(0.002)) hat = hat_step(C31(0.85), XF(0.34), C31(0.9981));
        out = xd_softclip(mx(mx(kick, XF(0.72)) + mx(sn, XF(0.70)) + rim + hat, X1 + mx(XF(0.75), d)));
        break;
    }
    case SRC_ALIEN: {
        int32_t exc, voice;
        src.alien_ph += inc_x(car_inc, XF(0.65) + mx(XF(1.45), mx((src.alien_env >> 6), (src.alien_env >> 6))));
        exc = (src.alien_ph < PH(0.28) ? X1 : -XF(0.35)) + mx(XF(0.35), xd_sin(src.alien_ph * 3u));
        xd_svf_next(&src.svf1, exc);
        xd_svf_next(&src.svf2, exc);
        voice = mx(mx(src.svf1.band, XF(0.9)) + mx(src.svf2.band, XF(0.85)), XF(0.2) + mx(XF(0.8), (src.alien_env >> 6)));
        src.alien_env = dec30(src.alien_env, C31(0.9992));
        out = mx(xd_softclip(mx(voice, XF(1.1) + mx(XF(0.9), d))), XF(0.65)) + mx(kick, XF(0.42));
        break;
    }
    case SRC_DRONE: {
        int32_t s1, s2, s3, rm, raw;
        src.osc1.inc = car_inc;
        src.osc2.inc = car_inc + (uint32_t)m31((int32_t)(car_inc >> 1), C31(0.014));
        src.osc3.inc = car_inc - (uint32_t)m31((int32_t)(car_inc >> 1), C31(0.004));   /* x 1.498 */
        src.osc3.inc = (car_inc >> 1) + src.osc3.inc;
        s1 = xd_osc_next(&src.osc1);
        s2 = xd_osc_next(&src.osc2);
        s3 = xd_osc_next(&src.osc3);
        rm = mx(mx(s1, s3), XF(0.35) + mx(XF(0.65), d));
        raw = mx(s1 + s2 + mx(s3, XF(0.65)), XF(0.32)) + mx(rm, XF(0.35));
        out = mx(xd_softclip(mx(xd_svf_next(&src.svf1, raw), X1 + mx(XF(0.85), d))), XF(0.85));
        break;
    }
    default: {
        uint32_t ph = src.lfsr_ph + src.lfsr_inc;
        int32_t perc;
        if (ph < src.lfsr_ph) {
            uint16_t b = (uint16_t)((src.lfsr ^ (src.lfsr >> 4)) & 1u);
            src.lfsr = (uint16_t)((src.lfsr >> 1) | (b << 8));
            if (src.lfsr == 0) src.lfsr = 0x1A5u;
            src.lfsr_val = (src.lfsr & 1u) ? X1 : -X1;
        }
        src.lfsr_ph = ph;
        xd_svf_next(&src.svf1, src.lfsr_val);
        perc = mx(mx(src.svf1.band, XF(1.15)) + mx(mx(src.lfsr_val, XF(0.25)), d), XF(0.18) + mx(XF(0.82), (src.noise_env >> 6)));
        src.noise_env = dec30(src.noise_env, C31(0.9991));
        out = mx(xd_softclip(mx(perc, X1 + mx(XF(0.75), d))), XF(0.65)) + mx(kick, XF(0.45));
        break;
    }
    }
    return out;
}

/* ---- the FX ---- */
static int32_t fsu_read(int32_t pos16)                       /* the buffer between two samples, Q24 */
{
    uint32_t a = (uint32_t)(pos16 >> 16) & FSU_MASK, b = (a + 1u) & FSU_MASK;
    int32_t va = i16q(fsu_buf[a]), vb = i16q(fsu_buf[b]);
    return va + m31(vb - va, (pos16 & 0xffff) << 15);
}

static int32_t hilbert_step_16k(int32_t x, int32_t inc, int32_t fb)
{
    int32_t d = i16q(hilb_buf[(fsu.hilb_w - 1680u) & HILB_MASK]), a = d, b = fsu.hb_delay, s, c, shifted, hp;
    int k;
    for (k = 0; k < 4; k++) {
        int32_t y = m31(a - fsu.ha_y2[k], HILB_A[k]) + fsu.ha_x2[k];
        fsu.ha_x2[k] = fsu.ha_x1[k]; fsu.ha_x1[k] = a;
        fsu.ha_y2[k] = fsu.ha_y1[k]; fsu.ha_y1[k] = y;
        a = y;
    }
    fsu.hb_delay = d;
    for (k = 0; k < 4; k++) {
        int32_t y = m31(b - fsu.hb_y2[k], HILB_B[k]) + fsu.hb_x2[k];
        fsu.hb_x2[k] = fsu.hb_x1[k]; fsu.hb_x1[k] = b;
        fsu.hb_y2[k] = fsu.hb_y1[k]; fsu.hb_y1[k] = y;
        b = y;
    }
    fsu.hilb_ph += (uint32_t)inc;
    s = xd_sin(fsu.hilb_ph);
    c = xd_sin(fsu.hilb_ph + 0x40000000u);
    shifted = mx(a, c) - mx(b, s);
    hp = shifted - fsu.hilb_hp_x + m31(fsu.hilb_hp_y, C31(0.985));
    fsu.hilb_hp_x = shifted;
    fsu.hilb_hp_y = hp;
    fsu.hilb_lp += m31(hp - fsu.hilb_lp, C31(0.58));
    hilb_buf[fsu.hilb_w] = xd_i16(xd_softclip(mx(x, XF(0.72)) + mx(fsu.hilb_lp, fb)));
    fsu.hilb_w = (fsu.hilb_w + 1u) & HILB_MASK;
    return fsu.hilb_lp;
}

static int32_t geometer_step(int32_t x, int span, int32_t grit, int fold, int32_t fold_drive, int32_t levels, int32_t inv_levels)
{
    int32_t y;
    if (xabs(x) > xabs(fsu.geom_peak_y)) fsu.geom_peak_y = x;
    if (++fsu.geom_age >= span) {
        fsu.geom_prev_y = fsu.geom_next_y;
        fsu.geom_next_y = fsu.geom_peak_y;
        fsu.geom_peak_y = x;
        fsu.geom_age = 0;
        fsu.geom_span = span;
        fsu.geom_slope = (fsu.geom_next_y - fsu.geom_prev_y) / span;
        fsu.geom_cur_y = fsu.geom_prev_y;
    }
    y = fsu.geom_cur_y;
    fsu.geom_cur_y += fsu.geom_slope;
    if (fold || grit > XF(0.05)) {
        int32_t z = mx(y, fold_drive);
        if (z > X1) z = 2 * X1 - z;
        else if (z < -X1) z = -2 * X1 - z;
        z = xclamp(z, -X1, X1);
        if (fold) {
            int32_t zl = mx(z, levels), q = (zl + (z >= 0 ? X1 / 2 : -X1 / 2)) / X1;
            z = q * inv_levels;
        }
        y = z;
    }
    return y;
}

/* the 24-stage allpass (a one-multiply form: the example's transfer) */
static int32_t disperser_step(int32_t x, int32_t coef, int32_t fb)
{
    int32_t s = xd_softclip(x + mx(fsu.disp_fb, fb)), prev = fsu.disp_z[0], *z = fsu.disp_z + 1, a = coef * 128, k;
    fsu.disp_z[0] = s;
#define AP_STAGE(j) { int32_t y_ap = m31(s - z[j], a) + prev; prev = z[j]; z[j] = y_ap; s = y_ap; }
    for (k = 0; k < DISP_STAGES; k += 4, z += 4) { AP_STAGE(0) AP_STAGE(1) AP_STAGE(2) AP_STAGE(3) }
#undef AP_STAGE
    fsu.disp_fb = s;
    return s;
}

static uint32_t blocks;

XO_CODE static void render(int16_t *out, int n)
{
    int32_t acid_hz16, lfo_val, scrub = P.scrub, disp_coef, bo_div, iw_period = 120 << 16, iw_scrub_back, sp_hz16, sp_fb, sp_mix;
    int32_t inv_xfade = 0, stut_env_k = 0, splice_fade, inv_fade = 0, fold_drive, levels, inv_levels, iw_drive, grit_g;
    uint32_t car_inc, bo_forced, bo_mini, bo_xfade, stut_len;
    int iw_note, iw_on, eff_pad = -1, geom_span, spiral_active, freeze_write, i;

    src.acid_note += mx(src.acid_target - src.acid_note, XF(0.28));
    acid_hz16 = xd_note_hz(src.acid_note);
    car_inc = xd_hz_inc(acid_hz16);
    {
        int32_t t = P.src_tone, d = P.src_drive, cut;
        switch (P.source) {
        case SRC_ACID:
            src.osc1.inc = car_inc;
            cut = (180 << 16) + mx((1400 << 16) + mx(4200 << 16, t), mx((src.acid_env >> 6), (src.acid_env >> 6))) + mx(900 << 16, t);
            xd_svf_set(&src.svf1, xclamp(cut, 120 << 16, 9500 << 16), XF(0.35) + mx(XF(0.56), d));
            break;
        case SRC_FMGRID:
            cut = (280 << 16) + mx((900 << 16) + mx(3600 << 16, t), (src.fm_env >> 6));
            xd_svf_set(&src.svf1, xclamp(cut, 180 << 16, 8200 << 16), XF(0.45) + mx(XF(0.45), d));
            break;
        case SRC_BREAK:
            xd_svf_set(&src.svf1, (1400 << 16) + mx(2800 << 16, t), XF(0.32));
            break;
        case SRC_ALIEN: {
            int32_t sc = XF(0.65) + mx(XF(0.85), t);
            xd_svf_set(&src.svf1, xclamp(mx(sc, src.alien_f1 >> 4) << 4, 180 << 16, 6500 << 16), XF(0.72));
            xd_svf_set(&src.svf2, xclamp(mx(sc, src.alien_f2 >> 4) << 4, 400 << 16, 8800 << 16), XF(0.76));
            break;
        }
        case SRC_DRONE: {
            int32_t lfo;
            src.drone_lfo_ph += PH(0.00055);
            lfo = X1 / 2 + xd_sin(src.drone_lfo_ph) / 2;
            cut = (320 << 16) + mx((600 << 16) + mx(3800 << 16, t), XF(0.25) + mx(XF(0.75), lfo));
            xd_svf_set(&src.svf1, xclamp(cut, 220 << 16, 8600 << 16), XF(0.38) + mx(XF(0.44), d));
            break;
        }
        default:
            cut = (450 << 16) + mx((1600 << 16) + mx(4200 << 16, t), (src.noise_env >> 6));
            xd_svf_set(&src.svf1, xclamp(cut, 220 << 16, 8500 << 16), XF(0.52) + mx(XF(0.38), d));
            break;
        }
    }
    lfo_val = xd_lfo_next(&fsu.bo_lfo);
    fsu.disp_lfo += PH(0.0045);
    disp_coef = xclamp(XF(0.68) + mx(XF(0.16), xd_sin(fsu.disp_lfo)) + mx(XF(0.10), scrub), XF(0.42), XF(0.89));

    iw_note = midi_iwish_note;
    if (iw_note < 0 && P.mode == MODE_IWISH) iw_note = manual_iwish_note;
    iw_on = iw_note >= 0;
    if (!iw_on) {
        if (P.mode == MODE_GLITCH && manual_pad >= 0) eff_pad = manual_pad;
        else if (P.arp_on && src.seq_pad >= 0) eff_pad = src.seq_pad;
    }
    if (iw_on) {
        if (!fsu.prev_iwish) { fsu.iw_anchor = fsu.w; fsu.iw_phase = 0; fsu.iw_env = 0; }
        fsu.prev_iwish = 1;
    } else fsu.prev_iwish = 0;
    if (eff_pad != fsu.active_pad) {                         /* a new pad: its state from here */
        fsu.active_pad = (int8_t)eff_pad;
        fsu.freeze_anchor = fsu.w;
        fsu.bo_age = 0;
        fsu.bo_mini_pos = 0;
        fsu.stut_pos = 0;
        fsu.tape_delay = 1 << 16;
        fsu.tape_rate = X1;
        fsu.tape_frozen = 0;
        fsu.tape_read_pos = (int32_t)(fsu.w << 16);
        fsu.rev_pos = 0;
        fsu.rev_len = xclamp(P.step_samples / 2, 384 << 16, 3600 << 16);
        fsu.scrub_pos = (int32_t)(((fsu.w - 1024u) & FSU_MASK) << 16);
        fsu.scrub_rate = X1;
        if (eff_pad >= 0 && eff_pad <= 3) {
            uint32_t init_mini = (uint32_t)P.bo_forced_len / (2u << eff_pad);
            if (init_mini < 32u) init_mini = 32u;
            if (init_mini > 1800u) init_mini = 1800u;
            fsu.bo_base = (fsu.w - init_mini) & FSU_MASK;
            fsu.bo_age = init_mini;
        }
    }

    bo_div = P.bo_div_base;
    if (eff_pad >= 0 && eff_pad <= 3) bo_div = mx((2 << eff_pad) * X1, XF(0.55) + mx(XF(0.90 / 20), P.bo_div_base));
    bo_div = mx(xd_exp2(mx(scrub, XF(1.15))), bo_div);
    if (P.bo_lfo_on) bo_div = mx(xd_exp2(mx(lfo_val, XF(0.85))), bo_div);
    bo_div = xclamp(bo_div, XF(1.5), XF(48.0));
    bo_forced = (uint32_t)xclamp(P.bo_forced_len, 480, 3600);
    bo_mini = (uint32_t)xd_div((int32_t)bo_forced, bo_div, 24);   /* bo_div Q24: forced / div, truncated */
    if (bo_mini < 24u) bo_mini = 24u;
    if (bo_mini > bo_forced) bo_mini = bo_forced;
    bo_xfade = (uint32_t)mx(mx(XF(0.24), P.bo_smooth), (int32_t)bo_mini);
    if (bo_xfade > 128u) bo_xfade = 128u;
    if (bo_xfade > 1u) inv_xfade = X1 / (int32_t)bo_xfade;

    if (iw_on) {
        int32_t hz16 = xd_note_hz(iw_note * X1);
        iw_period = xclamp((int32_t)dsp_udiv64(32000, 0, (uint32_t)hz16), 12 << 16, 3600 << 16);
    }
    iw_scrub_back = mx(X1 / 2 + scrub / 2, 2400 << 16);
    splice_fade = mx(4 << 16, X1 - mx(XF(0.75), P.drive_amt));   /* Q16 */
    if (splice_fade > 1 << 16) inv_fade = (int32_t)dsp_udiv64(256, 0, (uint32_t)splice_fade);   /* 1 / fade, Q24 */
    iw_drive = P.grit_on ? XF(1.8) + mx(XF(3.2), P.drive_amt) : XF(1.15);

    geom_span = (int)(XF(6.0) + mx(mx(XF(26.0), XF(0.35) + mx(XF(0.65), P.geom_grit)), xd_exp2(mx(scrub, XF(0.65))))) >> 24;
    geom_span = xclamp(geom_span, 4, 44);
    fold_drive = X1 + mx(P.geom_grit, eff_pad == 11 ? XF(3.2) : XF(1.3));
    levels = XF(3.0) + mx(X1 - P.geom_grit, XF(9.0));
    inv_levels = xd_div(X1, levels, 24);

    spiral_active = P.spiral_on || eff_pad == 12 || eff_pad == 13;
    sp_hz16 = P.shift_hz16;
    sp_fb = P.spiral_fb;
    sp_mix = P.spiral_on ? XF(0.38) + mx(XF(0.35), P.wet_mix) : 0;
    if (eff_pad == 12 || eff_pad == 13) {
        sp_hz16 = (eff_pad == 12 ? 75 << 16 : -(75 << 16)) + mx(65 << 16, scrub);
        sp_fb = XF(0.82);
        sp_mix = XF(0.85);
    }
    if (!xh_int_fx) {                                        /* the spiral on the DSP: its control word */
        int c = (int)(sp_hz16 >> 9);                         /* a spiral pad: Hz x 128 */
        if (c > -1280 && c < 1280) c = c < 0 ? -1280 : 1280;
        xh_ctl = (int16_t)(!spiral_active ? 0 : eff_pad == 12 || eff_pad == 13 ? xclamp(c, -32000, 32000) : 256);
        xh_fx_send(X1, 0);
    }
    sp_hz16 = sp_hz16 * 4 + m31(sp_hz16, C31(0.096));        /* a 16 kHz phase step: x 2^32 / 16000 / 2^16 */

    freeze_write = !playing || iw_on || eff_pad == 4 || eff_pad == 5 || eff_pad == 8 || eff_pad == 9 ||
                   ((eff_pad == 6 || eff_pad == 7) && fsu.tape_frozen);
    stut_len = (uint32_t)xclamp((eff_pad == 5 ? P.step_samples / 4 : P.step_samples / 2) >> 16, 128, 3600);
    stut_env_k = xd_div(XF(0.35), (int32_t)stut_len, 0);    /* 0.35 / len, Q24 */
    grit_g = X1 + mx(XF(1.15), P.drive_amt);
    blocks++;

    for (i = 0; i < n; i++) {
        int32_t live_src = 0, fx_sig, y, dc;
        samples++;
        if (playing) {
            if (--src.step_left <= 0) {
                src.step_left += mx(P.step_samples, (src.step & 1u) ? X1 - P.swing : X1 + P.swing) >> 16;
                if (src.step_left < 64) src.step_left = 64;
                trigger_step();
            }
            live_src = source_sample(car_inc);
            if (!freeze_write) {
                fsu_buf[fsu.w] = xd_i16(live_src);
                fsu.w = (fsu.w + 1u) & FSU_MASK;
            }
        }
        fx_sig = live_src;
        if (iw_on) {                                         /* IWISH: a loop of the note's period */
            int32_t start = (int32_t)(fsu.iw_anchor << 16) - iw_period - iw_scrub_back, s0 = fsu_read(start + fsu.iw_phase);
            if (inv_fade && fsu.iw_phase < splice_fade) {
                int32_t t = m31(fsu.iw_phase << 12, inv_fade) << 3;   /* phase / fade, Q24 */
                int32_t s_prev = fsu_read(start + iw_period - splice_fade + fsu.iw_phase);
                s0 = s_prev + mx(s0 - s_prev, t);
            }
            fsu.iw_phase += 1 << 16;
            while (fsu.iw_phase >= iw_period) fsu.iw_phase -= iw_period;
            if (fsu.iw_env < X1) { fsu.iw_env += XF(0.018); if (fsu.iw_env > X1) fsu.iw_env = X1; }
            fx_sig = mx(xd_softclip(mx(s0, iw_drive)), fsu.iw_env);
        } else if (eff_pad >= 0 && eff_pad <= 3) {           /* Buffer Override */
            if (fsu.bo_age >= bo_forced) { fsu.bo_base = fsu.w; fsu.bo_age = 0; fsu.bo_mini_pos = 0; }
            if (!(fsu.bo_age < bo_mini && playing)) {
                int32_t s0 = i16q(fsu_buf[(fsu.bo_base + fsu.bo_mini_pos) & FSU_MASK]);
                if (bo_xfade > 1u && fsu.bo_mini_pos < bo_xfade) {
                    int32_t t = (int32_t)fsu.bo_mini_pos * inv_xfade;
                    int32_t s1 = i16q(fsu_buf[(fsu.bo_base + bo_mini - bo_xfade + fsu.bo_mini_pos) & FSU_MASK]);
                    s0 = s1 + mx(s0 - s1, t);
                }
                fx_sig = s0;
            }
            fsu.bo_age++;
            if (++fsu.bo_mini_pos >= bo_mini) fsu.bo_mini_pos = 0;
        } else if (eff_pad == 4 || eff_pad == 5) {           /* stutter */
            uint32_t base = (fsu.freeze_anchor - stut_len) & FSU_MASK;
            int32_t s0 = i16q(fsu_buf[(base + fsu.stut_pos) & FSU_MASK]);
            if (fsu.stut_pos < 24u) {
                int32_t t = (int32_t)fsu.stut_pos * (X1 / 24), s1 = i16q(fsu_buf[(base + stut_len - 24u + fsu.stut_pos) & FSU_MASK]);
                s0 = s1 + mx(s0 - s1, t);
            }
            fx_sig = eff_pad == 5 ? mx(s0, X1 - (int32_t)fsu.stut_pos * stut_env_k) : s0;
            if (++fsu.stut_pos >= stut_len) fsu.stut_pos = 0;
        } else if (eff_pad == 6 || eff_pad == 7) {           /* tape stop */
            int32_t dec = eff_pad == 6 ? (X1 + 5750) / 11500 : (X1 + 2150) / 4300;
            if (fsu.tape_rate > 0) { fsu.tape_rate -= dec; if (fsu.tape_rate < 0) fsu.tape_rate = 0; }
            if (!fsu.tape_frozen) {
                fsu.tape_delay += (X1 - fsu.tape_rate) >> 8;
                if (fsu.tape_delay >= 3400 << 16 || !playing) {
                    fsu.tape_frozen = 1;
                    fsu.tape_read_pos = (int32_t)(fsu.w << 16) - fsu.tape_delay;
                } else fx_sig = fsu_read((int32_t)(fsu.w << 16) - fsu.tape_delay);
            }
            if (fsu.tape_frozen) {
                fx_sig = fsu_read(fsu.tape_read_pos);
                fsu.tape_read_pos += fsu.tape_rate >> 8;
            }
            if (fsu.tape_rate < XF(0.06)) fx_sig = mx(fx_sig, mx(fsu.tape_rate, XF(1.0 / 0.06)));
        } else if (eff_pad == 8 || eff_pad == 9) {           /* reverse */
            int32_t s0 = fsu_read((int32_t)(fsu.freeze_anchor << 16) - (2 << 16) - fsu.rev_pos);
            if (fsu.rev_pos < 32 << 16) s0 = mx(s0, fsu.rev_pos << 3);   /* pos / 32, Q24 */
            else if (fsu.rev_pos > fsu.rev_len - (32 << 16)) s0 = mx(s0, (fsu.rev_len - fsu.rev_pos) << 3);
            fsu.rev_pos += eff_pad == 8 ? 1 << 16 : 1 << 15;
            if (fsu.rev_pos >= fsu.rev_len) fsu.rev_pos -= fsu.rev_len;
            fx_sig = s0;
        } else if (eff_pad == 10 || eff_pad == 11) {         /* Geometer */
            int32_t in_g = playing ? live_src : fsu_read((int32_t)((fsu.w - (samples & 1023u)) << 16));
            fx_sig = geometer_step(in_g, geom_span, P.geom_grit, eff_pad == 11, fold_drive, levels, inv_levels);
        } else if (eff_pad == 14) {                          /* the disperser */
            int32_t in_d = playing ? live_src : fsu_read((int32_t)((fsu.w - (samples & 1023u)) << 16));
            fx_sig = disperser_step(in_d, disp_coef, XF(0.42));
        } else if (eff_pad == 15) {                          /* a pitch-drop scrub into it */
            fsu.scrub_rate = m31(fsu.scrub_rate, C31(0.99978));
            if (fsu.scrub_rate < XF(0.22)) fsu.scrub_rate = XF(1.35);
            fsu.scrub_pos += fsu.scrub_rate >> 8;
            if (fsu.scrub_pos >= FSU_LEN << 16) fsu.scrub_pos -= FSU_LEN << 16;
            fx_sig = disperser_step(fsu_read(fsu.scrub_pos), xclamp(disp_coef + XF(0.08), XF(0.5), XF(0.91)), XF(0.55));
        }
        y = iw_on ? fx_sig : live_src + mx(fx_sig - live_src, P.wet_mix);
        if (P.grit_on && !iw_on) y = mx(xd_softclip(mx(y, grit_g)), XF(0.80));
        if (spiral_active && !xh_int_fx) y = mx(y, X1 - mx(XF(0.35), sp_mix));   /* + the DSP's wet */
        else if (spiral_active) {
            int32_t sp_wet;
            if ((fsu.hilb_alt ^= 1)) {
                fsu.hilb_half_in = y;
                sp_wet = (fsu.hilb_wet_prev + fsu.hilb_wet_now) / 2;
            } else {
                fsu.hilb_wet_prev = fsu.hilb_wet_now;
                fsu.hilb_wet_now = hilbert_step_16k((fsu.hilb_half_in + y) / 2, sp_hz16, sp_fb);
                sp_wet = fsu.hilb_wet_prev;
            }
            y = mx(y, X1 - mx(XF(0.35), sp_mix)) + mx(sp_wet, sp_mix);
        }
        dc = y - fsu.out_dc_x + m31(fsu.out_dc_y, C31(0.995));
        fsu.out_dc_x = y;
        fsu.out_dc_y = dc;
        y = xd_softclip(mx(dc, XF(0.96)));
        out[i] = (int16_t)m31(y, 29600 << 7);
    }
}

/* ---- the panel's side ---- */
static void ov_apply(void)
{
    int k;
    P.source = (uint8_t)xclamp(V[PRESET_V], 0, SOURCES - 1);
    P.mode = (uint8_t)V[V_MODE];
    P.bo_lfo_on = (uint8_t)V[V_BOLFO];
    P.spiral_on = (uint8_t)V[V_SPIRAL];
    P.grit_on = (uint8_t)V[V_GRIT];
    P.arp_on = (uint8_t)V[V_ARP];
    P.src_tone = xpct(V[V_TONE]);
    P.src_drive = xpct(V[V_DRIVE_SRC]);
    P.bo_forced_len = 512 + mx(3000 * 256, xpct(V[V_BOSIZE])) / 256;
    P.bo_div_base = XF(1.5) + mx(XF(18.5), xpct(V[V_BODIV]));
    P.bo_smooth = xpct(V[V_BOSMOOTH]);
    P.scrub = xpct(V[V_SCRUB]);
    P.shift_hz16 = V[V_SHIFT] << 16;
    P.spiral_fb = XF(0.15) + mx(XF(0.72), xpct(V[V_SPFB]));
    P.geom_grit = xpct(V[V_GGRIT]);
    P.wet_mix = xpct(V[V_WET]);
    P.drive_amt = xpct(V[V_DRIVE]);
    P.arp_density = xpct(V[V_DENSE]);
    P.swing = mx(xpct(V[V_SWING]), XF(0.32));
    P.step_samples = (int32_t)dsp_udiv64(480000u >> 16, 480000u << 16, (uint32_t)xclamp(V[V_BPM], 90, 175));
    for (k = 0; k < 16; k++) P.seq[k] = (uint8_t)xclamp(V[V_SEQ0 + k], 0, GSLOTS - 1);
    xh_send(1, V[V_RSEND] * 32767 / 100, V[V_DSEND] * 32767 / 100);
}

static void ov_preset(int n) { V[PRESET_V] = (int16_t)xclamp(n, 0, SOURCES - 1); ov_apply(); }

static uint8_t midi_stack[8], midi_count, pads_down;

static void ov_key(int note, int vel)
{
    int i, j;
    for (i = 0; i < midi_count; i++)                         /* the held notes, the last on top */
        if (midi_stack[i] == note) { for (j = i; j + 1 < midi_count; j++) midi_stack[j] = midi_stack[j + 1]; midi_count--; break; }
    if (vel && midi_count < 8) midi_stack[midi_count++] = (uint8_t)note;
    midi_iwish_note = midi_count ? (int8_t)midi_stack[midi_count - 1] : -1;
}

static void ov_stop(void)
{
    playing = 0;
    midi_count = 0;
    midi_iwish_note = manual_pad = manual_iwish_note = -1;
}

static void ov_control(int c, int v)
{
    if (c == XC_PLAY) playing = !playing;
    if (c == XC_PAD) {
        int p = v & 7, k = p + (V[V_PADR] ? 8 : 0), last = -1, i;
        if (v & 0x100) pads_down |= (uint8_t)(1 << p);
        else pads_down &= (uint8_t)~(1 << p);
        if (v & 0x100) last = k;                             /* the newest pad, else the lowest still held */
        else for (i = 0; i < 8; i++) if (pads_down & (1 << i)) { last = i + (V[V_PADR] ? 8 : 0); break; }
        if (last < 0) { manual_pad = -1; manual_iwish_note = -1; }
        else if (P.mode == MODE_GLITCH) { manual_pad = (int8_t)last; manual_iwish_note = -1; }
        else { manual_pad = -1; manual_iwish_note = (int8_t)(47 + last + V[V_OCT] * 12); }
    }
}

static int ov_pad_leds(void)
{
    int a = fsu.active_pad;
    return pads_down | (a >= 0 && (a >> 3) == V[V_PADR] ? 1 << (a & 7) : 0);
}

static void ov_reset(void)
{
    int k;
    memset(fsu_buf, 0, sizeof fsu_buf);
    memset(hilb_buf, 0, sizeof hilb_buf);
    memset(&src, 0, sizeof src);
    memset(&fsu, 0, sizeof fsu);
    rng_state = 0x2468ACE1u;
    samples = blocks = 0;
    playing = 0;
    manual_pad = manual_iwish_note = midi_iwish_note = -1;
    midi_count = pads_down = 0;
    src.osc1.wave = XW_SAW;
    src.osc2.wave = XW_SAW;
    src.osc3.wave = XW_SQUARE;
    src.acid_note = src.acid_target = 40 * X1;
    src.lfsr = 0x1A5u;
    src.lfsr_inc = PH(0.08);
    src.alien_f1 = 700 << 16;
    src.alien_f2 = 1800 << 16;
    src.seq_pad = -1;
    fsu.active_pad = -1;
    fsu.bo_lfo.wave = XL_TRIANGLE;
    fsu.bo_lfo.inc = PH(1.8 / 500);
    fsu.geom_span = 14;
    fsu.rev_len = 2000 << 16;
    fsu.tape_rate = X1;
    xd_svf_set(&src.svf1, 1200 << 16, XF(0.55));
    xd_svf_set(&src.svf2, 2200 << 16, XF(0.65));
    memset(V, 0, sizeof V);
    V[V_BOLFO] = 1; V[V_GRIT] = 1; V[V_BPM] = 138; V[V_TONE] = 62; V[V_DRIVE_SRC] = 55; V[V_BOSIZE] = 52; V[V_BODIV] = 42;
    V[V_BOSMOOTH] = 25; V[V_SHIFT] = 66; V[V_SPFB] = 62; V[V_GGRIT] = 45; V[V_WET] = 92; V[V_DRIVE] = 55; V[V_DENSE] = 65;
    V[V_SWING] = 8;
    for (k = 0; k < 16; k++) V[V_SEQ0 + k] = SEQ_DEFAULT[k];
    ov_apply();
}

static const struct xsdk SDK = { ov_reset, ov_preset, ov_apply, ov_key, ov_stop, render, ov_control, 0, 1, 1 };   /* dry: no analog filter */

/* the DSP's "spiral" (dspfx/spiral.c), style override; the spiral pads
 * through xh_ctl */
static void ov_fx(struct xeng_fx *o)
{
    static const char *const N[5] = { "Style", "Time", "Shift", "Fback", "Mix" };
    int32_t mix = XF(0.38) + mx(XF(0.35), P.wet_mix);
    int v[5], i;
    v[0] = 1;
    v[1] = 105;                                              /* 1680 samples at 16 kHz */
    v[2] = V[V_SHIFT];
    v[3] = (int)(((P.spiral_fb >> 8) * 1000) >> 16);
    v[4] = (int)(((mix >> 8) * 1000) >> 16);
    o->mod = "spiral";
    o->np = 5;
    for (i = 0; i < 5; i++) { o->p[i].name = N[i]; o->p[i].v = v[i]; }
}
static void ov_init(uint32_t rate) { (void)rate; xh_start(&SDK); }
static int ov_busy(void) { return playing; }

/* ---- pages ---- */
static const char *const MODE_NAME[2] = { "glitch", "iwish" };
static const char *const PADR[2] = { "1-8", "9-16" };

static const struct xeng_item SRC_ITEMS[] = {
    { "source", PRESET_V, 0, SOURCES - 1, SRC_NAME }, { "tone", V_TONE, 0, 100, 0 }, { "drive", V_DRIVE_SRC, 0, 100, 0 },
    { "pads", V_MODE, 0, 1, MODE_NAME }, { "pad row", V_PADR, 0, 1, PADR }, { "octave", V_OCT, -1, 1, 0 },
};
static const struct xeng_item BUF_ITEMS[] = {
    { "div lfo", V_BOLFO, 0, 1, X_ONOFF }, { "size", V_BOSIZE, 0, 100, 0 }, { "divisor", V_BODIV, 0, 100, 0 },
    { "smooth", V_BOSMOOTH, 0, 100, 0 }, { "scrub", V_SCRUB, -100, 100, 0 },
};
static const struct xeng_item SPIRAL_ITEMS[] = {
    { "spiral", V_SPIRAL, 0, 1, X_ONOFF }, { "shift Hz", V_SHIFT, -150, 150, 0 }, { "feedback", V_SPFB, 0, 100, 0 },
    { "geometer", V_GGRIT, 0, 100, 0 },
};
static const struct xeng_item SEQ_ITEMS[] = {
    { "auto glitch", V_ARP, 0, 1, X_ONOFF }, { "density", V_DENSE, 0, 100, 0 }, { "swing", V_SWING, 0, 100, 0 },
    { "tempo", V_BPM, 90, 175, 0 },
    { "step 1", V_SEQ0, 0, GSLOTS - 1, SLOT_NAME }, { "step 2", V_SEQ0 + 1, 0, GSLOTS - 1, SLOT_NAME },
    { "step 3", V_SEQ0 + 2, 0, GSLOTS - 1, SLOT_NAME }, { "step 4", V_SEQ0 + 3, 0, GSLOTS - 1, SLOT_NAME },
    { "step 5", V_SEQ0 + 4, 0, GSLOTS - 1, SLOT_NAME }, { "step 6", V_SEQ0 + 5, 0, GSLOTS - 1, SLOT_NAME },
    { "step 7", V_SEQ0 + 6, 0, GSLOTS - 1, SLOT_NAME }, { "step 8", V_SEQ0 + 7, 0, GSLOTS - 1, SLOT_NAME },
    { "step 9", V_SEQ0 + 8, 0, GSLOTS - 1, SLOT_NAME }, { "step 10", V_SEQ0 + 9, 0, GSLOTS - 1, SLOT_NAME },
    { "step 11", V_SEQ0 + 10, 0, GSLOTS - 1, SLOT_NAME }, { "step 12", V_SEQ0 + 11, 0, GSLOTS - 1, SLOT_NAME },
    { "step 13", V_SEQ0 + 12, 0, GSLOTS - 1, SLOT_NAME }, { "step 14", V_SEQ0 + 13, 0, GSLOTS - 1, SLOT_NAME },
    { "step 15", V_SEQ0 + 14, 0, GSLOTS - 1, SLOT_NAME }, { "step 16", V_SEQ0 + 15, 0, GSLOTS - 1, SLOT_NAME },
};
static const struct xeng_item MIX_ITEMS[] = {
    { "wet", V_WET, 0, 100, 0 }, { "grit", V_GRIT, 0, 1, X_ONOFF }, { "overdrive", V_DRIVE, 0, 100, 0 },
    { "rev send", V_RSEND, 0, 100, 0 }, { "dly send", V_DSEND, 0, 100, 0 },
};
static const struct xeng_item REV_KNOBS[] = {
    { "rev send", V_RSEND, 0, 100, 0 }, { "dly send", V_DSEND, 0, 100, 0 }, { "wet", V_WET, 0, 100, 0 },
    { "overdrive", V_DRIVE, 0, 100, 0 }, { "shift Hz", V_SHIFT, -150, 150, 0 }, { "feedback", V_SPFB, 0, 100, 0 },
    { "scrub", V_SCRUB, -100, 100, 0 }, { "density", V_DENSE, 0, 100, 0 },
};
static const struct xeng_item FADERS[] = {
    { "tone", V_TONE, 0, 100, 0 }, { "drive", V_DRIVE_SRC, 0, 100, 0 }, { "size", V_BOSIZE, 0, 100, 0 },
    { "divisor", V_BODIV, 0, 100, 0 }, { "wet", V_WET, 0, 100, 0 }, { "geometer", V_GGRIT, 0, 100, 0 },
};

#if XUI
#include <stdio.h>
#include "kernel.h"
static void ov_status(char *b, int n)
{
    int a = fsu.active_pad;
    if (midi_iwish_note >= 0 || manual_iwish_note >= 0) snprintf(b, (size_t)n, "%s iwish", SRC_NAME[P.source]);
    else snprintf(b, (size_t)n, "%s %s%s", SRC_NAME[P.source], a >= 0 ? "pad " : "", playing ? " play" : "");
    if (a >= 0 && midi_iwish_note < 0) { size_t l = strlen(b); if (l + 3 < (size_t)n) snprintf(b + l, (size_t)n - l, " %d", a + 1); }
}

#define OV_UI ov_status, 0
#else
#define OV_UI 0, 0
#endif

static const struct xeng_page PAGES[] = {
    XPAGE("SOURCE", SRC_ITEMS), XPAGE("BUFFER", BUF_ITEMS), XPAGE("SPIRAL", SPIRAL_ITEMS), XPAGE("SEQ", SEQ_ITEMS),
    { 0, 0, 0, 0, 0 }, XPAGE("MIX", MIX_ITEMS),
};

const struct xeng xeng_override = {
    "OVERRIDE", PAGES, XNPAGES(PAGES), SRC_NAME, SOURCES, V, NV + 1,
    ov_init, xh_preset, xh_apply, xh_post, xh_render, ov_busy, ov_fx, OV_UI, 0, 0, 1,
    REV_KNOBS, 8, FADERS, 6, XENG_NO_FILTER, V_BPM + 1, 0, 0, ov_pad_leds,
};

#ifndef __mcoldfire__
void override_test_set(int arp, int play)                    /* host tests */
{
    V[V_ARP] = (int16_t)arp;
    playing = (uint8_t)play;
    ov_apply();
}
#endif
