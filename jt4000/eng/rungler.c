/*
 * RUNGLER: the JT-4000 SDK's examples/rungler (a Benjolin: two triangle /
 * pulse VCOs, 2x oversampled, an 8-bit shift register whose top 3 bits
 * are the "rungle" CV that bends both VCOs and an SVF; a wavefolder, a
 * 24-stage allpass disperser, delay and reverb at 16 kHz) in fixed point,
 * 32 kHz, through eng/xhost.c.  The sound follows the example's render.
 *
 * The panel: HOME's jog = the 8 chaos presets; pads 1-8 flip bits 0-7 of
 * the shift register (lit = the bit is 1); PLAY freezes / frees its clock;
 * MIDI notes play VCO1 (Phrygian-stepped, as the example's PITCH keys).
 */
#include <string.h>
#include "xport.h"

#define DISP_STAGES 24
#define DELAY_LEN 4096                              /* 256 ms at 16 kHz */
enum { MIX_PWM, MIX_TRI_PWM, MIX_RUNGLE, MIX_RING, MIX_DISPERSE, MIX_MODES };
enum { RUNGLE_LOOP, RUNGLE_CHAOS, RUNGLE_LOCK, RUNGLE_MODES };

static const char *const MIX_NAME[MIX_MODES] = { "pwm", "tri+pwm", "rungle", "ring", "disperse" };
static const char *const RUNGLE_NAME[RUNGLE_MODES] = { "loop", "chaos", "lock" };
static const char *const PRESET_NAME[8] = { "r2-d2 chat", "acid loop", "alien bugs", "laser swarm",
                                            "drone lock", "sub bounce", "metal scream", "goa hypnotist" };
static const int32_t DAC[8] = { 0, XF(1 / 7.0), XF(2 / 7.0), XF(3 / 7.0), XF(4 / 7.0), XF(5 / 7.0), XF(6 / 7.0), X1 };
static const uint8_t PHRYGIAN_8[8] = { 0, 1, 4, 5, 7, 8, 10, 12 };
static const uint8_t SYNC_X2[12] = { 1, 2, 4, 6, 8, 12, 16, 24, 32, 48, 64, 96 };   /* the ratios x 2 */

/* ---- the values: the example's cfg, percent ---- */
enum {
    V_MIX, V_RMODE, V_DISP, V_GATE, V_LOCK, V_BPM, V_SEED,
    V_VCO1, V_VCO2, V_XFM, V_RV1, V_RV2, V_RFILT, V_DFREQ, V_FXMIX, V_SVFRES, V_DECAY, V_DRIVE, V_SLEW, V_CHAOS,
    V_FREEZE, V_RSEND, V_DSEND, NV
};
static int16_t V[NV + 1];
#define PRESET_V NV

/* mix, rungle, disperser, gate, lock, bpm, seed, then the 13 knobs (percent) */
static const uint8_t PRESETS[8][20] = {
    { MIX_TRI_PWM, RUNGLE_LOOP, 1, 0, 0, 138, 0xA7, 62, 34, 30, 72, 54, 76, 48, 34, 68, 42, 30, 14, 55 },
    { MIX_PWM, RUNGLE_LOCK, 0, 1, 1, 138, 0xD5, 52, 38, 12, 52, 8, 85, 38, 30, 80, 36, 52, 8, 50 },
    { MIX_RING, RUNGLE_CHAOS, 1, 0, 0, 144, 0x6B, 78, 58, 72, 65, 68, 62, 68, 28, 72, 25, 44, 4, 64 },
    { MIX_DISPERSE, RUNGLE_LOOP, 1, 1, 0, 140, 0xB3, 48, 30, 34, 78, 48, 70, 40, 56, 62, 48, 38, 2, 55 },
    { MIX_TRI_PWM, RUNGLE_LOCK, 1, 0, 0, 126, 0x99, 50, 56, 42, 24, 26, 56, 30, 62, 58, 75, 36, 72, 48 },
    { MIX_RUNGLE, RUNGLE_LOOP, 1, 1, 0, 136, 0xE2, 45, 23, 26, 76, 78, 80, 34, 44, 76, 40, 48, 20, 58 },
    { MIX_PWM, RUNGLE_CHAOS, 0, 0, 0, 150, 0x5F, 84, 76, 84, 80, 82, 66, 75, 26, 74, 50, 76, 5, 72 },
    { MIX_DISPERSE, RUNGLE_LOOP, 1, 1, 1, 142, 0xC9, 58, 38, 22, 60, 16, 86, 52, 52, 82, 34, 58, 10, 55 },
};

