/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Philip Bos (ECHOFIELD), DP-008EX port.
 *
 * ECHOFIELD on the DP-008EX: the granular engine, its six modes, the DRIFT
 * ORACLE and the effects chain.  A port of the FM-1 engine (app/dsp/
 * engine.c) to the MCF5249, line by line where it can be:
 *   - single precision -> Q16 at control rate (efmath.h: ex2, lg2, pow,
 *     sqrt, one-pole coefficients), Q15 int32 audio per sample;
 *   - the grains read 16-bit PCM from the SDRAM through a one-block cache
 *     each, in SRAM1 (no data cache on the 5249: every SDRAM access waits
 *     on a 16-bit bus); the grain loop, the effects and the output run
 *     from SRAM0 (.sram.text) on the audio task's SRAM stack;
 *   - the filter is the kernel's EMAC state-variable filter (dsplib);
 *   - the half-rate section (echo, FDN reverb, shimmer) runs on the effects
 *     DSP (dspfx/echofx.c): the engine sends the filtered signal and gives
 *     its parameters (meter.fx); width and dry are applied to the return
 *     there, so dry + return = the FM-1's output;
 *   - one core: the FM-1's second core rendered the odd grains.
 *
 * Real-time rules as on the FM-1: called from the audio task only
 * (ef_render), no allocation, no files, bounded loops.
 */
#include <stdint.h>
#include <string.h>
#include "ef.h"
#include "efmath.h"
#include "fxk.h"
#include "cfint.h"

/* the control code's products (M16: 138 of them, compute_ctl, spawn, schedule ...) on the EMAC: kernel
 * cfint.h's cf_esmulshz, = smul (towards zero) word for word, ~half its cycles (one mac.l and one muls.l for
 * dsp_umulh's four muls.l). It needs the fractional mode: ef_render sets it for its whole run (its EMAC loops
 * save and restore it). M16C: the C form, in the functions called outside ef_render (ef_post, the UI's
 * ef_window). On the PC (no EMAC) cf_esmulshz is the C model. CHECK=1 builds check it at boot: ef_emac_check. */
#undef M16
#define M16(a, b) cf_esmulshz((a), (b), 16)
#define smule(a, b, s) cf_esmulshz((a), (b), (s))
#define M16C(a, b) smul((a), (b), 16)

#if defined(__mcoldfire__)
#ifndef KSEC                          /* (k2.1) a section per object: --gc-sections drops the unused (board.h) */
#define KSEC_S2(x) #x
#define KSEC_S(x)  KSEC_S2(x)
#define KSEC(s)    s ".c" KSEC_S(__COUNTER__)
#endif
#define EF_HOT __attribute__((section(".sram.text"), noinline, optimize("O2")))
/* the per-block code (ef_render's control loop, its divisions) in SRAM0 too, at -Os: from SDRAM it refilled the
 * I-cache every block (PORTING.md rules 18, 23: code in SRAM is worth 10-25 % measured on the chip) */
#define EF_WARM __attribute__((section(".sram.text"), noinline))
/* per-sample code that does not fit SRAM0: SRAM1's top 12 KB (kernel.ld .sram1x, loaded and copied at boot) */
#define EF_HOT1 __attribute__((section(".sram1.text"), noinline, optimize("O2")))
#define EF_FASTD __attribute__((section(KSEC(".sram.data")), aligned(4)))
#define EF_S1 __attribute__((section(KSEC(".sram1.bss")), aligned(16)))      /* NOLOAD: cleared in ef_init */
#define EF_S1H __attribute__((section(KSEC(".sram1hi.bss")), aligned(16)))
#define EF_S1M __attribute__((section(KSEC(".sram1m.bss")), aligned(4)))       /* SRAM1's middle 4 KB, NOLOAD */
#else
#define EF_HOT __attribute__((noinline))
#define EF_WARM __attribute__((noinline))
#define EF_HOT1 __attribute__((noinline))
#define EF_FASTD
#define EF_S1
#define EF_S1H
#define EF_S1M
#endif

#define SUB (64u * EF_SR / 44100u)        /* control-rate sub-block, output samples: 1.45 ms (32 at 22.05 kHz) */
#define SRX (44100 / EF_SR_HZ)            /* per-sample steps written for 44.1 kHz: x this (2 at 22.05 kHz) */
#define WOW_INC ((uint32_t)(0.55 * 4294967296.0 / EF_SR_HZ + 0.5))   /* 0.55 Hz, a 32-bit phase per sample */
#define WOW_NZ ((int32_t)(0.1 * 4294967296.0 / EF_SR_HZ + 0.5))      /* +- 0.1 Hz */
#define FLUT_INC ((uint32_t)(7.3 * 4294967296.0 / EF_SR_HZ + 0.5))   /* 7.3 Hz */
#define SWEEP_INC ((uint32_t)(0.35 * 4294967296.0 / EF_SR_HZ + 0.5)) /* 0.35 Hz, Q32 turns */
/* the tape's delay: a fixed centre, the wow and the flutter around it (so moving them bends no pitch); the
 * centre leaves room for both at their deepest and one sample for the interpolation: 10 ms, Q8 samples */
#define TAPE_D8 ((int32_t)(0.010 * EF_SR_HZ * 256.0 + 0.5))
#define WOW_D ((int32_t)(0.0085 * EF_SR_HZ * 256.0 + 0.5))           /* the deepest wow, 8.5 ms: +-50 cents at 0.55 Hz */
#define FLUT_D ((int32_t)(0.0005 * EF_SR_HZ * 256.0 + 0.5))          /* the deepest flutter, 0.5 ms: +-24 cents of its 7.3 Hz sine */
#if EF_SR_HZ == 22050
#define FLUT_NA 1461                      /* the flutter's noise: a random target every 32 frames, a one-pole to it
                                           * every 8 (2756 Hz): 20 Hz, Q15 */
#else
#define FLUT_NA 737                       /* (5512 Hz) */
#endif
#define AGE_REC (39 * SRX)                /* wear recovery a sample, Q16 */
#define TSTOP ((int32_t)(1.6 * EF_SR_HZ)) /* tape stop, 1.6 s */
#if EF_SR_HZ == 22050
#define SVF_OCT 104                       /* flt_g (tan(pi f / 44100)): f at 22.05 kHz is 2 f there, an octave up (127/log2(900) x 8) */
#define CUT_SM 2069                       /* the cutoff's smoothing every 8 samples: 1 - (1 - 0.004)^8 */
#else
#define SVF_OCT 0
#define CUT_SM 1039                       /* 1 - (1 - 0.002)^8 */
#endif
#define WIN_N 256u
#define Q 12u                             /* read positions: Q20.12 source samples */
#define BLK 256u                          /* grain cache block, samples */
#define STEP_MIN (1024 * SRX)             /* 1/64 at 44.1 kHz, Q16 */
#define STEP_MAX (262144 * SRX)           /* 4.0 at 44.1 kHz: +24 st */
#define LOAD_MAX (56 * 65536 * SRX)       /* sum over grains of (1 + step): the copy budget (per output sample: x SRX) */
#define TAPE_LEN FXK_TAPE_LEN            /* tape stage's line, stereo (the longest read: 10 + 8.5 + 0.5 ms + 1, 420 samples, after a block written) */
#define DT16(m) (((uint32_t)(m) * 65536u + EF_SR / 2u) / EF_SR)   /* m samples in seconds, Q16 */

/* ------------------------------------------------------------------ random */
static uint32_t rng_s EF_FASTD = 0x1234567u;
static uint32_t fx_rng_s EF_FASTD = 0x89ABCDEFu;
static inline uint32_t xs(uint32_t *s) { return dsp_rand(s); }
static inline int32_t rnd16(void) { return (int32_t)(xs(&rng_s) >> 16); }               /* 0 .. 1, Q16 */
static inline int32_t rndb(void) { return (int32_t)(xs(&rng_s) >> 15) - 65536; }        /* -1 .. 1, Q16 */
static inline int chance(int32_t p) { return rnd16() < p; }                             /* p Q16 */

/* ------------------------------------------------------------------ state */
typedef struct {
    uint8_t on, win, rev, tone;           /* tone: 0 none, 1 low-pass, 2 high-pass */
    int32_t blk;                          /* the block in cache, -1 none */
    uint32_t cj;                          /* the grain whose cache it read last (the shared cache) */
    uint32_t pos, inc;                    /* Q12 source position and step */
    uint32_t len, age;                    /* output samples */
    uint32_t delay;                       /* start offset inside the sub-block */
    uint32_t wph, wstep;                  /* window phase, Q16 table entries */
    int32_t gl, gr;                       /* pan x level, Q14 */
    int32_t tone_a, z;                    /* one-pole colour, Q14 */
    int32_t load;                         /* 1 + step, Q16 */
    int16_t cache[BLK + 2u];              /* the block + the next block's first sample (+ pad) */
} grain_t;

typedef struct {
    int32_t timer, glide_cur, glide_target;            /* Q16 s, Q16 st */
    int32_t bloom, scatter_burst, rev_swell, octave_flick, hush;   /* Q16 s */
    int chord[4], nchord, bass_deg, last_scale, last_drone, on;
} oracle_t;

typedef struct {
    int32_t size, density, jitter, center, scatter;    /* size Q16 s, density Q16 grains/s */
    int32_t pitch_rand, rev_prob, pan_spread, amp, tone, tone_rand;
    int win, clocked, tape;
    int32_t tape_speed;
} ctl_t;

static ef_ctl_t ctl EF_FASTD;
static ef_meter_t meter;
static int32_t sm[P_COUNT] EF_FASTD;
static int16_t win_q15[WIN_COUNT][WIN_N + 2u] EF_S1H;
static grain_t gr[EF_MAX_GRAINS] EF_S1;
static grain_t aud EF_S1;                 /* LISTEN's voice */
static int32_t load_now EF_FASTD;

static volatile uint8_t aud_req, aud_loop;
static uint8_t aud_on EF_FASTD;
static int32_t aud_last EF_FASTD, aud_gain EF_FASTD, duck EF_FASTD;   /* Q15, Q16, Q16 */

static const ef_source_t *volatile src_next;
static volatile uint8_t src_pending;
static const ef_source_t *src EF_FASTD;
static int32_t src_ratio;                 /* rate / EF_SR, Q16 */
static int32_t fade_gain EF_FASTD;        /* Q16 */

/* modes */
static int32_t spawn_wait, scan, walk_pos, walk_pitch, walk_v1, walk_v2, walk_size;   /* Q8 samples, Q16 */
static int32_t lfo1, lfo2_cur, lfo2_tgt, lfo2_t;   /* Q16 turns / values */
static int32_t tape_head, tape_speed = 65536, tape_stop;   /* Q16, Q16, samples */
static int tape_k, stutter_left, pulse_step, pulse_rot;
static int pulse_last = -1;
static int32_t stutter_pos, pulse_acc, step_pos[16];   /* Q16, Q8 samples, Q16 */
static int step_oct[16];
static oracle_t orc;
static int32_t env, play_gain EF_FASTD;   /* Q16 */
static uint32_t note_seq_seen, note_rr;
static int32_t tapestop EF_FASTD, sweep_ph, punch_stut_pos;   /* Q16 */
static int punch_stut_on;

/* effects (main CPU part) */
static int32_t tape_buf[TAPE_LEN * 2u] EF_S1H;
static struct {
    uint32_t wow_ph, flut_ph;
    int32_t flut_noise, flut_tgt, wow_noise, age_gain, age_timer;   /* Q15, Q24 age */
    int32_t dl8;                          /* the tape's read delay now, Q8 samples */
    int32_t ck_env, ck_d, ck_a, ck_y, ck_gl, ck_gr;   /* the crackle's click now: envelope, its fall, tone (Q31),
                                                       * its state (Q30), pan (Q31) */
    uint32_t ck_rng;
    int32_t svf[2][2], cut_smooth;        /* svf states (dsplib: sample * 1024) */
    int32_t agc_ms, agc_gain;             /* Q26 ms, Q12 agc */
} fx EF_FASTD;
/* the per-sample stages' states and values (fxk.h; fx_cf.S reads them) */
static struct fxk fk EF_FASTD;
static struct fxkp fkp EF_FASTD;

static int32_t busL[SUB] EF_S1H, busR[SUB] EF_S1H;   /* Q15 */
static int32_t fk_rp[SUB] EF_S1, fk_agv[SUB] EF_S1, fk_t[2 * SUB] EF_S1;   /* tape reads, wear, the filter's frames */
static int16_t sin_s[1025] EF_S1;         /* dsp_sin_tab in SRAM (ef_init): the wow and the flutter */
static inline int32_t sin_sram(uint32_t ph)   /* dsp_sin */
{
    uint32_t i = ph >> 22, f = (ph >> 7) & 0x7fff;
    int32_t a = sin_s[i], b = sin_s[i + 1];
    return a + (((b - a) * (int32_t)f) >> 15);
}

/* RESAMPLE */
static int16_t *rec_buf;
static uint32_t rec_cap, rec_n, rec_half;
static volatile uint8_t rec_on;
static uint8_t rec_in;                    /* the take comes from the codec's input (ef_rec_input: EF_IN_A, B, AB), not
                                           * from ef_post (0) */
static int32_t rec_acc;
static int32_t rec_x1, rec_y;             /* the input's DC blocker: the last sample, the output Q8 */
static volatile int32_t rec_pk[2];   /* the input's peaks, L and R */