/* ---- DSP state ---- */
static struct xd_svf svf;
static struct xd_reverb reverb;
static int16_t delay_buf[DELAY_LEN];
static struct xd_tape delay_tape;
static int32_t disp_z[DISP_STAGES + 1], disp_fb_last, dc_x, dc_y;  /* Q24: the last input, each stage's last output */
static uint32_t vco1_ph, vco2_ph;
static int32_t vco1_tri_last, vco2_tri_last;                       /* Q24 */
static int32_t rungle_cv, env_level, step_ping;                    /* Q24 */
static uint8_t prev_dac3;
static int32_t wet_now, wet_prev, half_in, del_lp;
static int alt;

static volatile uint8_t sr_reg = 0xA7, frozen, pitch_override, pitch_held, env_trigger_req;
static volatile int32_t pitch_hz8 = 110 << 8;                      /* VCO1 from a MIDI note, Hz Q8 */

/* what render reads (the example's P), set by apply */
static volatile struct {
    int32_t vco1_hz8, vco2_hz8;                    /* Hz Q8 */
    int32_t xfm1, xfm2;                            /* xfm_oct x 0.65 / 0.55, Q28 */
    int32_t r_vco1_oct, r_vco2_oct, r_filt_oct;    /* Q24 */
    int32_t disp_a;                                /* Q31 */
    int32_t disp_fb, fx_mix, del_fb, svf_res, drive, fold_gain;   /* Q24 */
    int32_t del_samples;                           /* Q16 */
    int32_t decay_mul, slew_c;                     /* Q31 */
    int32_t phryg;                                 /* clamp(r_vco1_oct x 0.45, 0, 2), Q24 */
    uint8_t mix_mode, rungle_mode, disperser_on, gate_mode, tempo_lock;
} P;

/* Hz Q8 -> phase step at 64 kHz: hz x 2^32 / 64000 / 256 = hz8 x 262.144 */
static inline uint32_t os_inc(int32_t hz8) { return (uint32_t)hz8 * 262u + (uint32_t)m31(hz8, C31(0.144)); }
static inline int32_t tri(uint32_t ph)               /* the example's triangle, Q24 */
{
    int32_t p = (int32_t)(ph >> 8);
    return p < X1 / 2 ? 4 * p - X1 : 3 * X1 - 4 * p;
}

/* a step bent by oct octaves (Q24, within +-6), as the example's clamp
 * of the frequency to 0.35 .. 11000 Hz */
static inline uint32_t bend(int32_t inc, int32_t oct)
{
    uint32_t u = (uint32_t)m31(inc, (int32_t)xd_exp2u(oct >> 8, 25));   /* inc 2^oct / 64 */
    if (u > PH(11000.0 / 64000) >> 6) return PH(11000.0 / 64000);
    u <<= 6;
    return u < PH(0.35 / 64000) ? PH(0.35 / 64000) : u;
}

static void rg_fx(struct xeng_fx *o)                /* the reverb / delay, on the DSP */
{
    o->bpm = V[V_BPM];
    o->serial = 1;
    o->rev_size = xh_rev_size(reverb.decay);
    o->rev_damp = 40;
    o->dly_ms = xh_ms16(P.del_samples);
    o->dly_fb = xh_pct(P.del_fb);
    o->dly_damp = 45;
}

static void render(int16_t *out, int n)
{
    int32_t v1_base = (int32_t)os_inc(pitch_override ? pitch_hz8 : P.vco1_hz8), v2_base = (int32_t)os_inc(P.vco2_hz8);   /* steps at 64 kHz */
    int32_t r_v1 = P.r_vco1_oct, r_v2 = P.r_vco2_oct, r_f = P.r_filt_oct, xfm1 = P.xfm1, xfm2 = P.xfm2;
    int32_t disp_a = P.disp_a, disp_fb = P.disp_fb, fx_mix = P.fx_mix, del_s = P.del_samples, del_fb = P.del_fb;
    int32_t svf_res = P.svf_res, dec_mul = P.decay_mul, drive = P.drive, slew_c = P.slew_c, phryg = P.phryg;
    int mix_mode = P.mix_mode, r_mode = P.rungle_mode;
    if (!xh_int_fx) xh_fx_send(mx(fx_mix, XF(0.55)), mx(fx_mix, XF(0.58)));
    int disp_active = P.disperser_on || mix_mode == MIX_DISPERSE, gate_on = P.gate_mode;
    int quant = P.tempo_lock || pitch_override, i, os, k;
    if (env_trigger_req) { env_trigger_req = 0; env_level = X1; step_ping = XF(0.85); }

    for (i = 0; i < n; i++) {
        uint8_t dac3 = (uint8_t)((sr_reg >> 5) & 7u);
        int32_t r_bi, v1_oct, t1, t2, acc = 0, x, filt, shaped, amp, dry, y;
        uint32_t inc1b, inc2b;
        rungle_cv += m31(DAC[dac3] - rungle_cv, slew_c);
        r_bi = rungle_cv * 2 - X1;
        if ((i & 15) == 0) {
            int32_t oct = mx(r_bi, r_f) + (gate_on ? mx(env_level, XF(2.2)) : XF(0.6));
            oct = xclamp(oct + XF(8.906891), XF(5.491853), XF(13.425215));   /* 480 x 2^oct, 45..11000 Hz */
            xd_svf_set(&svf, (int32_t)xd_exp2u(oct >> 8, 16), svf_res);
        }
        v1_oct = quant ? mx(PHRYGIAN_8[dac3] * (X1 / 12), phryg) : mx(r_bi, r_v1);
        inc1b = bend(v1_base, v1_oct);
        inc2b = bend(v2_base, mx(r_bi, r_v2));
        t1 = vco1_tri_last;
        t2 = vco2_tri_last;
        for (os = 0; os < 2; os++) {
            /* cross-FM: 1 + clamp(t x xfm, -0.88, 3.8), the step within 0.000004 .. 0.24 */
            int32_t fm1 = X1 + xclamp(m28(t2, xfm1), -XF(0.88), XF(3.8)), fm2 = X1 + xclamp(m28(t1, xfm2), -XF(0.88), XF(3.8)), pwm, sig;
            uint32_t inc1 = (uint32_t)m31((int32_t)inc1b, fm1 << 4), inc2 = (uint32_t)m31((int32_t)inc2b, fm2 << 4), ph;   /* / 8 */
            int rise, p1;
            inc1 = inc1 > PH(0.24) >> 3 ? PH(0.24) : inc1 << 3;
            inc2 = inc2 > PH(0.24) >> 3 ? PH(0.24) : inc2 << 3;
            if (inc1 < 17180) inc1 = 17180;
            if (inc2 < 17180) inc2 = 17180;
            vco1_ph += inc1;
            ph = vco2_ph + inc2;
            rise = ph < vco2_ph;
            vco2_ph = ph;
            t1 = tri(vco1_ph);
            t2 = tri(vco2_ph);
            p1 = vco1_ph < 0x80000000u;
            if (rise && !frozen) {                           /* the shift register, clocked by VCO2 */
                uint8_t s = sr_reg, bit7 = (uint8_t)((s >> 7) & 1u), in_bit, nd;
                if (r_mode == RUNGLE_LOOP) in_bit = (uint8_t)(p1 ^ bit7);
                else if (r_mode == RUNGLE_CHAOS) in_bit = (uint8_t)(p1 ^ (((s >> 7) ^ (s >> 5) ^ (s >> 4)) & 1u));
                else in_bit = bit7;
                s = (uint8_t)((s << 1) | in_bit);
                sr_reg = s;
                nd = (uint8_t)((s >> 5) & 7u);
                if (gate_on && (nd != prev_dac3 || P.tempo_lock)) env_level = X1;
                if (nd != prev_dac3) { step_ping = XF(0.75); prev_dac3 = nd; }
            }
            pwm = t1 > t2 ? X1 : -X1;
            switch (mix_mode) {
            case MIX_PWM: sig = mx(pwm, XF(0.85)); break;
            case MIX_TRI_PWM: sig = mx(t1, XF(0.45)) + mx(t2, XF(0.25)) + mx(pwm, XF(0.45)); break;
            case MIX_RUNGLE: sig = mx(r_bi, XF(0.65)) + mx(pwm, XF(0.45)) + mx(t1, XF(0.20)); break;
            case MIX_RING: sig = mx(mx(t1, t2), XF(0.82)) + mx(pwm, XF(0.35)); break;
            default:
                sig = mx(pwm, XF(0.58)) + mx(r_bi, XF(0.35)) + mx(step_ping, XF(0.75));
                step_ping = m31(step_ping, C31(0.88));
                break;
            }
            acc += sig;
        }
        vco1_tri_last = t1;
        vco2_tri_last = t2;
        x = acc / 2;
        xd_svf_next(&svf, xd_softclip(mx(x, XF(0.82))));
        filt = mx(svf.low, XF(0.78)) + mx(svf.band, XF(0.28));
        if (drive < XF(0.05)) shaped = filt;
        else {                                               /* the sine wavefolder: sin(2 pi x 0.25 f) */
            int32_t f_in = xclamp(mx(filt, P.fold_gain), -6 * X1, 6 * X1);
            int32_t folded = xd_sin((uint32_t)f_in << 6);
            shaped = mx(filt, X1 - mx(drive, XF(0.65))) + mx(folded, mx(drive, XF(0.85)));
        }
        if (gate_on) {
            amp = XF(0.08) + mx(XF(0.92), env_level);
            if (!pitch_held) env_level = m31(env_level, dec_mul);
            else env_level = m31(env_level, C31(0.9992)) + XF(0.35 * 0.0008);
        } else {
            amp = X1;
            env_level = X1;
        }
        dry = mx(shaped, amp);
        if (disp_active) {                                   /* 24 first-order allpasses, one multiply each */
            int32_t d = dry + mx(xd_softclip(disp_fb_last), disp_fb), dc, prev = disp_z[0], *z = disp_z + 1;
            disp_z[0] = d;
#define AP_STAGE(j) { int32_t y_ap = m31(d - z[j], disp_a) + prev; prev = z[j]; z[j] = y_ap; d = y_ap; }
            for (k = 0; k < DISP_STAGES; k += 4, z += 4) {   /* y = a (x - y1) + x1: the next stage's x1 is this y1 */
                AP_STAGE(0) AP_STAGE(1) AP_STAGE(2) AP_STAGE(3)
            }
#undef AP_STAGE
            disp_fb_last = d;
            dc = d - dc_x + m31(dc_y, C31(0.995));
            dc_x = d;
            dc_y = dc;
            dry = mix_mode == MIX_DISPERSE ? dc : mx(dry, XF(0.30)) + mx(dc, XF(0.78));
        }
        if (!xh_int_fx) y = dry;                                /* the reverb / echo: the DSP's (xh_fx_send) */
        else if ((alt ^= 1)) {
            half_in = dry;
            y = dry + mx((wet_prev + wet_now) / 2, fx_mix);
        } else {
            int32_t fx_in = (half_in + dry) / 2, del, rev;
            del = xd_tape_read(&delay_tape, del_s);
            del_lp += m31(del - del_lp, C31(0.45));
            xd_tape_write(&delay_tape, xd_softclip(fx_in + mx(del_lp, del_fb)));
            rev = xd_reverb_next(&reverb, fx_in + mx(XF(0.38), del_lp));
            wet_prev = wet_now;
            wet_now = mx(XF(0.58), del_lp) + mx(XF(0.55), rev);
            y = dry + mx(wet_prev, fx_mix);
        }
        y = xd_softclip(mx(y, XF(1.10)));
        out[i] = (int16_t)m31(y, 28200 << 7);
    }
}