/* the input into the chain (ef_in_mix): the codec's input, A, B or (A + B) / 2, mono, no DC (its own one pole at
 * ~14 Hz), added to the bus after the play gain (the gate does not close it), into the tape line too: through the
 * tape, the filter, the drive and the effect send, as the grains.  ef_rec_input (the audio task, each pass before
 * the render: kernel audio.c) writes a ring at the engine's rate; the render reads it a fixed lag behind.  The
 * render runs QBLK (4) blocks ahead of the output and renders a block whole, so the lag is at least ~5 blocks (14.5
 * ms) and the pass (2 ms) moves where in it a read lands: the lag is measured, not guessed.  After a start the
 * input stays silent for IN_MEAS while the render reads and keeps the worst slack (the frames left after a read);
 * then the read position moves so that the worst slack is IN_MARGIN, and the input fades in (10 ms).  Each IN_WIN
 * the worst slack is checked again: over IN_MARGIN + 64 (an output drop-out: the lag grew) or under IN_MARGIN / 2,
 * the read position moves again behind a 10 ms fade (in_moves).  A read without its frames (the input stopped or
 * lost frames) cuts it and starts over (in_cuts). */
#define IN_RING 1024u                     /* frames, a power of two: 46 ms */
#define IN_MARGIN 24                      /* the worst read's slack, frames: 1.1 ms */
#define IN_LAG0 384                       /* the slack a start reads with while it measures */
#define IN_MEAS (EF_SR / 4u)              /* frames: the measure after a start, 250 ms */
#define IN_WIN EF_SR                      /* frames: the check while it runs, 1 s */
#define IN_FADE ((int32_t)(32768.0 / (0.010 * EF_SR_HZ)) + 1)   /* 10 ms, Q15 a frame */
enum { IN_OFF, IN_MEASURE, IN_RUN };
static int16_t in_ring[IN_RING] EF_S1M;
static uint32_t in_w;                     /* frames written (ef_rec_input) */
static int32_t in_x1, in_y;               /* its DC blocker: the last sample, the output Q8 */
static volatile uint8_t in_ch;            /* ef_in_mix: EF_IN_OFF, EF_IN_A, EF_IN_B, EF_IN_AB: the ring fed, its lag kept */
static volatile uint8_t in_on;            /* ef_in_mix: and heard */
static uint8_t in_src = EF_IN_AB;         /* the ring's channel: in_ch's, the last one while it fades out */
static struct {
    uint32_t r;                           /* frames read */
    int32_t g;                            /* its gain now, Q15 (the fades) */
    int32_t jump;                         /* frames the read position moves when the gain is down */
    int32_t worst;                        /* the worst slack in this window */
    uint32_t t;                           /* frames read in it */
    uint32_t st;                          /* IN_OFF, IN_MEASURE, IN_RUN */
    int32_t gc;                           /* its level now, Q26 (to in_gt) */
    int32_t dgc;                          /* its dry now, Q26 (to in_dgt) */
} in EF_FASTD;
static volatile int32_t in_gt = EF_IN_UNITY;   /* the level asked (ef_in_gain) */
static volatile int32_t in_dgt;           /* the dry asked (ef_in_dry) */
static uint32_t in_dn EF_FASTD, in_dr0 EF_FASTD;   /* in_mix -> in_dry_add: the frames it read this block (0 none),
                                                    * from; their faded values in in_dblk when it faded */
static uint8_t in_dfull EF_FASTD;         /* the block at full gain: the ring's frames themselves */
static int32_t in_dblk[SUB] EF_S1M;
static volatile int32_t in_last, in_lag;  /* the last window's worst slack, the lag at the last read (frames) */
static volatile uint32_t in_cuts, in_moves;
static void in_mix(uint32_t n, uint32_t tw);
static uint32_t post_sumsq, post_n;   /* ef_post -> auto_level: what the mix measured */

static const char *const EVENT_NAME[6] = {"BLOOM", "SCATTER", "REVERSE SWELL", "OCTAVE FLICKER", "LEAP", "HUSH"};

typedef struct {
    int n;
    int8_t deg[7];
} scale_t;
static const scale_t SCALES[12] = {
    {7, {0, 2, 4, 5, 7, 9, 11}}, {7, {0, 2, 3, 5, 7, 8, 10}}, {7, {0, 2, 3, 5, 7, 9, 10}},
    {7, {0, 1, 3, 5, 7, 8, 10}}, {7, {0, 2, 4, 6, 7, 9, 11}}, {7, {0, 2, 4, 5, 7, 9, 10}},
    {5, {0, 2, 4, 7, 9}},        {5, {0, 3, 5, 7, 10}},       {5, {0, 2, 3, 7, 8}},
    {5, {0, 1, 5, 7, 10}},       {6, {0, 2, 4, 6, 8, 10}},    {6, {0, 2, 4, 7, 9, 11}},
};

const uint16_t ef_lg2_tab[65] = {
    0, 1466, 2909, 4331, 5732, 7112, 8473, 9814, 11136, 12440, 13727, 14996, 16248, 17484, 18704, 19909, 21098,
    22272, 23433, 24579, 25711, 26830, 27936, 29029, 30109, 31178, 32234, 33279, 34312, 35334, 36346, 37346,
    38336, 39316, 40286, 41246, 42196, 43137, 44068, 44990, 45904, 46809, 47705, 48593, 49472, 50344, 51207,
    52063, 52911, 53751, 54584, 55410, 56229, 57040, 57845, 58643, 59434, 60219, 60997, 61769, 62534, 63294,
    64047, 64794, 65535,
};

/* (a << sh) / b, unsigned, quotient < 2^32: long division with the
 * hardware's 32-bit divide, as many bits a step as b leaves room for (one
 * or two steps; dsp_udiv64 takes a bit a step) */
static EF_WARM uint32_t udivs(uint32_t a, int sh, uint32_t b)
{
    uint32_t q, r, t;
    int z, k;
    if (!b) return 0xffffffffu;
    if (!sh) return a / b;
    if (!(a >> (32 - sh))) return (a << sh) / b;
    if (b >> 31) return dsp_udiv64(a >> (32 - sh), a << sh, b);
    z = 0;                                /* leading zeros of b (>= 1): r < b, so r << z fits */
    t = b;
    if (t < 1u << 16) { z += 16; t <<= 16; }
    if (t < 1u << 24) { z += 8; t <<= 8; }
    if (t < 1u << 28) { z += 4; t <<= 4; }
    if (t < 1u << 30) { z += 2; t <<= 2; }
    if (t < 1u << 31) z += 1;
    q = a / b;
    r = a - q * b;
    while (sh) {
        k = sh < z ? sh : z;
        r <<= k;
        t = r / b;
        q = (q << k) + t;
        r -= t * b;
        sh -= k;
    }
    return q;
}
/* a / b, both Q16, a >= 0, b > 0 */
static EF_WARM int32_t divq(int32_t a, int32_t b)
{
    uint32_t q;
    if (a <= 0 || b <= 0) return 0;
    if ((uint32_t)a >> 15 >= (uint32_t)b) return 0x7fffffff;
    q = udivs((uint32_t)a, 16, (uint32_t)b);
    return q > 0x7fffffffu ? 0x7fffffff : (int32_t)q;
}

/* ------------------------------------------------------------------ windows */
/* the FM-1's ef_window in Q16 / Q15: x Q16 0..1 -> Q15 */
static int32_t win_perc(int32_t x)
{
    const int32_t att = F16(0.03);
    int32_t v;
    if (x < att) v = dsp_sin((uint32_t)divq(x, att) << 14);              /* sin(pi/2 x/att) */
    else v = expn(M16C(F16(5.0), divq(x - att, 65536 - att))) >> 1;
    if (x > F16(0.92))
        v = (v * ((32768 + dsp_sin(((uint32_t)divq(x - F16(0.92), F16(0.08)) << 15) + 0x40000000u)) >> 1)) >> 15;
    return v;
}

int32_t ef_window(int w, int32_t x)
{
    x = clampi(x, 0, 65536);
    switch (w) {
    default:
    case WIN_HANN:
        return (32768 - dsp_sin(((uint32_t)x << 16) + 0x40000000u)) >> 1;
    case WIN_TUKEY: {
        const int32_t a = F16(0.3);
        if (x < a / 2) return (32768 - dsp_sin(((uint32_t)divq(x, a) << 16) + 0x40000000u)) >> 1;
        if (x > 65536 - a / 2) return (32768 - dsp_sin(((uint32_t)divq(65536 - x, a) << 16) + 0x40000000u)) >> 1;
        return 32767;
    }
    case WIN_PERC:
        return win_perc(x);
    case WIN_SWELL:
        return win_perc(65536 - x);
    case WIN_GAUSS: {
        int32_t d = divq(absi(x - 32768), F16(0.16)), g = expn(M16C(32768, M16C(d, d)));
        const int32_t e = F16(0.00752);
        return clampi(divq(g - e > 0 ? g - e : 0, 65536 - e) >> 1, 0, 32767);
    }
    }
}

/* ------------------------------------------------------------------ init */
static void fx_reset(void)
{
    memset(&fx, 0, sizeof fx);
    memset(&fk, 0, sizeof fk);
    memset(&fkp, 0, sizeof fkp);
    fkp.lim = 1 << 24;
    fx.agc_gain = 4096;
    fkp.agc = 4096 << 8;
    fx.age_gain = 1 << 24;
    fx.dl8 = TAPE_D8;
    fx.cut_smooth = 65536;
    fk.hrng = 0x2545F491u;
}

static void clear_lines(void)
{
    memset(tape_buf, 0, sizeof tape_buf);
}

void ef_reset_time(void)
{
    int i;
    scan = 0;
    tape_head = 0;
    tape_speed = 65536;
    tape_stop = 0;
    walk_pos = walk_pitch = walk_v1 = walk_v2 = walk_size = 0;
    for (i = 0; i < 16; i++) {
        step_pos[i] = rnd16();
        step_oct[i] = 0;
    }
    orc.timer = 0;
    orc.nchord = 1;
    orc.chord[0] = 0;
}

void ef_init(void)
{
    uint32_t w, i;
    ef_levels_t lv;
    ef_levels(&lv);                       /* (LOG=1: its peaks in SRAM1, not cleared at boot) */
    memset(gr, 0, sizeof gr);
    memset(&aud, 0, sizeof aud);
    memset(busL, 0, sizeof busL);
    memset(busR, 0, sizeof busR);
    memcpy(sin_s, dsp_sin_tab, sizeof sin_s);
    for (w = 0; w < WIN_COUNT; w++) {
        for (i = 0; i <= WIN_N; i++)
            win_q15[w][i] = (int16_t)ef_window((int)w, (int32_t)(i << 8));
        win_q15[w][WIN_N + 1u] = 0;
    }
    for (i = 0; i < EF_MAX_GRAINS; i++) {
        gr[i].on = 0;
        gr[i].blk = -1;
    }
    ctl.max_grains = 16;
    ctl.shed = 0;
    fx_reset();
    clear_lines();
    ef_reset_time();
    for (i = 0; i < P_COUNT; i++)
        sm[i] = ctl.p[i];
    fade_gain = 65536;
    play_gain = 0;
    env = 0;
    rec_on = 0;
    memset(in_ring, 0, sizeof in_ring);
    in.st = IN_OFF;
    in.g = 0;
    in.gc = in_gt;
    in.dgc = in_dgt;
}

ef_ctl_t *ef_ctl(void) { return &ctl; }
const ef_meter_t *ef_meter(void) { return &meter; }
void ef_meter_peak_reset(void) { meter.peak = 0; meter.limiting = 0; }

void ef_set_source(const ef_source_t *s)
{
    src_next = s;
    src_pending = 1;
}
int ef_source_idle(void) { return !src_pending; }
const ef_source_t *ef_source_now(void) { return src; }

void ef_panic(void)
{
    uint32_t i;
    for (i = 0; i < EF_MAX_GRAINS; i++)
        gr[i].on = 0;
    clear_lines();
    fx_reset();
    env = 0;
    play_gain = 0;
    aud_on = 0;
    aud_req = 0;
    aud_gain = duck = 0;
}

/* ------------------------------------------------------------------ the source */
/* block b (256 samples) + the next one's first sample into the grain's
 * cache: long-word copies from the SDRAM (the PCM is 16-byte aligned) */
static inline __attribute__((always_inline)) void grain_load(grain_t *g, uint32_t b)
{
    const ef_source_t *s = src;
    uint32_t first = b * BLK, n = s->frames - first, k;
    uint32_t *d = (uint32_t *)g->cache;
    const uint32_t *p = (const uint32_t *)(s->pcm + first);
    if (n > BLK && !((uint32_t)p & 15u)) {  /* on a line (the pool's sources: 16-aligned, blocks of 512 B): movem
                                          * bursts, 32 lines ~1,300 cycles against ~3,100 a long at a time
                                          * (OPTIMIZATIONS.md: 36 cycles 4 longs, 24 one) */
        cf_lines(d, p, BLK * 2u / 16u);
        g->cache[BLK] = s->pcm[first + BLK];
    } else if (n > BLK) {
        for (k = 0; k < BLK / 2; k += 8) {
            uint32_t a0 = p[k], a1 = p[k + 1], a2 = p[k + 2], a3 = p[k + 3];
            uint32_t a4 = p[k + 4], a5 = p[k + 5], a6 = p[k + 6], a7 = p[k + 7];
            d[k] = a0; d[k + 1] = a1; d[k + 2] = a2; d[k + 3] = a3;
            d[k + 4] = a4; d[k + 5] = a5; d[k + 6] = a6; d[k + 7] = a7;
        }
        g->cache[BLK] = s->pcm[first + BLK];
    } else {                              /* the last block: up to the sample's end, its last sample after */
        for (k = 0; k < n; k++)
            g->cache[k] = s->pcm[first + k];
        for (; k <= BLK; k++)
            g->cache[k] = s->pcm[s->frames - 1u];
    }
    g->blk = (int32_t)b;
}

/* ------------------------------------------------------------------ DRIFT ORACLE */
static int scale_semi(const scale_t *sc, int deg)
{
    int oct = deg >= 0 ? deg / sc->n : -((-deg + sc->n - 1) / sc->n);
    return sc->deg[deg - oct * sc->n] + 12 * oct;
}

static void oracle_event(int k)
{
    const char *s = EVENT_NAME[k];
    int i;
    for (i = 0; i < 15 && s[i]; i++)
        meter.oracle_name[i] = s[i];
    meter.oracle_name[i] = 0;
    meter.oracle_event++;
}

static inline int32_t tick_down(int32_t t, int32_t dt) { return t > dt ? t - dt : 0; }

static void oracle_update(uint32_t m)
{
    oracle_t *o = &orc;
    int32_t dt = (int32_t)DT16(m);
    int32_t glide = sm[P_OR_GLIDE], tc = F16(0.05) + M16(M16(glide, glide), F16(4.0));
    o->on = sm[P_OR_ON] > 32768;
    o->glide_cur += M16((o->on ? o->glide_target : 0) - o->glide_cur, 65536 - expn(divq(dt, tc)));
    o->bloom = tick_down(o->bloom, dt);
    o->scatter_burst = tick_down(o->scatter_burst, dt);
    o->rev_swell = tick_down(o->rev_swell, dt);
    o->octave_flick = tick_down(o->octave_flick, dt);
    o->hush = tick_down(o->hush, dt);
    if (!o->on || sm[P_OR_HOLD] > 32768 || ctl.freeze)
        return;
    {
        int si = clampi(sm[P_OR_SCALE] >> 16, 0, 11), drone = sm[P_OR_DRONE] > 32768;
        int range = sm[P_OR_RANGE] >> 16, d;
        const scale_t *sc = &SCALES[si];
        int32_t act = sm[P_OR_ACTIVITY], amb = sm[P_OR_AMBIG];
        uint32_t p32;
        o->timer -= dt;
        if (si != o->last_scale || drone != o->last_drone) {
            o->timer = 0;
            o->last_scale = si;
            o->last_drone = drone;
        }
        if (o->timer <= 0) {
            int32_t w[7], tot = 0, r, mean, ex = 65536 - M16(amb, F16(0.85));
            int pick = 0, oct = 0, b, third;
            for (d = 0; d < sc->n; d++) {
                int semi = sc->deg[d];
                int32_t base = semi == 0 ? F16(4.0) : semi == 7 ? F16(3.0) : (semi == 3 || semi == 4) ? F16(2.2)
                             : semi == 5 ? F16(1.6) : F16(1.0);
                if (drone)
                    base = semi == 0 ? F16(6.0) : (semi == 7 || semi == 5) ? F16(2.5) : F16(0.15);
                w[d] = powq(base, ex);
                if (d == o->bass_deg)
                    w[d] >>= 1;
                tot += w[d];
            }
            r = M16(rnd16(), tot);
            for (d = 0; d < sc->n; d++) {
                r -= w[d];
                if (r <= 0) {
                    pick = d;
                    break;
                }
            }
            o->bass_deg = pick;
            if (range > 0 && rnd16() < F16(0.25) * range)
                oct = rnd16() < F16(0.6) ? 0 : 1;
            if (range > 1 && rnd16() < F16(0.15))
                oct = -1;
            o->glide_target = (scale_semi(sc, pick) + 12 * oct) << 16;
            b = scale_semi(sc, pick);
            o->nchord = 0;
            o->chord[o->nchord++] = 0;
            if (drone) {
                o->chord[o->nchord++] = 7;
                o->chord[o->nchord++] = 12;
            } else {
                third = scale_semi(sc, pick + 2) - b;
                if (rnd16() < M16(amb, F16(0.4)))
                    third = scale_semi(sc, pick + (rnd16() < 32768 ? 1 : 3)) - b;
                o->chord[o->nchord++] = third;
                o->chord[o->nchord++] = scale_semi(sc, pick + 4) - b;
                if (amb > 32768 && rnd16() < amb - F16(0.4))
                    o->chord[o->nchord++] = scale_semi(sc, pick + 6) - b;
            }
            meter.oracle_note = (int8_t)(scale_semi(sc, pick) + (sm[P_OR_ROOT] >> 16));
            mean = M16(F16(14.0) + M16(F16(1.2) - F16(14.0), act), drone ? F16(3.0) : 65536);
            o->timer = M16(mean, F16(0.5) + rnd16());
            meter.oracle_moves++;
        }
        /* a chance event: act^1.5 * 0.35 / s (drone 0.3 x), as a probability over m samples, Q32 */
        p32 = (uint32_t)smule(powq(act, F16(1.5)) * (int32_t)m, (drone ? 10226 : 34087) * SRX, 16);
        if (act > 0 && xs(&rng_s) < p32) {
            int k = (int)((uint32_t)rnd16() * 6u >> 16);
            if (k > 5)
                k = 5;
            switch (k) {
            case 0: o->bloom = F16(2.0) + M16(F16(2.0), rnd16()); break;
            case 1: o->scatter_burst = F16(1.5); break;
            case 2: o->rev_swell = F16(2.0); break;
            case 3: o->octave_flick = F16(1.5); break;
            case 4: scan += (rnd16() - 32768) >> 1; break;
            default: o->hush = F16(2.0); break;
            }
            oracle_event(k);
        }
    }
}

static int32_t oracle_grain_note(void)   /* semitones, Q16 */
{
    oracle_t *o = &orc;
    int32_t n;
    int idx, range;
    if (!o->on)
        return 0;
    n = (sm[P_OR_ROOT] & ~0xffff) + o->glide_cur;
    idx = rnd16() < F16(0.4) ? 0 : 1 + (int)(((uint32_t)rnd16() * (uint32_t)(o->nchord - 1)) >> 16);
    if (idx > o->nchord - 1)
        idx = o->nchord - 1;
    n += o->chord[idx] << 16;
    range = sm[P_OR_RANGE] >> 16;
    if (range > 0 && rnd16() < F16(0.2) * range)
        n += 12 << 16;
    if (sm[P_OR_DRONE] > 32768 && rnd16() < F16(0.2))
        n -= 12 << 16;
    if (rnd16() < M16(sm[P_OR_AMBIG], F16(0.12)))
        n += rnd16() < 32768 ? -65536 : 65536;
    if (o->octave_flick > 0 && rnd16() < F16(0.4))
        n += 12 << 16;
    return n;
}

/* ------------------------------------------------------------------ mode controls */
static inline int punch(int k) { return (ctl.punch >> k) & 1u; }
static inline int frozen(void) { return ctl.freeze || punch(PUNCH_FREEZE); }

static void euclid(int k, int n, int rot, uint16_t *pat)
{
    int i;
    *pat = 0;
    if (k <= 0)
        return;
    for (i = 0; i < n; i++)
        if (((i * k) % n) < k)
            *pat |= (uint16_t)(1u << ((i + rot) % n));
}

static int32_t region_seconds(void)     /* Q16 */
{
    int32_t a = mini(sm[P_START], sm[P_END]), b = maxi(sm[P_START], sm[P_END]);
    return src ? smule(b - a, (int32_t)udivs(src->frames, 16, src->rate), 16) : 65536;
}

static void compute_ctl(ctl_t *c, uint32_t m)
{
    int32_t *s = sm;
    int mode = s[P_MODE] >> 16;
    int32_t T = s[P_TEXTURE], S = s[P_SCATTER], D = s[P_DRIFT], M = s[P_MOTION], W = s[P_WIDTH];
    int32_t size_mul = ex2(s[P_SIZE_MUL]), dens_mul = ex2(s[P_DENS_MUL]);
    int32_t lfo, pos, wander, cc, dt = (int32_t)DT16(m);
    oracle_t *o = &orc;
    int wsel;

    if (!frozen()) {
        int32_t wr;
        lfo1 += M16(dt, F16(0.03) + M16(F16(0.3), M));
        if (lfo1 > 65536)
            lfo1 -= 65536;
        lfo2_t += M16(dt, F16(0.1) + M16(F16(1.5), M));
        if (lfo2_t >= 65536) {
            lfo2_t -= 65536;
            lfo2_tgt = rndb();
        }
        lfo2_cur += M16(lfo2_tgt - lfo2_cur, mini(65536, M16(dt, F16(0.5) + M16(F16(3.0), M))));
        wr = M16(mode == MODE_DRIFT ? F16(0.25) + M16(F16(1.2), M) : F16(0.08) + M16(F16(0.4), M), dt);
        walk_v1 += M16(rndb(), wr * 2) - M16(walk_v1, wr * 2);
        walk_pos = clampi(walk_pos + M16(walk_v1, wr * 4) - M16(walk_pos, M16(wr, F16(0.3))), -65536, 65536);
        walk_v2 += M16(rndb(), wr * 2) - M16(walk_v2, wr * 2);
        walk_pitch = clampi(walk_pitch + M16(walk_v2, wr * 4) - M16(walk_pitch, M16(wr, F16(0.3))), -65536, 65536);
        walk_size += M16(rndb() - walk_size, M16(dt, F16(0.3)));
        if (src) {
            scan += divq(absi(M16(s[P_SCAN], dt)), maxi(F16(0.05), absi(region_seconds()))) * (s[P_SCAN] < 0 ? -1 : 1);
            scan &= 0xffff;
        }
    }
    lfo = sin_turns(lfo1) << 1;           /* Q16 */
    pos = s[P_POSITION];

    c->jitter = F16(0.5);
    c->pitch_rand = s[P_PITCH_RAND] + F16(0.08) + M16(D, F16(0.3));
    c->rev_prob = s[P_REVERSE];
    c->pan_spread = W;
    c->amp = 65536;
    c->tone = s[P_GRAIN_TONE];
    c->tone_rand = 0;
    c->win = WIN_HANN;
    c->clocked = 0;
    c->tape = 0;
    c->tape_speed = 65536;
    wander = M16(M16(D, F16(0.3)), walk_pos);

    switch (mode) {
    default:
    case MODE_CLOUD:
        c->size = M16(F16(0.12), powb(L2_12_5, T));
        c->density = M16(divq(F16(4.0) + M16(F16(8.0), T), c->size), 65536 + M16(M16(F16(0.4), M), lfo2_cur));
        c->jitter = F16(0.4) + M16(F16(0.6), S);
        c->center = pos + M16(M16(F16(0.15), M), lfo) + wander;
        c->scatter = F16(0.03) + M16(F16(0.6), powq(S, F16(1.3)));
        c->rev_prob += M16(S, F16(0.1));
        break;
    case MODE_DUST:
        c->size = M16(F16(0.02), powb(L2_10, T));
        c->density = M16(F16(6.0) + M16(F16(24.0), 65536 - T / 2), F16(0.5) + S);
        c->jitter = F16(0.7) + M16(F16(0.3), S);
        c->center = pos + M16(M16(F16(0.1), M), lfo) + wander;
        c->scatter = F16(0.1) + M16(F16(0.85), S);
        c->rev_prob += F16(0.2) + M16(F16(0.3), S);
        c->win = WIN_GAUSS;
        c->amp = F16(0.85);
        c->tone = clampi(s[P_GRAIN_TONE] + F16(0.25), -65536, 65536);
        c->tone_rand = F16(0.3);
        c->pan_spread = mini(65536, M16(W, F16(1.3)));
        break;
    case MODE_TAPE: {
        int32_t target = M16(semis(s[P_PITCH]), 65536 - M16(F16(0.7), powq(T, F16(1.2))));
        target = M16(target, 65536 + M16(M16(F16(0.03), M), lfo2_cur) + M16(M16(F16(0.02), D), walk_pitch));
        if (!frozen() && tape_stop <= 0 && xs(&rng_s) < (uint32_t)smule(M, (int32_t)m * 1948 * SRX, 16))
            tape_stop = TSTOP;            /* 1.6 s */
        if (tape_stop > 0) {
            int32_t ph;
            tape_stop -= (int32_t)m;
            ph = TSTOP - tape_stop;
            target = M16(target, ph < TSTOP / 2 ? divq((TSTOP / 2 - ph) << 4, (TSTOP / 2) << 4) : divq((ph - TSTOP / 2) << 4, (TSTOP / 2) << 4));
            target = maxi(target, F16(0.02));
        }
        tape_speed += M16(target - tape_speed, mini(65536, M16(dt, F16(6.0))));
        c->tape = 1;
        c->tape_speed = tape_speed;
        c->size = M16(F16(0.18), 65536 + T);
        c->density = divq(F16(4.0), c->size);
        c->jitter = F16(0.15);
        c->center = tape_head;
        c->scatter = F16(0.002) + M16(S, F16(0.03));
        c->pitch_rand = s[P_PITCH_RAND];
        c->pan_spread = M16(W, F16(0.8));
        break;
    }
    case MODE_BLOOM:
        c->size = M16(F16(0.6), powb(L2_4_167, T));
        c->density = M16(divq(F16(3.0) + M16(F16(3.0), T), c->size), 65536 + M16(M16(F16(0.5), M), lfo2_cur));
        c->jitter = F16(0.9);
        c->center = pos + M16(M16(F16(0.2), M), lfo) + wander;
        c->scatter = F16(0.08) + M16(F16(0.5), S);
        c->rev_prob += F16(0.25);
        c->tone = clampi(s[P_GRAIN_TONE] + F16(0.15), -65536, 65536);
        c->tone_rand = F16(0.25);
        c->win = rnd16() < 32768 ? WIN_HANN : WIN_GAUSS;
        c->amp = F16(0.95);
        break;
    case MODE_PULSE:
        c->clocked = 1;
        c->size = M16(F16(0.06), powb(L2_20, T));
        c->density = 0;
        c->center = pos + wander;
        c->scatter = S;
        c->win = T > F16(0.6) ? WIN_HANN : WIN_PERC;
        c->jitter = 0;
        break;
    case MODE_DRIFT:
        c->size = M16(M16(F16(0.1), powb(L2_12, T)), 65536 + walk_size / 2);
        c->density = divq(M16(F16(2.0) + M16(F16(4.0), T), 65536 + lfo / 2), c->size);
        c->jitter = F16(0.8);
        c->center = pos + M16(walk_pos, F16(0.1) + M16(F16(0.5), S));
        c->scatter = F16(0.03) + M16(F16(0.3), S);
        c->pitch_rand = s[P_PITCH_RAND] + D / 2;
        c->rev_prob += F16(0.15);
        c->win = WIN_GAUSS;
        break;
    }
    c->size = M16(c->size, size_mul);
    c->density = M16(c->density, dens_mul);
    if (o->on) {
        if (o->bloom > 0)
            c->density = M16(c->density, F16(2.5));
        if (o->hush > 0)
            c->density = M16(c->density, F16(0.3));
        if (o->scatter_burst > 0)
            c->scatter = mini(65536, c->scatter + F16(0.4));
        if (o->rev_swell > 0)
            c->rev_prob += F16(0.6);
        c->jitter = mini(65536, c->jitter + M16(s[P_OR_ACTIVITY], F16(0.3)));
    }
    if (punch(PUNCH_BLOOM)) {
        c->density = M16(c->density, F16(2.5));
        c->size = M16(c->size, F16(1.5));
    }
    if (punch(PUNCH_HUSH))
        c->density = 0;
    if (punch(PUNCH_REVERSE))
        c->rev_prob = 65536;
    if (punch(PUNCH_STUTTER)) {
        if (!punch_stut_on)
            punch_stut_pos = c->center;
        punch_stut_on = 1;
        c->center = punch_stut_pos;
        c->scatter = 0;
        c->size = mini(c->size, F16(0.09));
        c->density = maxi(c->density, F16(24.0));
        c->jitter = 0;
    } else
        punch_stut_on = 0;
    wsel = s[P_WINDOW] >> 16;
    if (wsel > 0)
        c->win = wsel - 1;
    c->rev_prob = clampi(c->rev_prob, 0, 65536);
    c->size = clampi(c->size, F16(0.004), F16(2.5));
    c->density = clampi(c->density, 0, F16(400.0));
    c->scatter = clampi(c->scatter, 0, 65536);
    if (!c->tape) {
        cc = c->center + scan;
        c->center = cc & 0xffff;
    }
}