/* ---- the panel's side ---- */
/* tan(x) as the example's series, x Q28 */
static int32_t tan28(int32_t x)
{
    int32_t x2 = m28(x, x), g = C28(0.05396825);
    g = C28(0.13333333) + m28(x2, g);
    g = C28(0.33333333) + m28(x2, g);
    g = C28(1.0) + m28(x2, g);
    return m28(x, g);
}

static void rg_apply(void)
{
    int32_t cm = XF(0.25) + mx(XF(1.5), xpct(V[V_CHAOS])), xfm, t, a, del_s, dec8, slew_ms, d;
    int32_t disp_hz16;
    P.vco1_hz8 = (int32_t)xd_exp2u((XF(7) + mx(xpct(V[V_VCO1]), XF(12.5507))) >> 8, 0);   /* 0.5 x 2^(12.55 v), Q8 */
    if (V[V_LOCK]) {
        int idx = xclamp(V[V_VCO2] * 12 / 100, 0, 11);
        P.vco2_hz8 = V[V_BPM] * 256 * SYNC_X2[idx] / 120;    /* bpm / 60 x ratio */
    } else P.vco2_hz8 = (int32_t)xd_exp2u((XF(7) + mx(xpct(V[V_VCO2]), XF(12.5507))) >> 8, 0);
    xfm = xclamp(mx(mx(xpct(V[V_XFM]), cm), XF(3.2)), 0, XF(4.5));
    P.xfm1 = mx(xfm, XF(0.65)) * 16;
    P.xfm2 = mx(xfm, XF(0.55)) * 16;
    P.r_vco1_oct = xclamp(mx(mx(xpct(V[V_RV1]), cm), XF(3.8)), 0, XF(5.0));
    P.r_vco2_oct = xclamp(mx(mx(xpct(V[V_RV2]), cm), XF(3.8)), 0, XF(5.0));
    P.r_filt_oct = xclamp(mx(mx(xpct(V[V_RFILT]), cm), XF(4.4)), 0, XF(5.5));
    P.phryg = xclamp(mx(P.r_vco1_oct, XF(0.45)), 0, XF(2.0));
    disp_hz16 = (int32_t)xd_exp2u((XF(7.491853) + mx(xpct(V[V_DFREQ]), XF(4.74))) >> 8, 16);   /* 180 x 2^(4.74 f) */
    t = m31(disp_hz16, C31(0.402123859659));                 /* pi hz / 32000, Q28 */
    if (t > C28(1.1)) t = C28(1.1);
    t = tan28(t);
    a = xd_div(t - C28(1.0), t + C28(1.0), 31);
    P.disp_a = xclamp(a, -C31(0.94), C31(0.40));
    if (V[V_LOCK]) {
        del_s = (int32_t)(((uint32_t)16000 * 45 << 8) / (uint32_t)V[V_BPM]) << 8;   /* a dotted 16th, Q16 */
        while (del_s > (DELAY_LEN - 64) << 16) del_s /= 2;
    } else del_s = (640 << 16) + mx(XF(2600.0 / 256), X1 - xpct(V[V_DFREQ]));   /* Q16 */
    P.del_samples = xclamp(del_s, 128 << 16, (DELAY_LEN - 32) << 16);
    /* the decay: -40 dB in 0.025 x 2^(6 d) s = -60 dB in 1.506 x that many samples */
    d = (int32_t)xd_exp2u(mx(xpct(V[V_DECAY]), XF(6)) >> 8, 16);                 /* 2^(6 d), Q16 */
    dec8 = (int32_t)((((uint32_t)d >> 4) * 1205u) >> 4);                          /* x 0.025 x 32000 x 1.506, Q8 */
    P.decay_mul = xclamp((int32_t)xd_fall_n(dec8), C31(0.990), C31(0.99985));
    d = xpct(V[V_SLEW]);
    slew_ms = 26214 + mx(XF(160.0 / 256), mx(d, d));                             /* 0.4 + 160 s^2 ms, Q16 */
    P.slew_c = xclamp(xd_div(65536, 65536 + 32 * slew_ms, 31), C31(0.0002), C31(0.95));
    P.disp_fb = xclamp(mx(xpct(V[V_FXMIX]), XF(0.44)), 0, XF(0.44));
    P.fx_mix = xclamp(mx(xpct(V[V_FXMIX]), XF(0.72)), 0, XF(0.72));
    P.del_fb = xclamp(XF(0.18) + mx(xpct(V[V_FXMIX]), XF(0.48)), XF(0.18), XF(0.66));
    P.svf_res = xclamp(mx(xpct(V[V_SVFRES]), XF(0.92)), 0, XF(0.92));
    P.drive = xclamp(xpct(V[V_DRIVE]), 0, X1);
    P.fold_gain = XF(0.55) + mx(XF(2.4), mx(P.drive, P.drive));
    P.mix_mode = (uint8_t)V[V_MIX];
    P.rungle_mode = (uint8_t)V[V_RMODE];
    P.disperser_on = (uint8_t)V[V_DISP];
    P.gate_mode = (uint8_t)V[V_GATE];
    P.tempo_lock = (uint8_t)V[V_LOCK];
    reverb.decay = XF(0.25) + mx(XF(0.62), xpct(V[V_FXMIX]));
    reverb.damp = XF(0.40);
    frozen = (uint8_t)V[V_FREEZE];
    xh_send(1, V[V_RSEND] * 32767 / 100, V[V_DSEND] * 32767 / 100);
}