/* ------------------------------------------------------------------ grains */
static int8_t held_note[EF_MAX_NOTES];
static uint8_t held_vel[EF_MAX_NOTES];
static uint32_t held_n;

static void notes_track(void)
{
    uint32_t n = ctl.nnotes, k;
    if (!n)
        return;
    if (n > EF_MAX_NOTES)
        n = EF_MAX_NOTES;
    for (k = 0; k < n; k++) {
        held_note[k] = ctl.note[k];
        held_vel[k] = ctl.vel[k];
    }
    held_n = n;
}

static int notes_sound(void) { return ctl.nnotes || (!ctl.play && held_n); }

static int32_t note_pitch(int32_t *amp)
{
    uint32_t k;
    int32_t velo = sm[P_VELO];
    if (!held_n)
        return 0;
    k = note_rr++ % held_n;
    *amp = M16(*amp, 65536 - velo + M16(velo, (int32_t)held_vel[k] * 516));   /* vel / 127 */
    return (int32_t)held_note[k] << 16;
}

static uint32_t grain_cap(void)
{
    uint32_t cap = ctl.max_grains, shed = ctl.shed;
    if (cap > EF_MAX_GRAINS)
        cap = EF_MAX_GRAINS;
    cap = shed < cap ? cap - shed : 0;
    return cap < 4u ? 4u : cap;
}

/* pos_override: Q16 place in the region, < 0 none; extra_pitch, semitones Q16 */
static void spawn(const ctl_t *c, uint32_t offset, int32_t amp_scale, int32_t extra_pitch, int32_t pos_override)
{
    grain_t *g = 0;
    uint32_t i, active = 0, cap = grain_cap();
    int32_t frames, ra, rb, rs, re, rlen, size, pitch, harm = 0, step, span, center, cpos, start, pan, overlap, amp, tone;
    int32_t len;
    int head = 0, rev;
    if (!src || src->frames < 512u)
        return;
    for (i = 0; i < EF_MAX_GRAINS; i++) {
        if (gr[i].on)
            active++;
        else if (!g)
            g = &gr[i];
    }
    if (!g || active >= cap)
        return;
    frames = (int32_t)src->frames;
    ra = mini(sm[P_START], sm[P_END]);
    rb = maxi(sm[P_START], sm[P_END]);
    rs = M16(ra, frames);
    re = M16(rb, frames);
    if (re - rs < 512) {
        re = mini(frames - 1, rs + 512);
        rs = maxi(0, re - 512);
    }
    re = mini(re, frames - 2);
    rlen = re - rs;
    if (rlen < 64)
        return;

    size = M16(c->size, 65536 + M16(rndb(), M16(sm[P_SIZE_RAND], c->tape ? F16(0.21) : F16(0.7))));
    len = M16(maxi(size, F16(0.003)), (int32_t)EF_SR);
    pitch = sm[P_PITCH];
    if (notes_sound())
        pitch += note_pitch(&amp_scale);
    else
        pitch += oracle_grain_note();
    if (punch(PUNCH_OCT_UP))
        pitch += 12 << 16;
    if (punch(PUNCH_OCT_DOWN))
        pitch -= 12 << 16;
    pitch -= M16(F16(36.0), M16(tapestop, tapestop));
    if (rnd16() < M16(sm[P_HARMONY], F16(0.65))) {
        static const int8_t IV[8] = {12, 12, -12, 7, 19, 24, -5, 7};
        harm = IV[xs(&rng_s) & 7u] << 16;
        amp_scale = M16(amp_scale, F16(0.7));
    }
    if (c->tape) {
        static const int32_t HR[3] = {F16(1.0), F16(0.5), F16(2.0)}, HA[3] = {F16(1.0), F16(0.8), F16(0.4)};
        head = tape_k;
        tape_k = (tape_k + 1) % 3;
        step = M16(M16(c->tape_speed, HR[head]), semis(harm + (pitch - sm[P_PITCH])));
        amp_scale = M16(amp_scale, HA[head]);
    } else {
        int32_t st = pitch + harm + extra_pitch + M16(rndb(), c->pitch_rand) + 2 * M16(walk_pitch, sm[P_DRIFT]);
        st = clampi(st, -(48 << 16), 36 << 16);
        step = semis(st);
    }
    step = M16(step, src_ratio);
    step = clampi(step, STEP_MIN, STEP_MAX);
    if (load_now + 65536 + step > LOAD_MAX)
        return;
    if (len < 64)
        len = 64;
    span = M16(len, step);
    if (span > M16(rlen, F16(0.98))) {
        len = divq(M16(rlen, F16(0.98)), step);
        span = M16(len, step);
    }
    if (len < 32)
        return;
    rev = rnd16() < c->rev_prob;
    center = pos_override >= 0 ? pos_override : c->center + M16(rndb(), c->scatter / 2);
    if (c->tape)
        center = c->center + head * 21845 + M16(rndb(), c->scatter);
    center &= 0xffff;
    cpos = rs + M16(center, rlen);
    if (!rev)
        start = clampi(cpos - span / 2, rs, re - span);
    else
        start = clampi(cpos + span / 2, rs + span, re - 1);
    g->pos = (uint32_t)maxi(start, 0) << Q;
    g->inc = (uint32_t)step >> 4;
    g->rev = (uint8_t)rev;
    g->len = (uint32_t)len;
    g->age = 0;
    g->delay = offset;
    g->win = (uint8_t)(c->win < 0 ? 0 : c->win >= WIN_COUNT ? WIN_COUNT - 1 : c->win);
    g->wph = 0;
    g->wstep = (WIN_N << 16) / (uint32_t)len;
    /* (the cache kept: the same source's block, others may read it) */
    g->load = 65536 + step;
    pan = 32768 + M16(rndb(), M16(F16(0.5), c->pan_spread));
    if (c->tape)
        pan = clampi(32768 + M16(head == 1 ? -F16(0.35) : head == 2 ? F16(0.35) : 0, c->pan_spread) +
                     M16(rndb(), F16(0.1)), 0, 65536);
    pan = clampi(pan, 0, 65536);
    overlap = maxi(65536, M16(c->density, c->size));
    amp = M16(M16(c->amp, amp_scale), F16(0.75));
    amp = divq(amp, sqrtq(overlap));
    g->gl = clampi(M16(M16(amp, sqrtq(65536 - pan)), F16(1.41421)), 0, F16(1.9)) >> 2;
    g->gr = clampi(M16(M16(amp, sqrtq(pan)), F16(1.41421)), 0, F16(1.9)) >> 2;
    tone = clampi(c->tone + M16(rndb(), c->tone_rand), -65536, 65536);
    if (absi(tone) < F16(0.02)) {
        g->tone = 0;
    } else if (tone < 0) {
        g->tone = 1;
        g->tone_a = onepole(mini(M16(18000, powb(L2_0_02, -tone)), 20000), (int32_t)EF_SR) >> 2;
    } else {
        g->tone = 2;
        g->tone_a = onepole(M16(150, powb(L2_30, tone)), (int32_t)EF_SR) >> 2;
    }
    g->z = 0;
    g->on = 1;
    load_now += g->load;
}

static struct grun gp EF_FASTD;           /* SRAM: the asm reads ta from it */

#if defined(__mcoldfire__) && !defined(EF_GRAIN_C)
void ef_grain_none(struct grun *r);
void ef_grain_lp(struct grun *r);
void ef_grain_hp(struct grun *r);
void ef_grain_none_e(struct grun *r);           /* grain_emac.S: the EMAC (in use: EF_EMAC) */
void ef_grain_lp_e(struct grun *r);
void ef_grain_hp_e(struct grun *r);
#else
static void ef_grain_none(struct grun *r) { grain_run_c(r, 0); }
static void ef_grain_lp(struct grun *r) { grain_run_c(r, 1); }
static void ef_grain_hp(struct grun *r) { grain_run_c(r, 2); }
#endif
#if defined(__mcoldfire__) && !defined(EF_GRAIN_C) && !defined(EF_BENCH)
/* the EMAC loops on the unit, with no choice: they gave the C models' words on the chip (OPTIMIZATIONS.md §2c; CHECK=1
 * builds check them at boot, ef_emac_check).  EF_BENCH (tools/bench): the integer loops, as qemu can run them */
#define EF_EMAC 1
static void (*grain_run[3])(struct grun *) EF_FASTD = { ef_grain_none_e, ef_grain_lp_e, ef_grain_hp_e };
#else
static void (*grain_run[3])(struct grun *) EF_FASTD = { ef_grain_none, ef_grain_lp, ef_grain_hp };
#endif

/* window x pan at window phase wph: Q14 (as gl / gr) */
static inline __attribute__((always_inline)) int32_t win_at(const int16_t *w, uint32_t wph)
{
    uint32_t wi = wph >> 16, wf = (wph >> 8) & 255u;
    return w[wi] + ((((int32_t)w[wi + 1u] - w[wi]) * (int32_t)wf) >> 8);
}

/* the window and the pan as ramps over 2^chs samples: 8, 16 or 32, at
 * least 32 points over the grain (the FM-1's table has 256) */
#define CHS(len) ((len) >= 1024u ? 5u : (len) >= 256u ? 4u : 3u)

/* every grain into L / R (added, Q15); -> their load.  SRAM0, -O2.  As the
 * FM-1's integer loop (8-bit fraction interpolation, the colour filter),
 * the window x pan gains ramped linearly over 8 samples (the FM-1
 * interpolates its 256-point window each sample: the same curve, as a
 * polyline of len / 8 points).  Each run stays inside the cached block:
 * grain_cf.S's loop keeps every value in registers.  The caches are
 * shared: a block another grain holds is read from its cache (each
 * copy from the SDRAM costs ~25 us: grains of one cloud read the same
 * blocks). */
static EF_HOT int32_t render_grains(uint32_t n, int32_t *bL, int32_t *bR)
{
    uint32_t k, last;
    int32_t load = 0;
    const ef_source_t *s = src;
    if (!s || s->frames < 2u)
        return 0;
    last = s->frames - 1u;
    for (k = 0; k < EF_MAX_GRAINS; k++) {
        grain_t *g = &gr[k];
        const int16_t *w;
        uint32_t i, left, chs;
        if (!g->on)
            continue;
        w = win_q15[g->win];
        chs = CHS(g->len);
        i = g->delay;
        g->delay = 0;
        left = g->len - g->age;
        if (left > n - i)
            left = n - i;
        while (left) {
            uint32_t pos = g->pos, idx = pos >> Q, b = idx >> 8, m = left < (1u << chs) ? left : 1u << chs, inc = g->inc, base, p, wph = g->wph;
            int32_t w0, w1, gl, gr_, dgl, dgr, *L = bL + i, *R = bR + i;
            const int16_t *c;
            if (idx >= last) {            /* never past the sample (a position that wrapped below 0 lands here too) */
                g->age = g->len;
                break;
            }
            if ((int32_t)b == g->blk)     /* the block: in its own cache, in another grain's, else copied */
                c = g->cache;
            else if (gr[g->cj].blk == (int32_t)b)
                c = gr[g->cj].cache;
            else {
                uint32_t j;
                for (j = 0; j < EF_MAX_GRAINS && gr[j].blk != (int32_t)b; j++)
                    ;
                if (j < EF_MAX_GRAINS) {
                    g->cj = j;
                    c = gr[j].cache;
                } else {
                    grain_load(g, b);
                    meter.loads++;
                    c = g->cache;
                }
            }
            base = b << (8u + Q);
            p = pos - base;               /* Q12 inside the block: 0 .. 256 */
            /* the chunk stays in this block (its last sample reads c[j + 1] <= c[256]) */
            if (!g->rev) {                /* (a divide only at the block's end) */
                if (p + (m - 1u) * inc >= BLK << Q)
                    m = ((BLK << Q) - 1u - p) / inc + 1u;
            } else if ((m - 1u) * inc > p)
                m = p / inc + 1u;
            w0 = win_at(w, wph);
            wph += g->wstep * m;
            w1 = win_at(w, wph);
            g->wph = wph;
            gl = (w0 * g->gl) >> 15;      /* Q14 */
            gr_ = (w0 * g->gr) >> 15;
            dgl = ((w1 * g->gl) >> 15) - gl;
            dgr = ((w1 * g->gr) >> 15) - gr_;
            if (m == 1u << chs) {
                dgl >>= chs;
                dgr >>= chs;
            } else {
                dgl /= (int32_t)m;
                dgr /= (int32_t)m;
            }
            g->age += m;
            i += m;
            left -= m;
            gp.c = c;
            gp.L = L;
            gp.R = R;
            gp.p = p << 4;                /* Q16 inside the block */
            gp.inc = g->rev ? -(int32_t)(inc << 4) : (int32_t)(inc << 4);
            gp.gl = gl;
            gp.gr = gr_;
            gp.dgl = dgl;
            gp.dgr = dgr;
            gp.m = m;
            gp.z = g->z;
            gp.ta = g->tone_a;
            grain_run[g->tone](&gp);
            g->z = gp.z;
            p = (uint32_t)((int32_t)gp.p >> 4);
            g->pos = base + p;
        }
        if (g->age >= g->len)
            g->on = 0;
        else
            load += g->load;
    }
    return load;
}

static void schedule(const ctl_t *c, uint32_t n)
{
    uint32_t i;
    notes_track();
    if (ctl.play && !ctl.nnotes)
        held_n = 0;                       /* the drone again at its own pitch */
    if (!src || (env <= 33 && !ctl.play && !ctl.nnotes))
        return;
    if (ctl.note_seq != note_seq_seen) {  /* a new key: two grains at once, so the key answers */
        note_seq_seen = ctl.note_seq;
        if (!c->clocked && ctl.nnotes) {
            spawn(c, 0, 65536, 0, -1);
            spawn(c, 0, F16(0.8), 0, -1);
        }
    }
    if (c->clocked) {
        int32_t bpm = F16(30.0) + M16(F16(90.0), sm[P_MOTION]);
        int32_t step_q8 = (int32_t)udivs(EF_SR * 15u, 24, (uint32_t)bpm);   /* sr * 15 / bpm, Q8 */
        int k = clampi((F16(5.5) + M16(sm[P_DENS_MUL], F16(2.5))) >> 16, 1, 16);
        uint16_t pat;
        if (orc.on && orc.bloom > 0)
            k = k + 3 > 16 ? 16 : k + 3;
        if (punch(PUNCH_BLOOM))
            k = k + 4 > 16 ? 16 : k + 4;
        euclid(k, 16, pulse_rot, &pat);
        meter.pulse_pat = pat;
        if (punch(PUNCH_HUSH))
            pat = 0;
        for (i = 0; i < n; i++) {
            /* (the frames without a step at once: pulse_acc is in the SDRAM) */
            if (pulse_acc > (int32_t)(256u * (n - i))) {
                pulse_acc -= (int32_t)(256u * (n - i));
                break;
            }
            if (pulse_acc > 256) {
                uint32_t k = ((uint32_t)pulse_acc - 1u) >> 8;
                i += k;
                pulse_acc -= (int32_t)(k << 8);
            }
            pulse_acc -= 256;
            if (pulse_acc <= 0) {
                int st = pulse_step;
                int32_t sw = M16(F16(0.08), sm[P_DRIFT]);
                pulse_last = st;
                pulse_acc += M16(step_q8, 65536 + ((pulse_step & 1) ? sw : -sw));
                pulse_step = (pulse_step + 1) & 15;
                meter.pulse_step = (uint8_t)st;
                if (st == 0 && !frozen() && rnd16() < M16(sm[P_MOTION], F16(0.35))) {
                    int j = (rnd16() >> 12) & 15;
                    step_pos[j] = rnd16();
                    step_oct[j] = rnd16() < M16(sm[P_DRIFT], F16(0.5)) ? (rnd16() < 32768 ? 12 : 7) : 0;
                    if (rnd16() < M16(sm[P_MOTION], F16(0.3)))
                        pulse_rot = (pulse_rot + 1) & 15;
                }
                if ((pat >> st) & 1u) {
                    int32_t p = c->center + M16(step_pos[st] - 32768, c->scatter);
                    spawn(c, i, (st % 4 == 0) ? F16(1.1) : F16(0.77), step_oct[st] << 16, p & 0xffff);
                }
            }
        }
        return;
    }
    if (c->density < 200)                 /* (under 0.003 grains a second) */
        return;
    {
        uint32_t mq = udivs(EF_SR * 256u, 16, (uint32_t)c->density);   /* sr * 256 / density: Q8 samples */
        int32_t mean = mq > 0x3fffffffu ? 0x3fffffff : (int32_t)mq;
        int mode = sm[P_MODE] >> 16;
        for (i = 0; i < n; i++) {
            /* (the frames without a grain at once: spawn_wait is in the SDRAM) */
            if (spawn_wait > (int32_t)(256u * (n - i))) {
                spawn_wait -= (int32_t)(256u * (n - i));
                break;
            }
            if (spawn_wait > 256) {
                uint32_t k = ((uint32_t)spawn_wait - 1u) >> 8;
                i += k;
                spawn_wait -= (int32_t)(k << 8);
            }
            spawn_wait -= 256;
            spawn_wait += M16(mean, 65536 - c->jitter + M16(c->jitter * 2, rnd16()));
            if (spawn_wait < 256)
                spawn_wait = 256;
            if (mode == MODE_DUST) {
                int32_t sp = 0;
                if (stutter_left > 0) {
                    stutter_left--;
                    spawn(c, i, 65536, 0, stutter_pos);
                    continue;
                }
                if (rnd16() < M16(sm[P_MOTION], F16(0.05))) {
                    stutter_left = 2 + (rnd16() >> 14);
                    stutter_pos = (c->center + M16(rndb(), c->scatter / 2)) & 0xffff;
                }
                if (rnd16() < M16(sm[P_SCATTER], F16(0.35))) {
                    static const int8_t J[5] = {12, 19, 24, 7, -12};
                    sp = J[((uint32_t)rnd16() * 5u) >> 16] << 16;
                }
                spawn(c, i, 65536, sp, -1);
            } else if (mode == MODE_BLOOM) {
                static const int8_t PART[4] = {0, 12, 7, -12};
                int32_t r = rnd16();
                int k = r < F16(0.55) ? 0 : r < F16(0.75) ? 1 : r < F16(0.9) ? 2 : 3;
                spawn(c, i, 32768 + rnd16() / 2, PART[k] << 16, -1);
            } else
                spawn(c, i, 65536, 0, -1);
        }
    }
}

/* ------------------------------------------------------------------ effects */
/* per-block values of the effects chain (control rate, in ef_render) */
static struct {
    int32_t tape, wow_d8, flut_d8, sat12, sat_norm14, tone_a, hiss, age, age_p, age_dip;
    int32_t ck_p, ck_amax;                /* crackle: a click's chance in this block, its loudest (Q16) */
    int32_t cut_target, k12, ftype, drive12, drive_norm;
    int32_t dry, width, master;           /* Q15, Q14, Q14 (level: up to 1.6) */
} fp EF_FASTD;

/* the filter's coefficients (dsplib's EMAC SVF: k / g as the FM-1's TPT SVF) at cutoff cs */
static void svf_coef(int32_t cs, struct flt_svf *k)
{
    int32_t c = ((F16(60.56) + M16(F16(955.4), cs)) >> 16) + SVF_OCT, k12 = fp.k12, g12, kg, h;
    uint32_t g24;
    if (c < 0) c = 0;
    if (c > 1016) c = 1016;
    g24 = flt_g[c >> 3] + (((flt_g[(c >> 3) + 1] - flt_g[c >> 3]) * (uint32_t)(c & 7)) >> 3);
    g12 = (int32_t)(g24 >> 12);
    kg = k12 + g12;
    h = (int32_t)((1u << 30) / ((((uint32_t)1 << 24) + (uint32_t)g12 * (uint32_t)kg) >> 9));
    if (h > 32767) h = 32767;
    k->ax = h << 14;
    k->a2 = -(h << 14);
    k->a1 = -((h * kg) << 2);
    k->g4 = (int32_t)(g24 << 5);
    k->ob = k12 << 15;
}

/* the tape stage's control rate, per frame of the block: the wow and the
 * flutter (the read delay: its target every 8 frames, a ramp to it frame
 * by frame: no steps, they buzzed once the depth was there to hear),
 * where each frame reads, the wear's dropouts.  w: the block's first
 * frame in the line. */
static EF_HOT1 void tape_ctl(uint32_t n, uint32_t w, int wear)
{
    uint32_t i, j, wph = fx.wow_ph, fph = fx.flut_ph, winc = WOW_INC + (uint32_t)((fx.wow_noise * WOW_NZ) >> 15);   /* 0.55 + 0.1 noise Hz */
    int32_t ag = fx.age_gain, at = fx.age_timer, *rp = fk_rp, *av = fk_agv, dl = fx.dl8, dd = 0;
    for (i = 0; i < n; i += 8u) {
        uint32_t e = n - i < 8u ? n - i : 8u, wi = (w + i) << 8, old;
        /* (the frames where nothing is drawn, the most, without the tests; else
         * frame by frame: the same random numbers, in the same order, as one loop) */
        int quiet = wph + winc * e >= wph && (!wear || at > (int32_t)e);
        for (j = 0; j < e; j++) {
            if (!quiet || !j) {
                old = wph;
                wph += winc;
                if (wph < old) {
                    fx.wow_noise = (int32_t)(xs(&fx_rng_s) >> 16) - 32768;
                    winc = WOW_INC + (uint32_t)((fx.wow_noise * WOW_NZ) >> 15);
                }
            }
            if (!j) {
                fph += FLUT_INC;          /* 7.3 Hz */
                if (!(i & 31u))           /* a wandering flutter, not a jitter */
                    fx.flut_tgt = (int32_t)(xs(&fx_rng_s) >> 16) - 32768;
                fx.flut_noise += ((fx.flut_tgt - fx.flut_noise) * FLUT_NA) >> 15;
                /* the centre +- the wow (its sine) +- the flutter (0.6 its sine + 0.4 the noise),
                 * reached over the 8 frames */
                dd = (TAPE_D8 + ((fp.wow_d8 * sin_sram(wph)) >> 15) +
                      ((fp.flut_d8 * ((sin_sram(fph) * 19661 + fx.flut_noise * 13107) >> 15)) >> 15) - dl) >> 3;
                if (quiet) {
                    wph += winc * (e - 1u);
                    for (j = 0; j < e; j++, wi += 256u) {
                        dl += dd;
                        rp[j] = (int32_t)(wi & ((TAPE_LEN - 1u) << 8)) - dl;
                    }
                    rp += e;
                    if (wear) {
                        at -= (int32_t)e;
                        for (j = 0; j < e; j++) {
                            ag += ((1 << 24) - ag) * AGE_REC >> 16;   /* 0.0006 at 44.1 kHz (the gap < 2^24: no overflow) */
                            av[j] = ag >> 9;
                        }
                        av += e;
                    }
                    break;
                }
            }
            dl += dd;
            *rp++ = (int32_t)(wi & ((TAPE_LEN - 1u) << 8)) - dl;
            wi += 256u;
            if (wear) {
                if (--at <= 0) {
                    at = (int32_t)EF_SR / 20;   /* 50 ms */
                    if ((int32_t)(xs(&fx_rng_s) >> 16) < fp.age_p)
                        ag = fp.age_dip << 8;
                }
                ag += ((1 << 24) - ag) * AGE_REC >> 16;
                *av++ = ag >> 9;
            }
        }
        fph += FLUT_INC * (e - 1u);
    }
    fx.wow_ph = wph;
    fx.flut_ph = fph;
    fx.age_gain = ag;
    fx.age_timer = at;
    fx.dl8 = dl;
}

/* CRACKLE (the port's, not the FM-1's): vinyl ticks and pops.  A click is a burst of noise under an envelope
 * that falls, with its own tone and pan: ticks short and bright, one in eight a pop, longer, darker, louder.
 * At most one starts a block (up to 60 a second: 0.09 a block).  Only the frames a click sounds in cost
 * anything, ~10 instructions and 5 products (the EMAC, cfint.h) each. */