static void rg_preset(int n)
{
    const uint8_t *p;
    int i;
    n = xclamp(n, 0, 7);
    p = PRESETS[n];
    V[PRESET_V] = (int16_t)n;
    for (i = 0; i < 20; i++) V[V_MIX + i] = p[i];
    V[V_FREEZE] = 0;
    sr_reg = (uint8_t)V[V_SEED];
    env_level = X1;
    step_ping = XF(0.7);
    pitch_override = pitch_held = 0;
    rg_apply();
}

static void rg_key(int note, int vel)             /* MIDI: VCO1's pitch and the gate, as the example's */
{
    if (vel) {
        int32_t hz16 = xclamp(xd_note_hz(note * X1), 16 << 16, 4000 << 16);
        pitch_hz8 = hz16 >> 8;
        pitch_override = pitch_held = 1;
        env_trigger_req = 1;
    } else pitch_held = 0;
}

static void rg_stop(void) { pitch_held = 0; pitch_override = 0; }

static void rg_control(int c, int v)
{
    if (c == XC_PLAY) { V[V_FREEZE] = !V[V_FREEZE]; frozen = (uint8_t)V[V_FREEZE]; }
    if (c == XC_PAD && (v & 0x100) && (v & 0xff) < 8) { sr_reg ^= (uint8_t)(1u << (v & 7)); env_trigger_req = 1; }
}