#define CK_D(ms) ((int32_t)(2147483648.0 * __builtin_exp(-1.0 / ((ms) * 0.001 * EF_SR_HZ))))   /* a fall, Q31 */
#define CK_END (1 << 18)                  /* the click over under 2^-13 (-78 dB) */
static EF_HOT1 void crackle(uint32_t n)
{
    int32_t *L = fk.L, *R = fk.R, e = fx.ck_env, d = fx.ck_d, a = fx.ck_a, y = fx.ck_y, gl = fx.ck_gl, gr = fx.ck_gr;
    uint32_t i = 0, k = n, end, r = fx.ck_rng;
    if (fp.ck_p && (int32_t)(xs(&fx_rng_s) >> 16) < fp.ck_p)
        k = ((xs(&fx_rng_s) >> 16) * n) >> 16;   /* a click from frame k */
    for (;;) {
        end = k < n ? k : n;
        for (; i < end && e; i++) {
            int32_t x, ol, orr;
            r = r * 1664525u + 1013904223u;
            cf_q31p((int32_t)r, e, e, d, &x, &e);   /* the noise under the envelope, the envelope falls */
            y += cf_q31((x >> 1) - y, a);           /* its tone (Q30) */
            cf_q31p(y, gl, y, gr, &ol, &orr);
            L[i] += ol >> 15;
            R[i] += orr >> 15;
            if (e < CK_END)
                e = 0, y = 0;
        }
        if (k >= n)
            break;
        {
            int32_t v = (int32_t)(xs(&fx_rng_s) >> 16), q = (int32_t)(xs(&fx_rng_s) >> 16), p = (int32_t)(xs(&fx_rng_s) >> 16);
            int32_t amp = M16(fp.ck_amax, F16(0.08) + M16(F16(0.92), M16(M16(v, v), v)));   /* mostly small */
            if (q < F16(0.125)) {             /* a pop: 0.8 .. 1.6 ms, a thump */
                q <<= 3;
                amp = mini(F16(0.85), amp + (amp >> 1));
                d = CK_D(0.8) + (int32_t)M16(CK_D(1.6) - CK_D(0.8), q);
                a = (F16(0.08) + M16(F16(0.12), q)) << 15;
            } else {                          /* a tick: 0.1 .. 0.35 ms, bright */
                q = (q - F16(0.125)) * 8 / 7;
                d = CK_D(0.1) + (int32_t)M16(CK_D(0.35) - CK_D(0.1), q);
                a = (F16(0.7) + M16(F16(0.29), q)) << 15;
            }
            e = amp << 15;
            gl = (F16(0.95) - M16(F16(0.55), p)) << 15;   /* the pan: 0.4 .. 0.95 a side */
            gr = (F16(0.4) + M16(F16(0.55), p)) << 15;
            i = k;
            k = n;
        }
    }
    fx.ck_env = e;
    fx.ck_d = d;
    fx.ck_a = a;
    fx.ck_y = y;
    fx.ck_gl = gl;
    fx.ck_gr = gr;
    fx.ck_rng = r;
}

#ifdef FXK_ASM
#ifdef EF_EMAC                            /* fx_emac.S (fxk_t: fx_cf.S, it has no products) */
static void (*fxk_in_f)(struct fxk *) EF_FASTD = ef_fxk_in_e;
static void (*fxk_tape_f)(struct fxk *) EF_FASTD = ef_fxk_tape_e;
static void (*fxk_hiss_f)(struct fxk *) EF_FASTD = ef_fxk_hiss_e;
static void (*fxk_out_f)(struct fxk *) EF_FASTD = ef_fxk_out_e;
static void (*fxk_post_f)(struct fxkp *) EF_FASTD = ef_fxk_post_e;
#else                                     /* fx_cf.S */
static void (*fxk_in_f)(struct fxk *) EF_FASTD = ef_fxk_in;
static void (*fxk_tape_f)(struct fxk *) EF_FASTD = ef_fxk_tape;
static void (*fxk_hiss_f)(struct fxk *) EF_FASTD = ef_fxk_hiss;
static void (*fxk_out_f)(struct fxk *) EF_FASTD = ef_fxk_out;
static void (*fxk_post_f)(struct fxkp *) EF_FASTD = ef_fxk_post;
#endif
static void (*fxk_t_f)(struct fxk *) EF_FASTD = ef_fxk_t;
#define FXK(f, p) fxk_##f##_f(p)
#else
#define FXK(f, p) fxk_##f##_c(p)
#endif

#if defined(EF_EMAC) && defined(DM_BOOTCHECK)
#include "kernel.h"
/* CHECK=1 builds, at boot: the EMAC loops (grain_emac.S, fx_emac.S) against their C models (core/fxk_check.c) and
 * cfint.h's EMAC forms (the control's M16) against theirs, on this chip; a mismatch stops the app */
void ef_emac_check(void)
{
    static const struct fxk_fns e = {
        ef_fxk_in_e, ef_fxk_tape_e, ef_fxk_hiss_e, ef_fxk_out_e, ef_fxk_post_e,
        { ef_grain_none_e, ef_grain_lp_e, ef_grain_hp_e } };
    uint32_t bad[6];
    fxk_check(&e, 300, bad);
    BOOTCHECK("fx in emac", bad[0]);
    BOOTCHECK("fx tape emac", bad[1]);
    BOOTCHECK("fx hiss emac", bad[2]);
    BOOTCHECK("fx out emac", bad[3]);
    BOOTCHECK("fx post emac", bad[4]);
    BOOTCHECK("grain emac", bad[5]);
    BOOTCHECK("cfint emac", cf_check(300));
}
#else
void ef_emac_check(void) {}
#endif

/* from the bus (the grains, Q15) to the output: the play gain ramp gg (Q14,
 * + dgg a frame), DC blocker (20 Hz), tape stage, filter, drive, then the
 * send and the dry (fxk.h's stages; fx_cf.S on the unit) */
/* (LOG=1) the levels along the chain for the CPU log: ef_levels */
#ifdef EF_CPULOG
enum { LG_CA, LG_CB, LG_DRONE, LG_ADD, LG_CHAIN, LG_INDRY, LG_DRY, LG_SEND, LG_MIX, LG_OUT, LG_N };
static volatile int32_t lg_pk[LG_N] EF_S1M;   /* (SRAM1: read and written each block) cleared by ef_init */
static volatile uint32_t lg_full EF_S1M;
static EF_HOT1 void lg_peak(int k, const int32_t *x, uint32_t n, int sh)   /* n words, each >> sh */
{
    int32_t p = lg_pk[k];
    uint32_t i;
    for (i = 0; i < n; i++) {
        int32_t a = absi(x[i] >> sh);
        if (a > p)
            p = a;
    }
    lg_pk[k] = p;
}
#define LG_PEAK(k, x, n, sh) lg_peak(k, x, n, sh)
#define LG_MAX(k, v) do { if ((v) > lg_pk[k]) lg_pk[k] = (v); } while (0)
#define LG_FULL(n) (lg_full += (n))
void ef_levels(ef_levels_t *l)
{
    int32_t *d = &l->ca;
    int k;
    for (k = 0; k < LG_N; k++) {
        d[k] = lg_pk[k];
        lg_pk[k] = 0;
    }
    l->full = lg_full;
    lg_full = 0;
    l->gate = play_gain >> 1;
    l->dry_f = fp.dry;
    l->master = fp.master;
    l->tape = fp.tape > 66 ? mini(32768, fp.tape >> 1 << 2) : 0;
}
#else
#define LG_PEAK(k, x, n, sh) ((void)0)
#define LG_MAX(k, v) ((void)0)
#define LG_FULL(n) ((void)0)
void ef_levels(ef_levels_t *l) { memset(l, 0, sizeof *l); }
#endif

static void fx_chain(uint32_t n, int32_t gg, int32_t dgg, int32_t *lr, int32_t *send)
{
    uint32_t j, w = fk.tw >> 3, tw = fk.tw, bypass = ctl.dbg_bypass;
    fk.L = busL;
    fk.R = busR;
    fk.m = n;
    fk.gg = gg;
    fk.dgg = dgg;
    fk.tb = tape_buf;
    FXK(in, &fk);
    LG_PEAK(LG_DRONE, busL, n, 0);
    LG_PEAK(LG_DRONE, busR, n, 0);
    in_dn = 0;
    if (in_ch || in.st != IN_OFF)
        in_mix(n, tw);                    /* the codec's input (ef_in_mix), after the gate, before the tape */
    /* TAPE: a modulated short delay (wow, flutter), saturation, tone, wear, hiss */
    if (!(bypass & 1u)) {
        int tape = fp.tape > 66, wear = tape && fp.age > 655;
        tape_ctl(n, w, wear);
        if (tape) {
            fk.rp = fk_rp;
            fk.agv = wear ? fk_agv : 0;
            fk.sat12 = fp.sat12;
            fk.satn14 = fp.sat_norm14;
            fk.tone_a = fp.tone_a;
            fk.mixw = mini(32768, fp.tape >> 1 << 2);
            FXK(tape, &fk);
        }
        if (fp.hiss > 0) {
            fk.hiss = fp.hiss;
            FXK(hiss, &fk);
        }
        if (fp.ck_p || fx.ck_env)
            crackle(n);
    }
    LG_PEAK(LG_CHAIN, busL, n, 0);
    LG_PEAK(LG_CHAIN, busR, n, 0);
    fk.lr = lr;
    fk.send = send;
    fk.dry = send ? fp.dry : 32768;       /* the send effects off (diagnostics): no dry factor either, as the FM-1 */
    fk.width = fp.width;
    fk.master = fp.master;
    if (bypass & 2u) {
        fxk_out_c(&fk, 0);
        return;
    }
    /* FILTER: the cutoff smoothed (0.002 a sample at 44.1 kHz: CUT_SM every 8), the coefficients every 8 */
    fk.t = fk_t;
    FXK(t, &fk);
    {
        int fty = fp.ftype == 1 ? FSVF_BPF : fp.ftype == 2 ? FSVF_HPF : FSVF_LPF;
        flt_svf_fn f = flt_svf;
        struct flt_svf k;
        for (j = 0; j + 8u <= n; j += 8u) {   /* (the filter gives a quarter: fltemac.h, mixed back x 4) */
            fx.cut_smooth += M16(fp.cut_target - fx.cut_smooth, CUT_SM);
            svf_coef(fx.cut_smooth, &k);
            f(fk_t + 2u * j, 8, fx.svf[0], &k, fty);
            f(fk_t + 2u * j + 1u, 8, fx.svf[1], &k, fty);
        }
    }
    fk.drive12 = fp.drive12;
    fk.driven = fp.drive_norm;
#ifdef FXK_ASM
    if (send) {
        fxk_out_f(&fk);
        return;
    }
#endif
    fxk_out_c(&fk, 1);
}

/* ------------------------------------------------------------------ RESAMPLE */
void ef_rec_start(int16_t *buf, uint32_t cap, int input)
{
    rec_on = 0;
    rec_buf = buf;
    rec_cap = cap;
    rec_n = 0;
    rec_half = 0;
    rec_acc = 0;
    rec_in = (uint8_t)(input >= EF_IN_A && input <= EF_IN_AB ? input : 0);
    rec_on = buf && cap;
}
/* the codec's input (the kernel's audio_input_start, the audio task, each pass before the render), at the engine's
 * rate: a stereo pair, each channel with its own gain.  The take (a take from the input runs): A, B or (A + B) / 2,
 * no DC (one pole at ~14 Hz); the chain's ring (ef_in_mix on): its own choice, its own DC blocker; the meter: each
 * channel's peak (set each knob, see what clips in the ADC) */
static inline int32_t in_pick(int ch, int32_t l, int32_t r) { return ch == EF_IN_A ? l : ch == EF_IN_B ? r : (l + r) >> 1; }
void ef_rec_input(const int32_t *lr, uint32_t n)
{
    uint32_t i, w = in_w;
    int32_t pl = rec_pk[0], pr = rec_pk[1], x1 = rec_x1, y = rec_y, mx1 = in_x1, my = in_y;
    int rec = rec_on ? rec_in : 0, rch = rec_in ? rec_in : EF_IN_AB, mix = in_ch;
    if (mix)
        in_src = (uint8_t)mix;
    else if (in.st != IN_OFF)             /* (switched off: the ring still fed while the render fades it out) */
        mix = in_src;
    for (i = 0; i < n; i++) {
        int32_t l = lr[2 * i] >> 8, r = lr[2 * i + 1] >> 8, x = in_pick(rch, l, r);   /* 24-bit scale -> 16 bits */
        y += ((x - x1) << 8) - (y >> 8);
        x1 = x;
        if (absi(l) > pl) pl = absi(l);
        if (absi(r) > pr) pr = absi(r);
        if (rec) {
            rec_buf[rec_n] = (int16_t)clampi(y >> 8, -32767, 32767);
            if (++rec_n >= rec_cap) {
                rec_on = 0;
                rec = 0;
            }
        }
        if (mix) {
            x = in_pick(mix, l, r);
            my += ((x - mx1) << 8) - (my >> 8);
            mx1 = x;
            in_ring[w++ & (IN_RING - 1u)] = (int16_t)clampi(my >> 8, -32767, 32767);
        }
    }
    in_w = w;
    in_x1 = mx1;
    in_y = my;
    rec_x1 = x1;
    rec_y = y;
    rec_pk[0] = pl;
    rec_pk[1] = pr;
    LG_MAX(LG_CA, pl);
    LG_MAX(LG_CB, pr);
}
void ef_rec_peak(int32_t *l, int32_t *r)
{
    *l = rec_pk[0], *r = rec_pk[1];
    rec_pk[0] = rec_pk[1] = 0;
}
uint32_t ef_rec_stop(void)
{
    rec_on = 0;
    return rec_n;
}
uint32_t ef_rec_frames(void) { return rec_n; }
int ef_rec_on(void) { return rec_on; }

void ef_in_mix(int ch, int on)
{
    in_ch = (uint8_t)(ch >= EF_IN_A && ch <= EF_IN_AB ? ch : EF_IN_OFF);
    in_on = (uint8_t)(on != 0);
}

void ef_in_gain(int32_t q26) { in_gt = q26 < 0 ? 0 : q26; }
void ef_in_dry(int32_t q26) { in_dgt = q26 < 0 ? 0 : q26; }
void ef_in_stats(ef_in_stats_t *s)
{
    s->worst = in_last;
    s->lag = in_lag;
    s->cuts = in_cuts;
    s->moves = in_moves;
    s->on = in.st == IN_RUN && in.g > 0;
}

static void in_restart(void)
{
    in.r = in_w - IN_LAG0;
    in.g = 0;
    in.jump = 0;
    in.worst = 0x7fffffff;
    in.t = 0;
    in.st = IN_MEASURE;
}

/* the input's n frames onto the bus (after fxk_in: the play gain, the DC blocker) and into the tape line where
 * fxk_in wrote them (from tw, bytes): adds only; a product only while it fades (10 ms at a start, a stop or a move) */
static EF_HOT1 void in_mix(uint32_t n, uint32_t tw)
{
    uint32_t r, i;
    int32_t avail, slack, g, tg, gc, *L = busL, *R = busR, *tb = tape_buf;
#ifdef EF_CPULOG
    int32_t pa = 0;                       /* the input's peak as added (ef_levels) */
#endif
    if (in.st == IN_OFF) {
        if (!in_ch) return;
        in_restart();
    }
    if (!in_ch && !in.g) {                /* off, faded out: the ring no longer read (on = 0 alone: still read,
                                           * silent, its lag kept: it sounds at once when on) */
        in.st = IN_OFF;
        return;
    }
    if (!in.g && in.jump) {               /* the read position moves while nothing of it sounds */
        in.r += (uint32_t)in.jump;
        in.jump = 0;
        in.worst = 0x7fffffff;
        in.t = 0;
    }
    r = in.r;
    in_dr0 = r;
    avail = (int32_t)(in_w - r);
    slack = avail - (int32_t)n;
    in_lag = avail;
    if (slack < 0 || avail > (int32_t)IN_RING) {   /* its frames are not there (the input stopped, or lost frames),
                                                    * or written over: cut, measure again (off: just off) */
        if (!in_ch) {
            in.st = IN_OFF;
            in.g = 0;
            return;
        }
        in_cuts++;
        in_restart();
        return;
    }
    if (slack < in.worst)
        in.worst = slack;
    in.t += n;
    if (in.t >= (in.st == IN_MEASURE ? IN_MEAS : IN_WIN)) {
        if (in.st == IN_MEASURE || in.worst > IN_MARGIN + 64 || in.worst < IN_MARGIN / 2) {
            if (in.st == IN_RUN)
                in_moves++;
            in.jump = in.worst - IN_MARGIN;
            in.st = IN_RUN;
        }
        in_last = in.worst;
        in.worst = 0x7fffffff;
        in.t = 0;
    }
    g = in.g;
    tg = in_ch && in_on && in.st == IN_RUN && !in.jump ? 32768 : 0;
    gc = in.gc;
    if (gc != in_gt) {                    /* the level: a quarter of the way a block (~6 ms) */
        int32_t d = (in_gt - gc) >> 2;
        gc = d ? gc + d : in_gt;
        in.gc = gc;
    }
    if (g == 32768 && tg == 32768 && gc != EF_IN_UNITY) {
        for (i = 0; i < n; i++) {         /* x the level (EMAC, fractional: ef_render) */
            int32_t x = cf_q31(in_ring[(r + i) & (IN_RING - 1u)] << 5, gc);
            L[i] += x;
            R[i] += x;
            tb[tw >> 2] += x;
            tb[(tw >> 2) + 1u] += x;
            tw = (tw + 8u) & FXK_TAPE_MASK8;
#ifdef EF_CPULOG
            if (absi(x) > pa)
                pa = absi(x);
#endif
        }
        LG_FULL(n);
        in_dfull = 1;
        in_dn = n;
    } else if (g == 32768 && tg == 32768) {
        for (i = 0; i < n; i++) {
            int32_t x = in_ring[(r + i) & (IN_RING - 1u)];
            L[i] += x;
            R[i] += x;
            tb[tw >> 2] += x;
            tb[(tw >> 2) + 1u] += x;
            tw = (tw + 8u) & FXK_TAPE_MASK8;
#ifdef EF_CPULOG
            if (absi(x) > pa)
                pa = absi(x);
#endif
        }
        LG_FULL(n);
        in_dfull = 1;
        in_dn = n;
    } else if (g || tg) {
        for (i = 0; i < n; i++) {
            int32_t x;
            g = tg > g ? mini(tg, g + IN_FADE) : maxi(tg, g - IN_FADE);
            x = cf_q31(in_ring[(r + i) & (IN_RING - 1u)],
                       (int32_t)(((uint32_t)g << 16) - (uint32_t)(g >> 15)));   /* x the fade: 32768 -> 0x7fffffff */
            in_dblk[i] = x;               /* (its dry: in_dry_add) */
            x = cf_q31(x << 5, gc);
            L[i] += x;
            R[i] += x;
            tb[tw >> 2] += x;
            tb[(tw >> 2) + 1u] += x;
            tw = (tw + 8u) & FXK_TAPE_MASK8;
#ifdef EF_CPULOG
            if (absi(x) > pa)
                pa = absi(x);
#endif
        }
        in.g = g;
        in_dfull = 0;
        in_dn = n;
    }
    LG_MAX(LG_ADD, pa);
    in.r = r + n;
}

/* the input's dry (ef_in_dry): the frames in_mix read this block, x its dry level x MASTER, onto the dry out (as
 * fxk_out makes it: the bus x master x 512), both sides */
static EF_HOT1 void in_dry_add(int32_t *lr, uint32_t n)
{
    int32_t dgc = in.dgc, e, x;
    uint32_t i, r = in_dr0;
#ifdef EF_CPULOG
    int32_t pa = 0;
#define IN_DPK(x) do { if (absi(x) > pa) pa = absi(x); } while (0)
#else
#define IN_DPK(x) ((void)0)
#endif
    if (dgc != in_dgt) {                  /* a quarter of the way a block (~6 ms) */
        int32_t d = (in_dgt - dgc) >> 2;
        dgc = d ? dgc + d : in_dgt;
        in.dgc = dgc;
    }
    e = cf_q31(dgc, fp.master << 16);     /* Q26 x master (Q14) / 2: x 512 after */
    if (in_dfull)
        for (i = 0; i < n; i++) {
            x = cf_q31(in_ring[(r + i) & (IN_RING - 1u)] << 5, e);
            lr[2 * i] += x << 9;
            lr[2 * i + 1] += x << 9;
            IN_DPK(x);
        }
    else
        for (i = 0; i < n; i++) {
            x = cf_q31(in_dblk[i] << 5, e);
            lr[2 * i] += x << 9;
            lr[2 * i + 1] += x << 9;
            IN_DPK(x);
        }
#undef IN_DPK
    LG_MAX(LG_INDRY, pa);
}

/* ------------------------------------------------------------------ the render */
static void write_vis(const ctl_t *c)
{
    uint32_t k, n = 0;
    int32_t ra, rb;
    for (k = 0; k < EF_MAX_GRAINS; k++)
        if (gr[k].on)
            n++;
    meter.grains = (uint8_t)n;
    ra = mini(sm[P_START], sm[P_END]);
    rb = maxi(sm[P_START], sm[P_END]);
    meter.center = (uint8_t)clampi((ra + M16(rb - ra, c->center)) >> 8, 0, 255);
    meter.spread = (uint8_t)clampi(M16(rb - ra, c->scatter) >> 8, 0, 255);
    meter.head = c->tape ? (uint8_t)clampi((ra + M16(rb - ra, tape_head)) >> 8, 0, 255) : 255u;
    meter.env = env;
}

void ef_listen(int on, int loop)
{
    aud_loop = (uint8_t)(loop != 0);
    aud_req = on ? 1u : 2u;
}
int ef_listening(void) { return aud_on || aud_req == 1u; }

/* LISTEN: the sample itself, straight, START to END; the cloud ducked */
static void listen_start(void)
{
    if (aud_req == 2u) {
        aud_req = 0;
        aud_on = 0;
    }
    if (aud_req == 1u && !src_pending && src && src->frames > 512u) {
        int32_t ra = mini(ctl.p[P_START], ctl.p[P_END]);
        aud_req = 0;
        aud.blk = -1;
        aud.pos = (uint32_t)M16(ra, (int32_t)src->frames - 2) << Q;
        aud.inc = (uint32_t)src_ratio >> 4;
        aud_on = 1;
    }
}

/* the effects DSP's values (echofx.c units), from the smoothed parameters */
static void dsp_values(int mode)
{
    int32_t *s = sm, fb = M16(mini(s[P_DLY_FB], F16(0.92)), F16(0.98)), dmix = s[P_DLY_MIX];
    int32_t space = s[P_SPACE], rev_wet = M16(powq(space, F16(1.2)), F16(0.9)), shimmer = s[P_SHIMMER], t60, hz;
    if (punch(PUNCH_THROW)) {
        fb = F16(0.86);
        dmix = maxi(dmix, F16(0.7));
    }
    if (mode == MODE_BLOOM || mode == MODE_DUST)
        rev_wet = mini(65536, rev_wet + F16(0.2));
    if (punch(PUNCH_SHIMMER)) {
        shimmer = 65536;
        rev_wet = maxi(rev_wet, F16(0.8));
    }
    t60 = M16(M16(F16(0.6), powb(L2_24, s[P_REV_SIZE])), F16(0.7) + M16(F16(0.6), space));
    hz = mini(M16(12000, powb(L2_0_12, s[P_REV_DAMP])), 10000);
    meter.fx[FXP_TIME] = (int16_t)clampi(s[P_DLY_TIME] >> 16, 20, 1000);
    meter.fx[FXP_FB] = (int16_t)((fb * 1000 + 32768) >> 16);
    meter.fx[FXP_ECHO] = (int16_t)((dmix * 1000 + 32768) >> 16);
    meter.fx[FXP_PING] = (int16_t)(s[P_DLY_PINGPONG] > 32768);
    meter.fx[FXP_REV] = (int16_t)((rev_wet * 1000 + 32768) >> 16);
    meter.fx[FXP_T60] = (int16_t)clampi(M16(t60, 1000), 100, 20000);
    meter.fx[FXP_DAMP] = (int16_t)clampi(hz, 200, 10000);
    meter.fx[FXP_SHIM] = (int16_t)((shimmer * 1000 + 32768) >> 16);
    meter.fx[FXP_DRY] = (int16_t)((fp.dry * 1000 + 16384) >> 15);
    meter.fx[FXP_WIDTH] = (int16_t)((fp.width * 1000 + 8192) >> 14);
}

/* the effects chain's per-block values */
static void fx_values(int mode, uint32_t n)
{
    int32_t *s = sm, tape = mode == MODE_TAPE ? maxi(s[P_TAPE], F16(0.35)) : s[P_TAPE], sat, reso, space, in;
    fp.tape = tape;
    /* how far in the tape is: as its mix, whole from TAPE 0.25; the wow, the flutter and the wear follow it,
     * each on its row squared (fine at the bottom, up to +-50 / +-24 cents at the top: the FM-1's 2.5 / 0.15 ms
     * times TAPE gave ~1 cent at the default TAPE, nothing to hear) */
    in = mini(65536, 4 * tape);
    fp.wow_d8 = M16(M16(in, M16(s[P_TAPE_WOW], s[P_TAPE_WOW])), WOW_D);
    fp.flut_d8 = M16(M16(in, M16(s[P_TAPE_FLUTTER], s[P_TAPE_FLUTTER])), FLUT_D);
    sat = 65536 + 3 * tape;
    fp.sat12 = sat >> 4;
    fp.sat_norm14 = divq(65536, sat) >> 2;   /* 1 / sat: unity for a quiet signal, the peaks squeezed (the FM-1's
                                              * 1 / tanh(sat) made TAPE a gain of up to 4: louder, not taped) */
    fp.tone_a = onepole(M16(16000, 65536 - M16(M16(F16(0.8), tape), F16(0.3) + M16(F16(0.7), s[P_TAPE_AGE]))), (int32_t)EF_SR) >> 1;
    fp.hiss = M16(M16(s[P_TAPE_NOISE], F16(0.012)), F16(0.3) + tape) >> 1;
#if EF_SR_HZ == 22050
    fp.hiss = (fp.hiss * 23529) >> 15;    /* the same hiss RMS: its one-pole passes 0.34 of white noise's power here, 0.18 at 44.1 kHz */
#endif
    fp.age = M16(in, M16(s[P_TAPE_AGE], s[P_TAPE_AGE]));
    fp.age_p = M16(fp.age, F16(0.05));    /* a drop-out's chance every 50 ms: up to 1 a second */
    fp.age_dip = F16(0.6) - M16(fp.age, F16(0.45));   /* down to 0.6 .. 0.15 (-4 .. -16 dB), back in ~40 ms */
    /* crackle: 60 c^2 clicks a second (c 0.13: one; 0.5: 15), the loudest 0.12 .. 0.57 */
    fp.ck_p = (int32_t)((uint32_t)M16(s[P_TAPE_CRACKLE], s[P_TAPE_CRACKLE]) * 60u * n / EF_SR);
    fp.ck_amax = F16(0.12) + M16(F16(0.45), s[P_TAPE_CRACKLE]);
    fp.ftype = s[P_FILTER_TYPE] >> 16;
    reso = s[P_RESO];
    fp.cut_target = s[P_CUTOFF];
    if (punch(PUNCH_SWEEP)) {
        sweep_ph += (int32_t)((n * SWEEP_INC) >> 16);   /* n * 0.35 / sr turns, Q16 */
        sweep_ph &= 0xffff;
        fp.cut_target = F16(0.35) + M16(F16(0.5), 32768 + sin_turns(sweep_ph));
        reso = maxi(reso, F16(0.6));
        fp.ftype = 0;
    }
    fp.k12 = (F16(2.0) - M16(F16(1.94), reso)) >> 4;
    fp.drive12 = (65536 + 6 * s[P_DRIVE]) >> 4;
    fp.drive_norm = divq(65536, sqrtq(65536 + 6 * s[P_DRIVE])) >> 1;
    space = s[P_SPACE];
    fp.dry = (65536 - M16(F16(0.35), space)) >> 1;
    fp.width = (F16(0.4) + M16(F16(0.8), s[P_WIDTH])) >> 2;   /* Q14: up to 1.2 */
    fp.master = M16(F16(1.6), M16(s[P_LEVEL], s[P_LEVEL])) >> 2;   /* Q14 */
}