static int rg_pad_leds(void) { return sr_reg; }

static void rg_reset(void)
{
    memset(&svf, 0, sizeof svf);
    memset(&reverb, 0, sizeof reverb);
    memset(disp_z, 0, sizeof disp_z);
    disp_fb_last = dc_x = dc_y = 0;
    vco1_ph = vco2_ph = 0;
    vco1_tri_last = vco2_tri_last = 0;
    rungle_cv = 0;
    env_level = X1;
    step_ping = 0;
    prev_dac3 = 0;
    wet_now = wet_prev = half_in = del_lp = 0;
    alt = 0;
    xd_tape_init(&delay_tape, delay_buf, DELAY_LEN);
    memset(V, 0, sizeof V);
    V[V_RSEND] = 0; V[V_DSEND] = 0;
    rg_preset(0);
}

static const struct xsdk SDK = { rg_reset, rg_preset, rg_apply, rg_key, rg_stop, render, rg_control, 0, 0, 1 };   /* dry: no analog filter */
static void rg_init(uint32_t rate) { (void)rate; xh_start(&SDK); }
static int rg_busy(void) { return !frozen; }

/* ---- pages ---- */
static const char *const KEYS_LOCK[2] = { "free", "sync" };
static const char *const ENV_MODE[2] = { "drone", "gate" };
static const struct xeng_item CORE_ITEMS[] = {
    { "preset", PRESET_V, 0, 7, PRESET_NAME }, { "mix", V_MIX, 0, MIX_MODES - 1, MIX_NAME }, { "rungler", V_RMODE, 0, RUNGLE_MODES - 1, RUNGLE_NAME },
    { "vco 1", V_VCO1, 0, 100, 0 }, { "vco 2", V_VCO2, 0, 100, 0 }, { "cross fm", V_XFM, 0, 100, 0 },
    { "chaos", V_CHAOS, 0, 100, 0 }, { "freeze", V_FREEZE, 0, 1, X_ONOFF },
};
static const struct xeng_item RUNGLE_ITEMS[] = {
    { "rng>vco 1", V_RV1, 0, 100, 0 }, { "rng>vco 2", V_RV2, 0, 100, 0 }, { "rng>filter", V_RFILT, 0, 100, 0 },
    { "slew", V_SLEW, 0, 100, 0 }, { "filter res", V_SVFRES, 0, 100, 0 }, { "vco 2 clock", V_LOCK, 0, 1, KEYS_LOCK },
    { "tempo", V_BPM, 70, 180, 0 },
};
static const struct xeng_item SHAPE_ITEMS[] = {
    { "envelope", V_GATE, 0, 1, ENV_MODE }, { "decay", V_DECAY, 0, 100, 0 }, { "drive/fold", V_DRIVE, 0, 100, 0 },
    { "disperser", V_DISP, 0, 1, X_ONOFF }, { "disp freq", V_DFREQ, 0, 100, 0 }, { "fx mix", V_FXMIX, 0, 100, 0 },
};
static const struct xeng_item MIX_ITEMS[] = {
    { "rev send", V_RSEND, 0, 100, 0 }, { "dly send", V_DSEND, 0, 100, 0 }, { "fx mix", V_FXMIX, 0, 100, 0 },
};
static const struct xeng_item REV_KNOBS[] = {
    { "rev send", V_RSEND, 0, 100, 0 }, { "dly send", V_DSEND, 0, 100, 0 }, { "chaos", V_CHAOS, 0, 100, 0 },
    { "slew", V_SLEW, 0, 100, 0 }, { "filter res", V_SVFRES, 0, 100, 0 }, { "decay", V_DECAY, 0, 100, 0 },
    { "drive/fold", V_DRIVE, 0, 100, 0 }, { "fx mix", V_FXMIX, 0, 100, 0 },
};
static const struct xeng_item FADERS[] = {
    { "vco 1", V_VCO1, 0, 100, 0 }, { "vco 2", V_VCO2, 0, 100, 0 }, { "cross fm", V_XFM, 0, 100, 0 },
    { "rng>vco 1", V_RV1, 0, 100, 0 }, { "rng>vco 2", V_RV2, 0, 100, 0 }, { "rng>filter", V_RFILT, 0, 100, 0 },
};

#if XUI
#include <stdio.h>
#include "kernel.h"
static void rg_status(char *b, int n)
{
    snprintf(b, (size_t)n, "%s %s%s", MIX_NAME[P.mix_mode], RUNGLE_NAME[P.rungle_mode], frozen ? " frozen" : "");
}

#define RG_UI rg_status, 0
#else
#define RG_UI 0, 0
#endif

static const struct xeng_page PAGES[] = {
    XPAGE("CORE", CORE_ITEMS), XPAGE("RUNGLE", RUNGLE_ITEMS), XPAGE("SHAPE", SHAPE_ITEMS), { 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0 }, XPAGE("MIX", MIX_ITEMS),
};

const struct xeng xeng_rungler = {
    "RUNGLER", PAGES, XNPAGES(PAGES), PRESET_NAME, 8, V, NV + 1,
    rg_init, xh_preset, xh_apply, xh_post, xh_render, rg_busy, rg_fx, RG_UI, 0, 0, 1,
    REV_KNOBS, 8, FADERS, 6, XENG_NO_FILTER, V_BPM + 1, 0, 0, rg_pad_leds,
};