/* a slow automatic level: about -18 dBFS RMS, +12 / -6 dB at most.  On the
 * whole mix (ef_post: as the FM-1, the echo and the reverb too): measured
 * there before the gain, the gain applied there. */
static void auto_level(uint32_t n)
{
    uint32_t pn = post_n, ss = post_sumsq;
    int32_t target, tc, g = fx.agc_gain << 4;   /* Q16 */
    int sounding = env > 32768;
    if (pn) {
        /* ss / (2 pn): mean of x^2 x 2^20 (Q12 squared >> 4) -> Q26 */
        int32_t ms = (int32_t)((ss / (2u * pn)) << 6);
        post_sumsq = 0;
        post_n = 0;
        fx.agc_ms += smule(ms - fx.agc_ms, (int32_t)(pn * 38u * SRX) >> 6, 16);   /* 1 - e^(-n/sr/2.5) */
    }
    target = g;
    if (fx.agc_ms > 67) {                 /* 1e-6 */
        uint32_t sq = isqrt((uint32_t)fx.agc_ms);   /* rms x 8192 */
        target = clampi(sq ? (int32_t)(67645850u / sq) : F16(4.0), F16(0.5), F16(4.0));   /* 0.126 / rms */
    }
    if (!sounding && target > g)
        target = g;
    tc = (target < g ? 238 : 38) * SRX;   /* 0.4 s, 2.5 s (per 64 frames at 44.1 kHz) */
    g += smule(target - g, (tc * (int32_t)n) >> 6, 16);
    fx.agc_gain = g >> 4;
    meter.agc = fx.agc_gain;
}

/* the whole mix (the kernel's audio_post: the dry + the DSP's return, 24-bit):
 * what the automatic gain measures, LISTEN, no DC (5 Hz), the limiter,
 * RESAMPLE, the output level */
EF_HOT void ef_post(int32_t *lr, uint32_t n, int32_t gain_q15)
{
    uint32_t i, last = 0, sumsq = 0;
    int32_t pk_out, lim, ra = 0, rb = 0, agc, agt = fx.agc_gain << 8;
    const ef_source_t *s = src;
    int lis = aud_on || aud_gain > 0 || duck > 0;
    gain_q15 = (clampi(gain_q15, 0, 32768) * 32440) >> 15;   /* x 0.99 */
    int rec = rec_on && !rec_in;
    LG_PEAK(LG_MIX, lr, 2u * n, 9);          /* RESAMPLE (a take from the input: ef_rec_input) */
    if (!lis && !rec) {                   /* (fxk.h: the same loop without LISTEN and RESAMPLE) */
        fkp.lr = lr;
        fkp.n = n;
        fkp.agt = agt;
        fkp.sumsq = 0;
        fkp.pk = meter.peak;
        fkp.limiting = 0;
        fkp.gain = gain_q15;
        FXK(post, &fkp);
        meter.peak = fkp.pk;
        if (fkp.limiting)
            meter.limiting = 1;
        post_sumsq += fkp.sumsq;
        post_n += n;
        LG_PEAK(LG_OUT, lr, 2u * n, 8);
        return;
    }
    pk_out = meter.peak;
    lim = fkp.lim;
    agc = fkp.agc;
    if (lis && s) {
        ra = M16C(mini(ctl.p[P_START], ctl.p[P_END]), (int32_t)s->frames - 2);
        rb = M16C(maxi(ctl.p[P_START], ctl.p[P_END]), (int32_t)s->frames - 2);
        if (rb < ra + 64) rb = ra + 64;
        last = s->frames > 2u ? s->frames - 2u : 0u;
        if ((uint32_t)rb > last) rb = (int32_t)last;
    }
    for (i = 0; i < n; i++) {
        int32_t l = (lr[2 * i] + 128) >> 8, r = (lr[2 * i + 1] + 128) >> 8, x = 0, yl, yr, pk, nd, a, b;
        a = clampi(l >> 3, -8191, 8191);  /* the level the automatic gain sees, Q12 */
        b = clampi(r >> 3, -8191, 8191);
        sumsq += (uint32_t)(a * a + b * b) >> 4;
        agc += (agt - agc) >> FXK_AGC_SH; /* the gain's steps over ~1.45 ms (Q20) */
        l = (clampi(l, -65535, 65535) * (agc >> 8)) >> 12;
        r = (clampi(r, -65535, 65535) * (agc >> 8)) >> 12;
        if (lis) {                        /* LISTEN: the sample, the cloud ducked */
            int32_t gt = aud_on ? 65536 : 0;
            duck += mq16(gt - duck, 98 * SRX);   /* ~15 ms */
            aud_gain += mq16(gt - aud_gain, 262 * SRX);   /* ~6 ms */
            if (aud_on && s) {
                uint32_t idx = aud.pos >> Q, bk, j;
                if (idx >= (uint32_t)rb || idx >= last) {
                    if (aud_loop) aud.pos = (uint32_t)ra << Q;
                    else aud_on = 0;
                    idx = aud.pos >> Q;
                }
                bk = idx >> 8;
                j = idx & (BLK - 1u);
                if (aud_on && idx < last) {
                    if ((int32_t)bk != aud.blk)
                        grain_load(&aud, bk);
                    aud_last = aud.cache[j] + (((aud.cache[j + 1u] - aud.cache[j]) * (int32_t)((aud.pos >> 4) & 255u)) >> 8);
                    aud.pos += aud.inc;
                } else
                    aud_on = 0;
            }
            x = (((aud_last * (aud_gain >> 1)) >> 15) * 27853) >> 15;   /* x 0.85 */
            l = mq15(l, (65536 - duck) >> 1);
            r = mq15(r, (65536 - duck) >> 1);
        }
        /* no DC out (~5 Hz), states Q23 */
        yl = ((l - fkp.dx[0]) << 8) + fkp.dy[0] - mq16(fkp.dy[0], FXK_DC_OUT);
        fkp.dx[0] = l;
        fkp.dy[0] = yl;
        yr = ((r - fkp.dx[1]) << 8) + fkp.dy[1] - mq16(fkp.dy[1], FXK_DC_OUT);
        fkp.dx[1] = r;
        fkp.dy[1] = yr;
        l = (yl >> 8) + x;
        r = (yr >> 8) + x;
        /* limiter: 0.89, release 0.15 s, a soft knee over 0.9 */
        pk = maxi(absi(l), absi(r));
        nd = pk > 29164 ? (int32_t)(((uint32_t)29164 << 15) / (uint32_t)pk) << 9 : 1 << 24;
        if (nd < lim)
            lim = nd;
        else
            lim += mq16((1 << 24) - lim, FXK_LIM_REL);
        if (lim < (1 << 24) - (1 << 14))
            meter.limiting = 1;
        l = mq15(l, lim >> 9);
        r = mq15(r, lim >> 9);
        if (absi(l) > 29491) {
            int32_t k = 29491 + ((tanhq(clampi((absi(l) - 29491) * 10, 0, 49152)) * 3277) >> 15);
            l = l > 0 ? k : -k;
        }
        if (absi(r) > 29491) {
            int32_t k = 29491 + ((tanhq(clampi((absi(r) - 29491) * 10, 0, 49152)) * 3277) >> 15);
            r = r > 0 ? k : -k;
        }
        l = clampi(l, -32767, 32767);
        r = clampi(r, -32767, 32767);
        pk_out = maxi(pk_out, maxi(absi(l), absi(r)));
        if (rec) {                        /* RESAMPLE: 22 050 Hz mono */
            int32_t mo = (l + r) >> 1;
            if (EF_SR_HZ == 22050) {      /* (the engine's own rate) */
                rec_buf[rec_n] = (int16_t)mo;
                if (++rec_n >= rec_cap)
                    rec_on = 0, rec = 0;
            } else if (!rec_half) {
                rec_acc = mo;
                rec_half = 1;
            } else {
                rec_half = 0;
                rec_buf[rec_n] = (int16_t)((rec_acc + mo) >> 1);
                if (++rec_n >= rec_cap)
                    rec_on = 0, rec = 0;
            }
        }
        lr[2 * i] = mq15(l, gain_q15) << 8;
        lr[2 * i + 1] = mq15(r, gain_q15) << 8;
    }
    fkp.lim = lim;
    fkp.agc = agc;
    meter.peak = pk_out;
    post_sumsq += sumsq;
    post_n += n;
    LG_PEAK(LG_OUT, lr, 2u * n, 8);
}

EF_WARM void ef_render(int32_t *lr, int32_t *send, uint32_t n)
{
    uint32_t done = 0, i, emac = cf_emac_frac();   /* M16 (cf_esmulshz) in fractional mode */
    ctl_t c;
    c.center = c.scatter = 0;
    c.tape = 0;
    while (done < n) {
        uint32_t m = n - done < SUB ? n - done : SUB;
        int32_t atk, rel, env_target, ts_target, gg, dgg, mdt = (int32_t)DT16(m), ga, gb;
        int mode;
        for (i = 0; i < P_COUNT; i++) {
            int32_t t = ctl.p[i];
            if (t == sm[i])               /* (most of them: they do not move) */
                continue;
            sm[i] = (i == P_DLY_TIME || i == P_CUTOFF || i == P_MODE || i == P_WINDOW || i == P_FILTER_TYPE ||
                     i == P_OR_SCALE || i == P_OR_ROOT || i == P_OR_RANGE || i == P_KEYMODE)
                        ? t
                        : sm[i] + mq16(t - sm[i], 2307);   /* 1 - e^(-SUB / (0.04 s x sr)): SUB is 1.45 ms */
        }
        mode = sm[P_MODE] >> 16;
        /* a new source: fade out, swap, fade in (20 ms) */
        if (src_pending) {
            if (!src || fade_gain <= 0) {
                src = src_next;
                src_ratio = src ? (int32_t)udivs(src->rate, 16, EF_SR) : 65536;
                aud_on = 0;
                aud_gain = 0;
                for (i = 0; i < EF_MAX_GRAINS; i++) {
                    gr[i].on = 0;
                    gr[i].blk = -1;       /* (the caches are the old source's) */
                }
                aud.blk = -1;
                tape_head = 0;
                fade_gain = 0;
                load_now = 0;
                src_pending = 0;
            } else
                fade_gain = maxi(0, fade_gain - (int32_t)(m * 74u * SRX));   /* 65536 / 882 at 44.1 kHz: 20 ms */
        } else if (fade_gain < 65536)
            fade_gain = mini(65536, fade_gain + (int32_t)(m * 74u * SRX));

        /* the gate: PLAY holds it open, keys open it with their attack, release closes it */
        atk = M16(F16(0.005), powb(L2_800, sm[P_ATTACK]));
        rel = M16(F16(0.01), powb(L2_800, sm[P_RELEASE]));
        env_target = (ctl.play || ctl.nnotes) ? 65536 : 0;
        env += M16(env_target - env, mini(65536, divq(mdt, env_target > env ? atk : rel)));
        ts_target = punch(PUNCH_TAPESTOP) ? 65536 : 0;
        tapestop += M16(ts_target - tapestop, mini(65536, M16(mdt, ts_target > tapestop ? F16(1.4) : F16(6.0))));

        oracle_update(m);
        compute_ctl(&c, m);
        if (c.tape && src && !frozen()) {
            int32_t a = mini(sm[P_START], sm[P_END]), b = maxi(sm[P_START], sm[P_END]);
            int32_t rlen = maxi(512, M16(b - a, (int32_t)src->frames));
            int32_t adv = M16(M16(c.tape_speed, 65536 - M16(F16(0.9), tapestop)), src_ratio) * (int32_t)m;   /* Q16 samples */
            tape_head = (tape_head + adv / rlen) & 0xffff;
        }
        fx_values(mode, m);
        dsp_values(mode);
        listen_start();
        for (i = 0; i < m; i++)
            busL[i] = busR[i] = 0;
        if (!src_pending)
            schedule(&c, m);
        load_now = render_grains(m, busL, busR);
        /* play gain x fade x (1 - 0.7 tapestop), ramped over the block */
        ga = play_gain;
        play_gain += mq16(env - play_gain, (int32_t)(m == SUB ? 31091u : m * 655u * SRX));   /* 1 - 0.99^m (m at 44.1 kHz) */
        gb = play_gain;
        gg = M16(M16(ga, fade_gain), 65536 - M16(F16(0.7), tapestop)) >> 2;   /* Q14 */
        dgg = ((M16(M16(gb, fade_gain), 65536 - M16(F16(0.7), tapestop)) >> 2) - gg) / (int32_t)m;
        fx_chain(m, gg, dgg, lr + 2u * done, (send && !(ctl.dbg_bypass & 4u)) ? send + 2u * done : 0);
        if (in_dn && (in_dgt || in.dgc))
            in_dry_add(lr + 2u * done, m);
        LG_PEAK(LG_DRY, lr + 2u * done, 2u * m, 9);
        if (send)
            LG_PEAK(LG_SEND, send + 2u * done, 2u * m, 8);
        auto_level(m);
        if (send && (ctl.dbg_bypass & 4u))
            for (i = 0; i < m; i++)
                send[2 * (done + i)] = send[2 * (done + i) + 1] = 0;
        done += m;
    }
    write_vis(&c);
    cf_emac_restore(emac);
}
