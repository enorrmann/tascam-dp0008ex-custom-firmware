/*
 * TRANCE: port of the JT-4000 SDK's trance example (engines/sdk/examples/
 * trance/main.c, HelgeSverre/jt4000-sdk, MIT) to the DP-008EX.
 *
 * Same sound design: per voice a "supersaw" of 7 band-limited saws (or a
 * saw, or squares), a square sub an octave down, a state-variable low-pass
 * with its envelope, an amp envelope; a trance gate; tempo-synced tape
 * delay and a 4-line reverb at half rate; built-in riffs and an arpeggiator
 * clocked in 32nd notes.  Not the SDK simulator's analog filter after it
 * all: TRANCE has its own filters only.  On the DP-008EX the delay and
 * reverb are the DSP effect the user picks (REVERB key), fed by the
 * preset's rev send / dly send (MIX page, REVERB knobs 1 / 2).
 *
 * What changed for this CPU (MCF5249: no FPU, 32-bit multiply, EMAC):
 *  - float -> fixed point.  Audio in Q20 (1.0 = 2^20); envelopes, glides
 *    and smoothers Q30; gains Q15.  No 64-bit arithmetic (libgcc is
 *    68020-only): 32x32 products through dsp_umulh.
 *  - setup maths (2^x, tan, rate conversion) in integers, outside the
 *    audio path (apply()).
 *  - the SVF runs on the EMAC (kernel dsplib flt_svf: per voice, per block,
 *    in place).  Its low-pass gives input x H / 4: compensated in the mix.
 *  - any sample rate (the SDK is fixed at 32 kHz): per-sample smoothing
 *    coefficients are converted, c' = 1 - (1 - c)^(32000 / rate), the
 *    effects run at rate / 2 with delay lines scaled from their 16 kHz
 *    lengths, and the 512 ms tape limit is kept.
 *  - render in on-chip SRAM, no calls in the per-sample loops but the
 *    filter.
 * At 32 kHz it follows the SDK float code sample by sample (host test).
 */
#include <string.h>
#include "xeng.h"
#include "dsplib.h"
#include "cfint.h"
#include "trance_riffs.h"

#if defined(__mcoldfire__)
#define TR_CODE __attribute__((section(".ovl.text"), noinline, optimize("O2", "no-tree-loop-distribute-patterns")))   /* SRAM0 while TRANCE plays (tools/mkld.py); -O2: -Os spills the loops' registers */
#define TR_DATA __attribute__((section(".ovl.data"), aligned(4)))
#define COLD    __attribute__((noinline))                /* rarely: stays in SDRAM */
#define WARM    __attribute__((section(".ovl.text"), noinline))   /* once per block: in the SRAM0 overlay too, at -Os
                                                         * (from SDRAM every block refilled its I-cache lines: code in SRAM
                                                         * is worth 10-25 % on the chip, PORTING.md rule 23) */
#else
#define COLD
#define WARM
#define TR_CODE
#define TR_DATA
#endif

#define ONE20  (1 << 20)
#define ONE30  (1 << 30)
#define VOICES 16                                  /* the pool: the Polyphony setting (XC_VOICES) picks how many */
#define VOICES_SDK 4                               /* the SDK's, until the UI says */
#define SAWS   7
#define NPARA  3                                    /* a paraphonic voice's notes over the first (tracker chords: 4) */
#define BLOCK  64                                   /* control rate = rate / 64, as the SDK's */
#define ESTEP_SH 3
#define ESTEP  (1 << ESTEP_SH)                      /* the amp envelope's step, samples */
#define TAPE   16384                                /* tape: 512 ms at up to 32 kHz effects rate */

/* ---------------------------------------------------------------- */
/* the values the menu edits (the SDK's V[]) */
enum {
    MODE, DETUNE, SPREAD, SUB, OCTAVE, GLIDE,
    GATE, GATE_DEPTH, LFO_RATE, LFO_CUT,
    CUT, RES, F_ENV, F_A, F_D, F_S,
    A_A, A_D, A_S, A_R, VOLUME,
    PLAY, RIFF_N, BPM, LATCH, ARP_OCT,
    D_TIME, D_FB, D_MIX, R_SIZE, R_MIX,
    F_R,                                            /* not the SDK's (its filter release is A_R) */
    NOISE,                                          /* not the SDK's: white noise into the voice (JP-8000 style) */
    NV
};
static int16_t V[NV + 1];                           /* + the preset number */
#define PRESET_V NV

enum { OSC_SUPER, OSC_SAW, OSC_SQUARE };
enum { PLAY_OFF, PLAY_RIFF, PLAY_UP, PLAY_DOWN, PLAY_UPDOWN, PLAY_TRACKER };   /* tracker: TRACK EDIT plays it (ui/jtrk.c) */
enum { R_UPLIFT, R_OFFBT, R_ROLL, R_ACID, R_PLUCK, R_ANTHEM, R_STABS, R_PAD };

static const int16_t PRESETS[][NV] = {
    /* mode det spr sub oct gld | gate dep lfo >cut | cut res env  a  d  s |  a  d   s  r vol | play riff bpm lat ao | dt fb mix rs rm  fr */
    {OSC_SUPER, 45, 85,  0, 0, 30,   0, 100, 30,  0,  78, 10, 15,  0, 60, 60,  5, 60, 100, 45, 80, PLAY_RIFF, R_UPLIFT, 138, 0, 2,  2, 45, 35, 60, 30, 45},
    {OSC_SUPER, 30, 80,  0, 0, 30,   0, 100, 30,  0,  38, 15, 62,  0, 46,  0,  0, 52,   0, 45, 85, PLAY_RIFF, R_PLUCK,  138, 0, 2,  2, 50, 45, 65, 35, 45},
    {OSC_SUPER, 55, 90, 20, 0, 45,   0, 100, 25, 10,  70, 10, 20, 30, 65, 70, 30, 60, 100, 55, 80, PLAY_RIFF, R_ANTHEM, 138, 0, 2,  3, 50, 40, 75, 45, 55},
    {OSC_SAW,    0,  0,  0, -1, 40,  0, 100, 30,  0,  34, 82, 55,  0, 42,  0,  0, 50,  60, 30, 80, PLAY_RIFF, R_ACID,   138, 0, 1,  2, 40, 25, 40, 15, 30},
    {OSC_SUPER, 60, 95, 15, 0, 30,   3, 100, 20, 15,  66, 12,  0, 40, 60, 100, 45, 60, 100, 60, 80, PLAY_RIFF, R_PAD,    138, 0, 2,  2, 45, 30, 80, 45, 60},
    {OSC_SUPER, 40, 85,  0, 0, 30,   0, 100, 30,  0,  50, 10, 45,  0, 50,  0,  0, 55,   0, 48, 80, PLAY_RIFF, R_STABS,  138, 0, 2,  2, 50, 40, 70, 40, 48},
    {OSC_SAW,    0,  0, 70, -1, 30,  0, 100, 30,  0,  40, 20, 40,  0, 45, 20,  0, 50,  70, 30, 85, PLAY_RIFF, R_OFFBT,  138, 0, 1,  1, 20,  0, 30,  8, 30},
    {OSC_SQUARE, 0,  0, 40, -1, 30,  0, 100, 30,  0,  42, 30, 45,  0, 40,  0,  0, 45,  40, 28, 85, PLAY_RIFF, R_ROLL,   138, 0, 1,  1, 25, 10, 30, 10, 28},
    {OSC_SUPER, 35, 80,  0, 0, 30,   0, 100, 30,  0,  55, 15, 45,  0, 48,  0,  0, 50,  20, 45, 80, PLAY_UP,   R_UPLIFT, 138, 0, 2,  2, 50, 45, 65, 35, 45},
};
#define PRESET_COUNT ((int)(sizeof PRESETS / sizeof PRESETS[0]))
static const char *const PRESET_NAMES[PRESET_COUNT] = {
    "SUPER", "PLUCK", "ANTHEM", "ACID", "GATED", "STABS", "BASS", "ROLLER", "ARP",
};

static const uint16_t GATES[] = {0xFFFF, 0xAAAA, 0xBBBB, 0x7777, 0x9292, 0xDB6D, 0xEEEE, 0x8888};
static const char *const GATE_NAMES[] = {"off", "8ths", "gallop", "pump", "3-3-2", "synco", "chop", "4ths"};
static const char *const MODES[] = {"super", "saw", "square"};
static const char *const PLAYS[] = {"off", "riff", "up", "down", "updown", "tracker"};
static const char *const ONOFF[] = {"off", "on"};
static const char *const RIFF_NAMES[] = {"UPLIFT", "OFFBT", "ROLL", "ACID", "PLUCK", "ANTHEM", "STABS", "PAD"};

static const struct xeng_item SOUND_ITEMS[] = {
    {"preset", PRESET_V, 0, PRESET_COUNT - 1, PRESET_NAMES}, {"osc", MODE, 0, 2, MODES},
    {"detune", DETUNE, 0, 100, 0}, {"spread", SPREAD, 0, 100, 0}, {"sub", SUB, 0, 100, 0},
    {"noise", NOISE, 0, 100, 0}, {"octave", OCTAVE, -2, 2, 0}, {"glide", GLIDE, 0, 100, 0},
};
static const struct xeng_item GATE_ITEMS[] = {
    {"pattern", GATE, 0, 7, GATE_NAMES}, {"depth", GATE_DEPTH, 0, 100, 0},
    {"lfo rate", LFO_RATE, 0, 100, 0}, {"lfo>cut", LFO_CUT, 0, 100, 0},
};
static const struct xeng_item FILTER_ITEMS[] = {
    {"cutoff", CUT, 0, 100, 0}, {"resonance", RES, 0, 100, 0}, {"env amt", F_ENV, 0, 100, 0},
    {"attack", F_A, 0, 100, 0}, {"decay", F_D, 0, 100, 0}, {"sustain", F_S, 0, 100, 0},
    {"release", F_R, 0, 100, 0},
};
static const struct xeng_item AMP_ITEMS[] = {
    {"attack", A_A, 0, 100, 0}, {"decay", A_D, 0, 100, 0}, {"sustain", A_S, 0, 100, 0},
    {"release", A_R, 0, 100, 0}, {"volume", VOLUME, 0, 100, 0},
};
static const struct xeng_item RIFF_ITEMS[] = {
    {"play", PLAY, 0, 5, PLAYS}, {"riff", RIFF_N, 0, RIFF_COUNT - 1, RIFF_NAMES}, {"bpm", BPM, 100, 180, 0},
    {"latch", LATCH, 0, 1, ONOFF}, {"arp oct", ARP_OCT, 1, 3, 0},
};
/* EQ: the sends to the DSP effect, the preset's (D_TIME, D_FB, R_SIZE: the
 * SDK's own delay / reverb, host test only) */
static const struct xeng_item MIX_ITEMS[] = {
    {"rev send", R_MIX, 0, 100, 0}, {"dly send", D_MIX, 0, 100, 0},
};
/* the panel as the JT-4000 engine's (KNOB_ASSIGN.md): REVERB 1 / 2 the
 * sends, 3..8 the JT's PAN filter / modulation block (cutoff, resonance,
 * env amt, LFO speed, LFO amount, portamento); faders 1..4 the filter
 * envelope, 5..8 the amp envelope */
static const struct xeng_item REV_KNOBS[] = {
    {"rev send", R_MIX, 0, 100, 0}, {"dly send", D_MIX, 0, 100, 0},
    {"cutoff", CUT, 0, 100, 0}, {"resonance", RES, 0, 100, 0}, {"env amt", F_ENV, 0, 100, 0},
    {"lfo rate", LFO_RATE, 0, 100, 0}, {"lfo>cut", LFO_CUT, 0, 100, 0}, {"glide", GLIDE, 0, 100, 0},
};
static const struct xeng_item FADERS[] = {
    {"f attack", F_A, 0, 100, 0}, {"f decay", F_D, 0, 100, 0}, {"f sustain", F_S, 0, 100, 0}, {"f release", F_R, 0, 100, 0},
    {"attack", A_A, 0, 100, 0}, {"decay", A_D, 0, 100, 0}, {"sustain", A_S, 0, 100, 0}, {"release", A_R, 0, 100, 0},
};
#define PAGE(title, items) {title, items, (int)(sizeof items / sizeof items[0]), 0, 0}
static const struct xeng_page PAGES[] = {
    PAGE("SOUND", SOUND_ITEMS), PAGE("GATE", GATE_ITEMS), PAGE("FILTER", FILTER_ITEMS),
    PAGE("AMP", AMP_ITEMS), PAGE("RIFF", RIFF_ITEMS), PAGE("MIX", MIX_ITEMS),
};

/* ---------------------------------------------------------------- */
/* integer maths for the setup (no FPU) */
COLD static int32_t mul_sh(int32_t a, int32_t b, int sh)    /* (a * b) >> sh, 1 <= sh <= 32, towards 0 */
{
    uint32_t ua = a < 0 ? 0u - (uint32_t)a : (uint32_t)a, ub = b < 0 ? 0u - (uint32_t)b : (uint32_t)b;
    uint32_t hi = dsp_umulh(ua, ub), lo = ua * ub;
    uint32_t r = sh == 32 ? hi : (hi << (32 - sh)) | (lo >> sh);
    return (a ^ b) < 0 ? -(int32_t)r : (int32_t)r;
}

/* the same on the EMAC (fractional mode: EMAC_FRAC), for the block's control (svf_coefs, saw_incs) */
#define mul_she(a, b, sh) cf_esmulshz((a), (b), (sh))

static uint32_t exp2_q(int32_t x_q16, int q)        /* 2^(x / 65536) in Q q (saturates) */
{
    int32_t n = x_q16 >> 16, s;
    uint32_t m = dsp_exp2_frac((uint32_t)x_q16 & 0xffff);     /* 2^frac x 2^31 */
    s = 31 - q - n;
    if (s <= 0) return 0xffffffffu;
    if (s >= 32) return 0;
    return m >> s;
}

static int32_t log2_q16(uint32_t y_q30)              /* log2(y / 2^30), y > 0 */
{
    int32_t r = 0, b;
    while (y_q30 < ONE30) { y_q30 <<= 1; r -= 65536; }
    while (y_q30 >= 0x80000000u) { y_q30 >>= 1; r += 65536; }
    for (b = 32768; b; b >>= 1) {                    /* fraction bits by squaring */
        y_q30 = dsp_umulh(y_q30, y_q30) << 2;
        if (y_q30 >= 0x80000000u) { y_q30 >>= 1; r += b; }
    }
    return r;
}

static uint32_t sr;                                  /* sample rate */
static uint32_t fxr;                                 /* effects rate = sr / 2 */

/* a smoother's per-step coefficient c (Q30) at base_rate, for rate */
static int32_t coef_rate(int32_t c_q30, uint32_t base_rate, uint32_t rate)
{
    int32_t l;
    if (c_q30 >= ONE30) return ONE30 - 1;
    l = log2_q16((uint32_t)(ONE30 - c_q30));        /* < 0 */
    l = mul_sh(l, (int32_t)((base_rate << 15) / rate), 15);
    return ONE30 - (int32_t)exp2_q(l, 30);
}

/* the SDK's ms_from: 0..100 -> 2^(v * 0.13) ms (1 ms .. 8 s), Q16 */
static uint32_t ms_q16(int v) { return exp2_q((v * 851968 + 50) / 100, 16); }

/* the SDK's glide(): 1 / (1 + ms x rate / 3000), Q30; rate = sr / div */
static int32_t glide_q30(uint32_t msq16, uint32_t div)
{
    uint32_t hi = dsp_umulh(msq16, sr), lo = msq16 * sr;          /* ms x sr, Q16 */
    uint32_t d = dsp_udiv64(hi, lo, 3000u * 16u * div) + 4096;    /* 1 + ms x rate / 3000, Q12 */
    uint32_t q = dsp_udiv64(1u << 10, 0, d);                      /* 2^42 / d */
    return q >= (uint32_t)ONE30 ? ONE30 - 1 : (int32_t)q;
}

/* (x * c) >> 30, c in 0..2^30 */
static inline int32_t mulq30(int32_t x, int32_t c);

/* a per-sample smoother's coefficient c for one step of ESTEP samples:
 * 1 - (1 - c)^ESTEP, Q30 */
static int32_t coef_step(int32_t c)
{
    int32_t k = ONE30 - c;
    int j;
    for (j = 0; j < ESTEP_SH; j++) k = mul_sh(k, k, 30);
    return ONE30 - k;
}

/* (x * c) >> 30 towards zero, c in 0..2^30: on the EMAC (kernel cfint.h's cf_esmulshz, word for word
 * dsp_umulh's form: one mac.l and one muls.l for its four muls.l; 6 a sample in fx and reverb_next).
 * mulq30, mulq30r and mul_she need the EMAC's fractional mode: tr_render and tr_trk_note set it (EMAC_FRAC)
 * for their whole run, the only ways in (the init's coef_* use mul_sh, in C). On the PC: the C models. */
#define EMAC_FRAC(call) do { uint32_t m_ = cf_emac_frac(); call; cf_emac_restore(m_); } while (0)
static inline int32_t mulq30(int32_t x, int32_t c)
{
    if (c >= ONE30) return x;
    return cf_esmulshz(x, c, 30);
}

/* the same, rounded: for the envelopes and glides, whose steps get down to a
 * few units and would otherwise lag the float original's */
static inline int32_t mulq30r(int32_t x, int32_t c)   /* |x| < 2^31: round(|x| c / 2^30) with x's sign */
{
    int32_t ux, r;
    if (c >= ONE30) return x;
    ux = x < 0 ? -x : x;
    r = cf_esmulsh(ux, c, 30) + (int32_t)((uint32_t)ux * (uint32_t)c >> 29 & 1u);   /* + the half: bit 29 */
    return x < 0 ? -r : r;
}

/* the SDK's jt_softclip, Q20: x (1.5 - 0.5 x^2), +-1 beyond */
static inline __attribute__((always_inline)) int32_t softclip20(int32_t x)
{
    int32_t a, a2;
    if (x >= ONE20) return ONE20;
    if (x <= -ONE20) return -ONE20;
    a = x >> 5;                                      /* Q15 */
    a2 = (a * a) >> 15;
    return ((a * (49152 - (a2 >> 1))) >> 15) * 32;
}

/* ---------------------------------------------------------------- */
/* engine state (audio side) */
struct env { int32_t level, hold, hold_d; uint8_t stage; }; /* level Q30; 0 idle 1 att 2 dec/sus 3 rel,
                                                     * 4 = sustain where a step rounds to 0 (at that s, d) */

struct voice {
    uint32_t ph[SAWS], subph, nz;                    /* nz: the noise's LCG */
    int32_t g, dg;                                   /* VCA gain (amp env x level), Q30, and its step */
    uint8_t eleft;                                   /* samples to the next amp envelope step */
    int32_t note, target;                            /* Q16 semitones */
    int32_t level;                                   /* Q15 */
    uint32_t age;
    struct env amp, fenv;
    struct flt_svf k;                                /* this block's filter coefficients */
    uint32_t inc[SAWS], subinc;                      /* this block's oscillator increments */
    uint32_t inc0;                                   /* ... computed from this pitch and detune */
    int32_t det;
    int32_t st[2];                                   /* SVF state */
    int16_t key;                                     /* -1 = released */
    uint8_t fast;                                    /* the CPU guard's: a fast release */
    /* paraphonic: a tracker chord's other notes, oscillators only (this
     * voice's filter, envelopes and VCA) */
    uint8_t nm;                                      /* how many */
    uint8_t mheld;                                   /* bit j: mkey[j] still held */
    int16_t mkey[NPARA];
    uint32_t mph[NPARA][SAWS], minc[NPARA][SAWS], minc0[NPARA];
};

/* derived from V by apply() (the SDK's P), copied by the render at a block start */
struct params {
    int32_t detune;                                  /* Q31 x spread */
    int32_t centre, side, sub, noise;                /* Q15 */
    int32_t octave;                                  /* Q16 semitones */
    int32_t glide;                                   /* Q30 per block */
    int32_t cut_note, env_amount, lfo_cut;           /* Q16 semitones */
    int32_t k12;                                     /* SVF damping, Q12 */
    int32_t gate_open, gate_closed;                  /* Q30 */
    int32_t gain;                                    /* 0.3 x volume, Q15 */
    uint32_t tick_len;                               /* samples per 32nd, Q8 */
    int32_t delay;                                   /* effects samples, Q16 */
    int32_t feedback, delay_mix, reverb_mix;         /* Q15 */
    int32_t rv_g, rv_keep;                           /* reverb: line gain Q15, damping Q30 */
    uint32_t lfo_inc;                                /* per block */
    int32_t ea, ed, es, er;                          /* amp env: per ESTEP samples Q30, sustain Q30 */
    int32_t fa, fd, fs, fr;                          /* filter env: per block */
    uint16_t gate;
    uint8_t mode;
};

static struct params P TR_DATA, Pn;
static volatile uint8_t p_new;

static struct voice voice[VOICES] TR_DATA;
static uint8_t nvoices TR_DATA = VOICES_SDK;       /* in use (audio side) */
static uint32_t voice_clock;
static uint32_t blk_count;                           /* render blocks: an instant (tracker chords) */
static uint32_t lfo_ph;

/* rate-converted smoothers (Q30) */
static int32_t c_gate, c_dly, c_tone;

/* ---- the sequencer (as the SDK's) ---- */
#define HELD_MAX 8
static struct {
    uint8_t held[HELD_MAX];
    uint8_t count, fingers, root, running;
    uint32_t tick;
    struct { uint8_t key, left; } on[8];
    int8_t arp_pos, arp_dir;
    uint8_t last_key;
} seq;
static uint32_t tick_acc;                            /* Q8 samples */
static uint32_t trk_tick;                            /* tracker mode: its tempo's 32nd (Q8 samples), 0 = V[BPM]'s */
static int trk_bpm;

static int32_t master = 32767;                       /* Q15 */

/* ---- command queue: UI task -> render ---- */
#define QN 64
static struct { uint8_t cmd; int16_t a, b; } q[QN];
static volatile uint8_t q_w, q_r;

/* ---------------------------------------------------------------- */
/* oscillators: band-limited steps as the SDK's blep(), (1 - dist/dt)^2 */
static inline int32_t blep20(uint32_t dist, uint32_t d)     /* d = inc >> 15 */
{
    uint32_t t = dist / d;
    int32_t u = 32768 - (int32_t)(t > 32768 ? 32768 : t);
    return ((u * u) >> 15) << 5;
}

static inline int32_t saw20(uint32_t p, uint32_t inc, uint32_t d)
{
    int32_t s = (int32_t)(p ^ 0x80000000u) >> 11;
    if (d) {
        if (p < inc) s += blep20(p, d);
        else if (0u - p < inc) s -= blep20(0u - p, d);
    }
    return s;
}

/* o[i * stride] += (saw20 - the naive saw) x gain (Q15, 32768 = 1), on the
 * samples i < n (phase p0 + i inc) where saw20 adds a BLEP: p < inc or
 * 0 - p < inc */
TR_CODE static void saw_edges(int32_t *o, int stride, uint32_t n, uint32_t p, uint32_t inc, uint32_t d, int32_t gain)
{
    uint32_t i = 0, j, dist;
    if (!d) return;
    while (i < n) {
        if (p < inc) {                                   /* just after an edge */
            o[i * stride] += dsp_mulq15(saw20(p, inc, d) - (((int32_t)p >> 11) ^ (int32_t)0xfff00000), gain);
            i++;
            p += inc;
            continue;
        }
        dist = 0u - p;                                   /* > 0: to the next edge */
        j = (dist - 1) / inc;                            /* samples until the last one before it */
        i += j;
        p += j * inc;
        if (i >= n) break;
        if (0u - p < inc)
            o[i * stride] += dsp_mulq15(saw20(p, inc, d) - (((int32_t)p >> 11) ^ (int32_t)0xfff00000), gain);
        i++;
        p += inc;
    }
}

/* ---- the supersaw and the VCA: C models of eng/trance_cf.S (EMAC), bit
 * for bit (32-bit arithmetic: no 64-bit in libgcc here) ---- */
static inline int32_t mul_hi(int32_t a, int32_t b)   /* the signed 64-bit product's upper word */
{
    uint32_t h = dsp_umulh((uint32_t)a, (uint32_t)b);
    if (a < 0) h -= (uint32_t)b;
    if (b < 0) h -= (uint32_t)a;
    return (int32_t)h;
}
static inline int32_t mac23(int32_t a, int32_t b)    /* a MAC.L's term: floor(a b / 2^23) (fits: |a b| < 2^54) */
{
    return (int32_t)(((uint32_t)mul_hi(a, b) << 9) | (((uint32_t)a * (uint32_t)b) >> 23));
}
static inline int32_t mac31(int32_t a, int32_t b)    /* one MAC.L read back: floor(a b / 2^31) */
{
    return (int32_t)(((uint32_t)mul_hi(a, b) << 1) | (((uint32_t)a * (uint32_t)b) >> 31));
}

/* the 7 naive saws x their gains (bc, bs: Q15 << 5) into t[0], t[2], ...
 * (add: added to them) */
void tr_super_c(int32_t *t, uint32_t n, uint32_t *ph, const uint32_t *inc, int32_t bc, int32_t bs, int add)
{
    int32_t q[SAWS];
    int k;
    for (k = 0; k < SAWS; k++) q[k] = (int32_t)(ph[k] ^ 0x80000000u);
    for (; n; n--, t += 2) {
        int32_t acc = mac23(q[0], bc);                   /* < 2^28 each: the sum fits */
        for (k = 1; k < SAWS; k++) acc += mac23(q[k], bs);
        if (add) *t += acc >> 8; else *t = acc >> 8;
        for (k = 0; k < SAWS; k++) q[k] = (int32_t)((uint32_t)q[k] + inc[k]);
    }
    for (k = 0; k < SAWS; k++) ph[k] = (uint32_t)q[k] ^ 0x80000000u;
}

/* the filtered voice t[0], t[2], ... into mx[0..n) with the amp envelope's
 * gain ramp (Q30): a new step (dg = *edg++) every ESTEP frames */
void tr_vca_c(const int32_t *t, int32_t *mx, uint32_t n, int32_t g, int32_t dg, uint32_t left, const int32_t *edg)
{
    uint32_t g2 = (uint32_t)g * 2, dg2 = (uint32_t)dg * 2;
    for (; n; n--, t += 2) {
        if (!left) { dg2 = (uint32_t)*edg++ * 2; left = ESTEP; }
        left--;
        g2 += dg2;
        *mx++ += mac31((int32_t)((uint32_t)*t << 2), (int32_t)g2);
    }
}

/* the SVF low-pass (the kernel's, EMAC or C) then the VCA; t overwritten */
void tr_svf_vca_c(int32_t *t, int32_t *mx, uint32_t n, int32_t *st, const struct flt_svf *k,
                  int32_t g, int32_t dg, uint32_t left, const int32_t *edg)
{
    flt_svf(t, n, st, k, FSVF_LPF);
    tr_vca_c(t, mx, n, g, dg, left, edg);
}

typedef void (*tr_super_fn)(int32_t *, uint32_t, uint32_t *, const uint32_t *, int32_t, int32_t, int);
typedef void (*tr_svf_vca_fn)(int32_t *, int32_t *, uint32_t, int32_t *, const struct flt_svf *,
                              int32_t, int32_t, uint32_t, const int32_t *);
#if defined(__mcoldfire__)
void tr_super_emac(int32_t *t, uint32_t n, uint32_t *ph, const uint32_t *inc, int32_t bc, int32_t bs, int add);
void tr_svf_vca_emac(int32_t *t, int32_t *mx, uint32_t n, int32_t *st, const struct flt_svf *k,
                     int32_t g, int32_t dg, uint32_t left, const int32_t *edg);
_Static_assert(ESTEP == 8, "trance_cf.S: tr_svf_vca_emac's step is 8 frames");
#endif
#if defined(__mcoldfire__) && !defined(CF_NO_EMAC) && !defined(XBENCH)   /* (XBENCH: the C models, trance_bench_emac) */
static tr_super_fn tr_super TR_DATA = tr_super_emac;   /* the EMAC loops: checked on the chip (OPTIMIZATIONS.md §2c) */
static tr_svf_vca_fn tr_svf_vca TR_DATA = tr_svf_vca_emac;
#else
static tr_super_fn tr_super TR_DATA = tr_super_c;
static tr_svf_vca_fn tr_svf_vca TR_DATA = tr_svf_vca_c;
#endif

static inline int32_t square20(uint32_t p, uint32_t inc, uint32_t d)
{
    int32_t s = p < 0x80000000u ? ONE20 : -ONE20;
    if (d) {
        uint32_t h = p + 0x80000000u;
        if (p < inc) s -= blep20(p, d);
        else if (0u - p < inc) s += blep20(0u - p, d);
        if (h < inc) s += blep20(h, d);
        else if (0u - h < inc) s -= blep20(0u - h, d);
    }
    return s;
}

/* ---------------------------------------------------------------- */
/* envelopes (the SDK's jt_env_next) */
static inline int32_t env_next(struct env *e, int32_t a, int32_t d, int32_t s, int32_t r)
{
    switch (e->stage) {
    case 1:
        e->level += mulq30r((int32_t)(1.2 * ONE30) - e->level, a);
        if (e->level >= ONE30) { e->level = ONE30; e->stage = 2; }
        break;
    case 4:                                          /* the same as 2, which would add 0: skip the multiply */
        if (s == e->hold && d == e->hold_d) break;
        e->stage = 2;
        /* fall through */
    case 2: {
        int32_t st = mulq30r(s - e->level, d);
        if (!st) { e->stage = 4; e->hold = s; e->hold_d = d; }
        e->level += st;
        break;
    }
    case 3:
        e->level -= mulq30r(e->level, r);
        if (e->level < (int32_t)(0.0003 * ONE30)) { e->level = 0; e->stage = 0; }
        break;
    }
    return e->level;
}

static void env_gate(struct env *e, int on)
{
    if (on) e->stage = 1;
    else if (e->stage) e->stage = 3;
}

/* ---------------------------------------------------------------- */
/* voices */
static void voice_ctl(struct voice *x);
static void saw_incs(uint32_t *inc, uint32_t inc0);

static int voice_on(int key, int velocity, int slide)     /* the voice, -1 = a slide */
{
    int i, best = 0;
    uint32_t score, best_score = 0xffffffffu;
    struct voice *x;
    if (slide)
        for (i = 0; i < nvoices; i++)
            if (voice[i].key >= 0 && voice[i].age == voice_clock) {
                voice[i].target = key << 16;
                voice[i].key = (int16_t)key;
                return -1;
            }
    for (i = 0; i < nvoices; i++) {                   /* silent, else quietest released, else oldest */
        x = &voice[i];
        if (x->amp.stage == 0) score = 0;
        else if (x->key < 0) score = 1 + (uint32_t)x->amp.level;
        else score = 0x80000000u + (x->age & 0x3fffffff);
        if (score < best_score) { best_score = score; best = i; }
    }
    x = &voice[best];
    if (!x->amp.stage) {                             /* silent: the block's loop left its pitch and filter: */
        x->g = x->dg = 0;                            /* this block's, as the SDK's (from the note before) */
        x->eleft = 0;
        voice_ctl(x);
    }
    x->note = x->target = key << 16;
    x->key = (int16_t)key;
    x->level = 11469 + 21298 * velocity / 127;       /* 0.35 + 0.65 v / 127, < 1: the VCA's 2 g (Q31) fits */
    x->age = ++voice_clock;
    x->fast = 0;
    x->nm = x->mheld = 0;
    env_gate(&x->amp, 1);
    env_gate(&x->fenv, 1);
    return best;
}

/* a tracker chord's note into voice v, started at the same instant:
 * oscillators only (paraphonic) */
static void voice_join(struct voice *x, int key)
{
    int j = x->nm++;
    x->mkey[j] = (int16_t)key;
    x->mheld |= (uint8_t)(1 << j);
    x->minc0[j] = dsp_pitch_inc((key << 16) + P.octave);
    saw_incs(x->minc[j], x->minc0[j]);
}

static void voice_off(int key)
{
    int i, j;
    for (i = 0; i < nvoices; i++) {
        struct voice *x = &voice[i];
        int was = x->key >= 0 || x->mheld;
        if (x->key == key) x->key = -1;
        for (j = 0; j < x->nm; j++) if (x->mkey[j] == key) x->mheld &= (uint8_t)~(1 << j);
        if (was && x->key < 0 && !x->mheld) {                    /* a chord: its last note released */
            env_gate(&x->amp, 0);
            env_gate(&x->fenv, 0);
        }
    }
}

/* ---------------------------------------------------------------- */
/* the sequencer */
static void seq_note(int key, int velocity, int len, int slide)
{
    int i, slot = -1;
    if (key < 0 || key > 127) return;
    if (slide)
        for (i = 0; i < 8; i++)
            if (seq.on[i].left && seq.on[i].key == seq.last_key) slot = i;
    if (slot < 0) {
        slide = 0;
        for (i = 0; i < 8 && slot < 0; i++) if (!seq.on[i].left) slot = i;
        if (slot < 0) return;
    }
    seq.on[slot].key = (uint8_t)key;
    seq.on[slot].left = (uint8_t)len;
    seq.last_key = (uint8_t)key;
    voice_on(key, velocity, slide);
}

static void seq_silence(void)
{
    int i;
    for (i = 0; i < 8; i++)
        if (seq.on[i].left) { seq.on[i].left = 0; voice_off(seq.on[i].key); }
}

COLD static void seq_tick(void)
{
    int i;
    for (i = 0; i < 8; i++)
        if (seq.on[i].left && --seq.on[i].left == 0) voice_off(seq.on[i].key);
    if (!seq.running || (seq.tick & 1)) return;      /* notes start on 16ths */

    if (V[PLAY] == PLAY_RIFF) {
        const riff_t *r = &RIFFS[V[RIFF_N] < RIFF_COUNT ? V[RIFF_N] : 0];
        unsigned step = (seq.tick / 2) % r->steps, k;
        for (k = 0; k < r->count; k++) {
            const riff_ev_t *e = &r->ev[k];
            if (e->step != step) continue;
            seq_note(seq.root + e->note, (e->flags & RIFF_ACCENT) ? 127 : 92, e->len, e->flags & RIFF_SLIDE);
        }
    } else if (seq.count) {                          /* arpeggio over the held keys, lowest first */
        uint8_t sorted[HELD_MAX];
        int n = seq.count, span = n * V[ARP_OCT], j;
        for (i = 0; i < n; i++) {
            for (j = i; j > 0 && sorted[j - 1] > seq.held[i]; j--) sorted[j] = sorted[j - 1];
            sorted[j] = seq.held[i];
        }
        if (V[PLAY] == PLAY_UP) seq.arp_pos = (int8_t)((seq.arp_pos + 1) % span);
        else if (V[PLAY] == PLAY_DOWN) seq.arp_pos = (int8_t)((seq.arp_pos + span - 1) % span);
        else if (span > 1) {
            if (seq.arp_pos + seq.arp_dir >= span || seq.arp_pos + seq.arp_dir < 0) seq.arp_dir = (int8_t)-seq.arp_dir;
            seq.arp_pos = (int8_t)(seq.arp_pos + seq.arp_dir);
        } else seq.arp_pos = 0;
        if (seq.arp_pos >= span) seq.arp_pos = 0;
        seq_note(sorted[seq.arp_pos % n] + 12 * (seq.arp_pos / n), (seq.tick & 7) ? 92 : 127, 1, 0);
    }
}

static void key_down(int key, int velocity)
{
    if (V[PLAY] == PLAY_OFF || V[PLAY] == PLAY_TRACKER) {      /* tracker: the pads play straight */
        voice_on(key, velocity, 0);
        return;
    }
    if (V[LATCH] && !seq.fingers) seq.count = 0;
    if (seq.count < HELD_MAX) seq.held[seq.count++] = (uint8_t)key;
    seq.fingers++;
    seq.root = (uint8_t)key;
    if (!seq.running) {
        seq.running = 1;
        seq.tick = 0;
        seq.arp_pos = -1;
        seq.arp_dir = 1;
        tick_acc = P.tick_len;
    }
}

static void key_up(int key)
{
    int i, n = 0;
    if (V[PLAY] == PLAY_OFF || V[PLAY] == PLAY_TRACKER) {
        voice_off(key);
        return;
    }
    if (seq.fingers) seq.fingers--;
    if (!V[LATCH]) {
        for (i = 0; i < seq.count; i++) if (seq.held[i] != key) seq.held[n++] = seq.held[i];
        seq.count = (uint8_t)n;
        if (!n) { seq.running = 0; seq_silence(); }
        else seq.root = seq.held[n - 1];
    }
}

static void stop_all(void)
{
    int i;
    seq.running = 0;
    seq.count = seq.fingers = 0;
    seq_silence();
    for (i = 0; i < nvoices; i++) if (voice[i].key >= 0) voice_off(voice[i].key);
}

/* ---------------------------------------------------------------- */
/* effects: tape delay and reverb at the effects rate (sr / 2) */
static int16_t tape_buf[TAPE];
static uint32_t tape_w;
static int32_t dly_now, dly_tone;                    /* Q16 samples, Q20 */
static int32_t tape_max;                             /* Q16: 512 ms */

static inline int16_t to_i16(int32_t x20)
{
    int32_t v = x20 >> 5;
    return (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v);
}

static inline int32_t tape_read(int32_t d_q16)
{
    uint32_t whole, i;
    int32_t frac, a, b;
    if (d_q16 < 65536) d_q16 = 65536;
    if (d_q16 > (int32_t)((TAPE - 2) << 16)) d_q16 = (TAPE - 2) << 16;
    whole = (uint32_t)d_q16 >> 16;
    frac = (d_q16 & 0xffff) >> 1;                    /* Q15 */
    i = (tape_w - whole) & (TAPE - 1);
    a = tape_buf[i];
    b = tape_buf[(i - 1) & (TAPE - 1)];
    return a * 32 + (((b - a) * frac) >> 10);      /* Q20 */
}

#define AP1 89
#define AP2 131
static const uint16_t LINE16[4] = {443, 577, 691, 809};     /* lengths at 16 kHz */
#define LMAX(n) ((n) * 3 / 2 + 2)                   /* room up to a 24 kHz effects rate */
static int16_t ap1[LMAX(AP1)], ap2[LMAX(AP2)];
static int16_t line0[LMAX(443)], line1[LMAX(577)], line2[LMAX(691)], line3[LMAX(809)];
static int16_t *const LINES[4] = {line0, line1, line2, line3};
static struct {
    int32_t lp[4];                                   /* Q20 */
    uint32_t lfo, lfo_inc;
    int32_t wob_c, wob_d;                            /* 4 and 3.5 samples at 16 kHz, scaled, Q16 */
    uint16_t w[6], len[4], ap1n, ap2n;
} rv;

static inline int32_t allpass(int16_t *buf, uint16_t *w, int len, int32_t x)
{
    int32_t z = buf[*w] * 32, v = x + dsp_mulq15(z, 19661);    /* 0.6 */
    buf[*w] = to_i16(v);
    if (++*w >= len) *w = 0;
    return z - dsp_mulq15(v, 19661);
}

static int32_t reverb_next(int32_t x)
{
    int32_t o[4], sum = 0, wob;
    int i;
    x = allpass(ap1, &rv.w[4], rv.ap1n, dsp_mulq15(x, 9830));  /* x 0.3 */
    x = allpass(ap2, &rv.w[5], rv.ap2n, x);
    rv.lfo += rv.lfo_inc;
    wob = rv.wob_c + dsp_mulq15(rv.wob_d, dsp_sin(rv.lfo));   /* Q16 samples */
    for (i = 0; i < 4; i++) {
        int len = rv.len[i], w = rv.w[i];
        if (i & 1) {
            o[i] = LINES[i][w] * 32;
        } else {
            int32_t d = i ? wob : 2 * rv.wob_c - wob, frac;
            int whole = d >> 16, a, b;
            frac = (d & 0xffff) >> 1;
            a = w + whole;
            if (a >= len) a -= len;
            b = a + 1;
            if (b >= len) b -= len;
            o[i] = LINES[i][a] * 32 + (((LINES[i][b] - LINES[i][a]) * frac) >> 10);
        }
        sum += o[i];
    }
    sum >>= 1;
    for (i = 0; i < 4; i++) {
        rv.lp[i] += mulq30(o[i] - sum - rv.lp[i], P.rv_keep);
        LINES[i][rv.w[i]] = to_i16(x + dsp_mulq15(rv.lp[i], P.rv_g));
        if (++rv.w[i] >= rv.len[i]) rv.w[i] = 0;
    }
    return (o[0] - o[1] + o[2] - o[3]) >> 1;
}

static int32_t fx(int32_t in)
{
    int32_t want = P.delay > tape_max ? tape_max : P.delay, d, wet;
    dly_now += mulq30(want - dly_now, c_dly);
    d = tape_read(dly_now);
    dly_tone += mulq30(d - dly_tone, c_tone);
    tape_buf[tape_w] = to_i16(in + dsp_mulq15(dly_tone, P.feedback));
    tape_w = (tape_w + 1) & (TAPE - 1);
    wet = dsp_mulq15(d, P.delay_mix);
    return wet + dsp_mulq15(reverb_next(in + wet), P.reverb_mix);
}

/* ---------------------------------------------------------------- */
/* render */
static int32_t sbuf[2 * BLOCK] TR_DATA;              /* one voice, stride 2 (the SVF's layout) */
static int32_t mix[BLOCK] TR_DATA;
static int32_t gate_lvl = ONE30, gate_hold = 0x7fffffff;
static int32_t wet_now, wet_prev, half;
static uint8_t phase2;
static int ext_fx = 1;                               /* delay / reverb on the DSP (send bus); 0 = here, as the SDK */
static uint8_t send_mode = 3;
static int32_t k_rev, k_dly;                                 /* XC_KSEND: the REVERB knobs' sends, Q15 */
static inline int32_t xmin15(int32_t g) { return g > 32767 ? 32767 : g; }

static const int16_t SPREADS_Q15[SAWS] = {0, -639, 652, -2058, 2038, -3604, 3523};   /* SDK SPREADS x 32768 */

/* the Polyphony setting: the voices past it stop at once */
COLD static void set_voices(int n)
{
    int i;
    n = n < 1 ? 1 : n > VOICES ? VOICES : n;
    for (i = n; i < VOICES; i++) {
        voice[i].key = -1;
        voice[i].amp.stage = voice[i].fenv.stage = 0;
    }
    nvoices = (uint8_t)n;
}

/* the CPU guard (xeng.h): no more than xeng_cap voices sounding */
#define R_FAST ((int32_t)(0.0393 * ONE30))          /* ~5 ms: 1 - 0.995^8 per envelope step */
COLD static void guard_voices(void)
{
    int v, n = 0, old;
    for (v = 0; v < nvoices; v++) if (voice[v].amp.stage && !voice[v].fast) n++;
    xeng_sounding = (uint8_t)n;
    while (n > xeng_cap) {
        old = -1;
        for (v = 0; v < nvoices; v++)
            if (voice[v].amp.stage && !voice[v].fast && (old < 0 || voice[v].age < voice[old].age)) old = v;
        voice[old].fast = 1;
        voice[old].key = -1;
        env_gate(&voice[old].amp, 0);
        env_gate(&voice[old].fenv, 0);
        n--;
    }
}

COLD static void drain(void)
{
    while (q_r != q_w) {
        int c = q[q_r].cmd, a = q[q_r].a, b = q[q_r].b;
        q_r = (uint8_t)((q_r + 1) % QN);
        switch (c) {
        case XC_KEY_ON: if (b) key_down(a, b); else key_up(a); break;
        case XC_KEY_OFF: key_up(a); break;
        case XC_STOP: stop_all(); break;
        case XC_MASTER: master = a * 32767 / 127; break;
        case XC_SENDMODE: send_mode = (uint8_t)(a >= 1 && a <= 4 ? a : 3); break;
        case XC_KSEND: k_rev = a * 258; k_dly = b * 258; break;
        case XC_VOICES: set_voices(a); break;
        }
    }
}

WARM static void svf_coefs(struct voice *x, int32_t cut_q16)
{
    uint32_t inc = dsp_pitch_inc(cut_q16), xq, g24;
    int32_t x2, p, g30, g12, kg, h;
    xq = dsp_umulh(inc, 3373259426u);                            /* pi hz / sr, Q30 */
    if (xq > 1288490189u) xq = 1288490189u;                      /* 1.2 */
    if (xq < 536871u) xq = 536871u;                              /* 0.0005 */
    x2 = mulq30((int32_t)xq, (int32_t)xq);                       /* <= 1.44 */
    p = 143165577 + mul_she(x2, 57947370, 30);                    /* 2/15 + x2 c3 */
    p = 357913941 + mul_she(x2, p, 30);                           /* 1/3 + ... */
    p = (ONE30 >> 1) + (mul_she(x2, p, 30) >> 1);                 /* (1 + ...) / 2, Q30 */
    g30 = mul_she((int32_t)xq, p, 31);                            /* tan(x), Q28 (<= 2.4) */
    g24 = (uint32_t)g30 >> 4;
    g12 = (int32_t)(g24 >> 12);
    kg = P.k12 + g12;
    h = (int32_t)((1u << 30) / ((((uint32_t)1 << 24) + (uint32_t)g12 * (uint32_t)kg) >> 9));
    if (h > 32767) h = 32767;                                    /* 1 / (1 + g (g + k)), Q15 */
    x->k.ax = h << 14;
    x->k.a2 = -(h << 14);
    x->k.a1 = -((h * kg) << 2);
    x->k.g4 = (int32_t)(g24 << 5);
    x->k.ob = P.k12 << 15;
}

/* per block: this voice's oscillator increments (the SDK sets them once per block) */
COLD static void saw_incs(uint32_t *inc, uint32_t inc0)   /* the 7 saws' increments at P.detune */
{
    int k;
    for (k = 0; k < SAWS; k++) {
        int32_t f = mul_she(SPREADS_Q15[k], P.detune, 15);       /* Q31 */
        inc[k] = inc0 + (uint32_t)mul_she((int32_t)(inc0 >> 1), f, 30);
    }
}

WARM static void voice_block(struct voice *x)
{
    uint32_t inc0 = dsp_pitch_inc(x->note + P.octave);
    int j, det = P.detune != x->det;
    for (j = 0; j < x->nm; j++) {                                /* a chord's notes: no glide */
        uint32_t m0 = dsp_pitch_inc(((int32_t)x->mkey[j] << 16) + P.octave);
        if (m0 != x->minc0[j] || det) { x->minc0[j] = m0; saw_incs(x->minc[j], m0); }
    }
    if (inc0 == x->inc0 && !det) return;                         /* same pitch: same increments */
    x->inc0 = inc0;
    x->det = P.detune;
    saw_incs(x->inc, inc0);
    x->subinc = inc0 >> 1;
}

/* this block's pitch and filter of a voice */
static int32_t lfo_mod;                                          /* Q15 */
WARM static void voice_ctl(struct voice *x)
{
    voice_block(x);
    svf_coefs(x, P.cut_note + mulq30(P.env_amount, x->fenv.level) + dsp_mulq15(P.lfo_cut, lfo_mod)
                 + dsp_mulq15(x->note - (60 << 16), 13107));     /* 0.4 (note - 60) */
}

/* m samples of one voice into mix[]: amp envelope first (the voice stops
 * where it ends, as the SDK's loop skips it), then oscillators, filter, VCA.
 * The amp envelope steps every ESTEP samples (coefficients for that rate,
 * tr_apply) and its gain (x the velocity level) ramps linearly between. */
TR_CODE static void render_voice(struct voice *x, int32_t *mx, uint32_t m)
{
    uint32_t sinc = x->subinc, sd = sinc >> 15, i, n = 0, left0 = x->eleft;
    int32_t g0 = x->g, dg0 = x->dg, edg[BLOCK / ESTEP + 1];      /* the steps' gain increments */
    int k, j;
    int32_t *t, *e;
    {
        int32_t g = g0, dg = dg0;
        uint32_t left = left0, len;
        k = 0;
        while (n < m) {
            if (!left) {
                int32_t a;
                if (!x->amp.stage) { g = dg = 0; break; }
                a = env_next(&x->amp, P.ea, P.ed, P.es, x->fast ? R_FAST : P.er);
                if (!x->amp.stage) { g = dg = 0; break; }        /* ended: stops here, as the SDK's */
                edg[k++] = dg = ((a >> 15) * x->level - g) >> ESTEP_SH;
                left = ESTEP;
            }
            len = left < m - n ? left : m - n;
            g += dg * (int32_t)len;
            n += len;
            left -= len;
        }
        x->g = g; x->dg = dg; x->eleft = (uint8_t)left;
    }
    if (!n) return;
    /* the oscillators: the voice's note, then a chord's others (paraphonic),
     * added */
    for (j = -1; j < (int)x->nm; j++) {
        uint32_t *ph = j < 0 ? x->ph : x->mph[j];
        const uint32_t *inc = j < 0 ? x->inc : x->minc[j];
        int add = j >= 0;
        if (P.mode == OSC_SQUARE) {                              /* (no side oscillators: P.side = 0) */
            uint32_t p = ph[0], dk = inc[0] >> 15;
            for (i = 0, t = sbuf; i < n; i++, t += 2, p += inc[0])
                if (add) *t += square20(p, inc[0], dk); else *t = square20(p, inc[0], dk);
            ph[0] = p;
        } else if (P.side > 0) {
            /* the supersaw: the 7 naive saws with their gains in one pass
             * (EMAC), then the BLEP corrections (saw_edges) next to an edge */
            uint32_t p0[SAWS];
            int32_t c = P.centre, sg = P.side;
            for (k = 0; k < SAWS; k++) p0[k] = ph[k];
            tr_super(sbuf, n, ph, inc, c << 5, sg << 5, add);
            saw_edges(sbuf, 2, n, p0[0], inc[0], inc[0] >> 15, c);
            for (k = 1; k < SAWS; k++) saw_edges(sbuf, 2, n, p0[k], inc[k], inc[k] >> 15, sg);
        } else {                                                 /* one saw (centre = 1) */
            uint32_t p = ph[0];
            if (add) for (t = sbuf, e = sbuf + 2 * n; t < e; t += 2) { *t += (int32_t)(p >> 11) - ONE20; p += inc[0]; }
            else for (t = sbuf, e = sbuf + 2 * n; t < e; t += 2) { *t = (int32_t)(p >> 11) - ONE20; p += inc[0]; }
            saw_edges(sbuf, 2, n, ph[0], inc[0], inc[0] >> 15, 32768);
            ph[0] = p;
        }
    }
    /* sub and noise: products of 16-bit samples (-96 dB) and Q15 gains */
    {
        int32_t sb = P.sub, nb = P.noise;
        e = sbuf + 2 * n;
        if (sb > 0) {
            uint32_t sp = x->subph;
            for (t = sbuf; t < e; t += 2, sp += sinc) *t += ((square20(sp, sinc, sd) >> 5) * sb) >> 10;
            x->subph = sp;
        }
        if (nb > 0) {                                            /* white noise, +-1 x noise */
            uint32_t z = x->nz;
            for (t = sbuf; t < e; t += 2) {
                z = z * 1664525u + 1013904223u;
                *t += (((int32_t)z >> 16) * nb) >> 10;
            }
            x->nz = z;
        }
    }
    /* the filter (out = in x H / 4), then the VCA: the envelope's gain ramp
     * again, step by step */
    tr_svf_vca(sbuf, mx, n, x->st, &x->k, g0, dg0, left0, edg);
}

/* samples i0..i0+m of the block: no clock tick inside but maybe at i0
 * (so one gate step); what the loop reads in locals (registers, SRAM0
 * stack: the engine's .bss is in the SDRAM) */
TR_CODE static void render_seg(int32_t *lr, int32_t *send, uint32_t m)
{
    uint32_t i, tick = seq.tick;
    int v;
    int32_t lvl = gate_lvl, hold = gate_hold, cg = c_gate >> 15, gain = P.gain, gg, om;
    int32_t g = (((P.gate << ((tick / 2) & 15)) & 0x8000) && !(tick & 1) ? P.gate_open : P.gate_closed);
    for (i = 0; i < m; i++) mix[i] = 0;
    for (v = 0; v < nvoices; v++)
        if (voice[v].amp.stage) render_voice(&voice[v], mix, m);
    gg = ((lvl >> 15) * gain) >> 15;                             /* gate x 0.3 volume, Q15 */
    om = (30000 * master) >> 15;                                 /* the SDK's x 30000 into int16, x master */
    if (ext_fx) {                                                /* the DSP does delay and reverb */
        int mode = send ? send_mode : 0;
        int32_t ga = xmin15(P.reverb_mix + k_rev), gb = xmin15(P.delay_mix + k_dly);
        for (i = 0; i < m; i++) {
            int32_t d;
            if (g != hold) {                                     /* (where a step rounds to 0 it stays) */
                int32_t st = ((g - lvl) >> 15) * cg;
                lvl += st;
                hold = st ? 0x7fffffff : g;
                gg = ((lvl >> 15) * gain) >> 15;
            }
            /* dry, 24-bit: the send.  Products of 16-bit values from here
             * on (the SDK's output is int16) */
            d = (softclip20(dsp_mulq15(mix[i], gg)) >> 5) * om >> 7;
            lr[2 * i] = lr[2 * i + 1] = d;
            switch (mode) {                                      /* SDK: delay = d x mix; reverb in = d + the delay */
            case 0: break;
            case 1: send[2 * i] = send[2 * i + 1] = (d >> 8) * ga >> 7; break;
            case 2: send[2 * i] = send[2 * i + 1] = (d >> 8) * gb >> 7; break;
            case 4: send[2 * i] = send[2 * i + 1] = d; lr[2 * i] = lr[2 * i + 1] = 0; break;
            default: send[2 * i] = (d >> 8) * ga >> 7; send[2 * i + 1] = (d >> 8) * gb >> 7; break;
            }
        }
    } else
        for (i = 0; i < m; i++) {                                /* the SDK's own effects (host test) */
            int32_t s, out;
            if (g != hold) {
                int32_t st = ((g - lvl) >> 15) * cg;
                lvl += st;
                hold = st ? 0x7fffffff : g;
                gg = ((lvl >> 15) * gain) >> 15;
            }
            s = dsp_mulq15(mix[i], gg);
            if ((phase2 ^= 1)) {                                 /* effects on every second sample */
                half = s;
                out = softclip20(s + ((wet_prev + wet_now) >> 1));
            } else {
                wet_prev = wet_now;
                wet_now = fx((half + s) >> 1);
                out = softclip20(s + wet_prev);
            }
            lr[2 * i] = lr[2 * i + 1] = dsp_mulq15(out, om) * 8; /* Q20 -> 24-bit */
            if (send) send[2 * i] = send[2 * i + 1] = 0;
        }
    gate_lvl = lvl;
    gate_hold = hold;
}

TR_CODE static void render_block(int32_t *lr, int32_t *send, uint32_t m)
{
    uint32_t i, tl;
    int v;

    if (p_new) { P = Pn; p_new = 0; }
    blk_count++;
    drain();
    guard_voices();

    /* once per block: pitch, filter, modulation; a silent voice only its
     * glide and filter envelope (voice_on sets the rest when it starts) */
    lfo_mod = dsp_sin(lfo_ph);                                   /* Q15 */
    lfo_ph += P.lfo_inc;
    for (v = 0; v < nvoices; v++) {
        struct voice *x = &voice[v];
        if (x->note != x->target) x->note += mulq30r(x->target - x->note, P.glide);
        env_next(&x->fenv, P.fa, P.fd, P.fs, P.fr);
        if (x->amp.stage) voice_ctl(x);
    }

    /* the 32nd-note clock cuts the block where it ticks (the SDK ticks
     * inside its sample loop, so notes start on the exact sample); in
     * tracker mode at the tracker's tempo (the gate follows it) */
    if (V[PLAY] != PLAY_TRACKER) trk_tick = 0;
    tl = trk_tick ? trk_tick : P.tick_len;
    for (i = 0; i < m;) {
        uint32_t n, left;
        tick_acc += 256;
        if (tick_acc >= tl) {
            tick_acc -= tl;
            seq_tick();
            seq.tick++;
        }
        /* samples until the next tick: acc + 256 k >= len */
        left = tl > tick_acc ? (tl - tick_acc + 255) / 256 : 1;
        n = left < m - i ? left : m - i;
        tick_acc += 256 * (n - 1);                               /* this sample counted above */
        render_seg(lr + 2 * i, send ? send + 2 * i : 0, n);
        i += n;
    }
}

/* TRACK EDIT (ui/jtrk.c) in tracker mode, audio context */
static int tr_trk(void) { return V[PLAY] == PLAY_TRACKER; }
/* a chord's notes (started at the same instant on a track) share one voice:
 * paraphonic; other notes get their own (polyphonic) */
#define TRK_TRACKS_MAX 8
static struct { int8_t v; uint32_t age, blk; } trk_last[TRK_TRACKS_MAX];
static void trk_note(int note, int vel, int track, int chord);
static void tr_trk_note(int note, int vel, int track, int chord) { EMAC_FRAC(trk_note(note, vel, track, chord)); }
static void trk_note(int note, int vel, int track, int chord)
{
    int v;
    if (note < 0 || note > 127) return;
    if (!vel) { voice_off(note); return; }
    track &= TRK_TRACKS_MAX - 1;
    v = trk_last[track].v;
    if (chord && v >= 0 && v < nvoices && trk_last[track].blk == blk_count && voice[v].age == trk_last[track].age
        && voice[v].amp.stage && !voice[v].fast && voice[v].nm < NPARA) {
        voice_join(&voice[v], note);
        return;
    }
    v = voice_on(note, vel, 0);
    trk_last[track].v = (int8_t)v;
    if (v >= 0) { trk_last[track].age = voice[v].age; trk_last[track].blk = blk_count; }
}
static void tr_trk_tempo(int bpm, int restart)
{
    if (bpm < 20) bpm = 20;
    if (bpm != trk_bpm || !trk_tick) {
        trk_bpm = bpm;
        trk_tick = sr * 15 * 128 / (uint32_t)bpm;               /* samples per 32nd, Q8 */
    }
    if (restart) {                                               /* the gate from its step 0, as a riff starts */
        seq.tick = 0;
        tick_acc = trk_tick;
    }
}

COLD static void tr_render(int32_t *lr, int32_t *send, uint32_t frames)
{
    uint32_t emac = cf_emac_frac();                              /* mulq30 & co. (EMAC_FRAC) */
    while (frames) {
        uint32_t m = frames > BLOCK ? BLOCK : frames;
        render_block(lr, send, m);
        lr += 2 * m;
        if (send) send += 2 * m;
        frames -= m;
    }
    cf_emac_restore(emac);
}

/* ---------------------------------------------------------------- */
/* setup (UI task) */
static void tr_apply(void)
{
    struct params n;
    int32_t d = V[DETUNE], s = V[SPREAD];
    uint32_t msq, hz16;
    memset(&n, 0, sizeof n);
    n.mode = (uint8_t)V[MODE];
    n.detune = d * d * 75162;                                    /* d^2 x 0.35, Q31 */
    n.centre = n.mode == OSC_SUPER ? 32767 - s * 18022 / 100 : 32767;   /* 1 - 0.55 s */
    n.side = n.mode == OSC_SUPER ? s * 13763 / 100 : 0;         /* 0.42 s */
    if (n.side > 0) {   /* the SDK's gains at constant power (the saws' fundamentals beat: their powers add), as one
                         * saw's: c^2 + 6 s^2 was 0.62 at spread 25, 0.79 at 50, 1.26 at 100 (-2 .. +1 dB) */
        uint32_t p = (uint32_t)(n.centre * n.centre) + 6u * (uint32_t)(n.side * n.side), r = 0, b = 1u << 30;   /* Q30 */
        while (b > p) b >>= 2;                                   /* r = sqrt(p), Q15 */
        for (; b; b >>= 2)
            if (p >= r + b) { p -= r + b; r = (r >> 1) + b; } else r >>= 1;
        n.centre = (int32_t)(((uint32_t)n.centre << 15) / r);
        n.side = (int32_t)(((uint32_t)n.side << 15) / r);
    }
    n.sub = V[SUB] * 32767 / 100;
    n.noise = V[NOISE] * 19661 / 100;                            /* 0.6 V */
    n.octave = 12 * V[OCTAVE] * 65536;
    n.glide = glide_q30(ms_q16(V[GLIDE]), BLOCK);
    n.cut_note = (24 + V[CUT]) << 16;
    n.k12 = 8192 - (int32_t)V[RES] * 19523 / 256;               /* k = 2 - 1.96 x 0.0095 V */
    n.env_amount = V[F_ENV] * 47186;                             /* 0.72 V semitones */
    n.lfo_cut = V[LFO_CUT] * 23593;                              /* 0.36 V */
    n.gate = GATES[V[GATE] & 7];
    n.gate_open = ONE30;
    n.gate_closed = ONE30 - (V[GATE] ? V[GATE_DEPTH] * (ONE30 / 100) : 0);
    n.gain = 3 * 32767 / 10 * V[VOLUME] / 100;
    n.tick_len = sr * 15 * 128 / (uint32_t)V[BPM];              /* samples per 32nd, Q8 */
    n.delay = (int32_t)((sr * 15u * (uint32_t)(V[D_TIME] + 1) * 128u / (uint32_t)V[BPM]) << 8);
    /* step x 0.5 x time, Q16 effects samples (step = sr 15 / bpm full-rate samples) */
    n.feedback = V[D_FB] * 31130 / 100;                          /* 0.0095 V */
    n.delay_mix = V[D_MIX] * 32767 / 100;
    n.reverb_mix = V[R_MIX] * 39321 / 100;                       /* 0.012 V */
    if (n.reverb_mix > 32767) n.reverb_mix = 32767;
    n.rv_g = 19661 + V[R_SIZE] * 12616 / 100;                    /* 0.6 + 0.385 decay */
    n.rv_keep = coef_rate((int32_t)(0.7025 * ONE30), 16000, fxr);   /* 1 - 0.85 x 0.35 */
    hz16 = exp2_q(V[LFO_RATE] * 5669, 16);                      /* 2^(0.0865 V) */
    hz16 = hz16 / 20;                                            /* x 0.05, Q16 Hz */
    n.lfo_inc = dsp_udiv64(hz16 >> 10, hz16 << 22, sr);         /* hz x 64 / sr x 2^32 */
    msq = ms_q16(V[A_A]); n.ea = coef_step(glide_q30(msq, 1));
    msq = ms_q16(V[A_D]); n.ed = coef_step(glide_q30(msq, 1));
    n.es = V[A_S] * (ONE30 / 100);
    msq = ms_q16(V[A_R]); n.er = coef_step(glide_q30(msq, 1));
    msq = ms_q16(V[F_A]); n.fa = glide_q30(msq, BLOCK);
    msq = ms_q16(V[F_D]); n.fd = glide_q30(msq, BLOCK);
    n.fs = V[F_S] * (ONE30 / 100);
    msq = ms_q16(V[F_R]); n.fr = glide_q30(msq, BLOCK);
    Pn = n;
    p_new = 1;
}

static void tr_preset(int n)
{
    if (n < 0 || n >= PRESET_COUNT) n = 0;
    memcpy(V, PRESETS[n], sizeof PRESETS[n]);
    V[PRESET_V] = (int16_t)n;
    tr_apply();
}

static void tr_post(int cmd, int a, int b)
{
    uint8_t w = q_w, nw = (uint8_t)((w + 1) % QN);
    if (nw == q_r) return;                                       /* full: dropped */
    q[w].cmd = (uint8_t)cmd;
    q[w].a = (int16_t)a;
    q[w].b = (int16_t)b;
    q_w = nw;
}

static int tr_busy(void) { return seq.running; }

#if defined(__mcoldfire__) && !defined(XBENCH)
#include <stdio.h>
#include "kernel.h"
/* HOME: what plays, and the gate's 16 steps (the one sounding inverted) */
static void tr_status(char *b, int n)
{
    if (V[PLAY] == PLAY_RIFF) snprintf(b, (size_t)n, "riff %s %dbpm", RIFF_NAMES[V[RIFF_N]], V[BPM]);
    else if (V[PLAY] == PLAY_TRACKER) snprintf(b, (size_t)n, "tracker (TRACK EDIT)");
    else if (V[PLAY]) snprintf(b, (size_t)n, "arp %s %dbpm", PLAYS[V[PLAY]], V[BPM]);
    else snprintf(b, (size_t)n, "keys  osc %s", MODES[V[MODE]]);
}

static void tr_draw(int y0, int y1)
{
    unsigned i, pat = GATES[V[GATE] & 7];
    int h = y1 - y0 - 1;
    for (i = 0; i < 16; i++) {
        int x = (int)i * 8;
        if ((pat << i) & 0x8000) gfx_fill(x + 1, y0 + 1, 6, h - 1, 1);
        else gfx_rect(x + 1, y0 + h / 2, 6, 2);
    }
}
#define TR_UI tr_status, tr_draw
#else
#define TR_UI 0, 0
#endif

#if defined(__mcoldfire__) && (defined(DM_BOOTCHECK) || defined(XBENCH))
/* the EMAC loops against their C models, on random cases (CHECK=1 builds, at boot: qemu's EMAC differs, the unit
 * tells): the mismatching cases, 0 = bit-identical */
static int32_t ck_a[2 * BLOCK], ck_b[2 * BLOCK], ck_m[2 * BLOCK], ck_e[BLOCK / ESTEP + 1];
COLD static uint32_t tr_emac_check(uint32_t cases)
{
    uint32_t s = 0x2545F491u, bad = 0, c, n, i, pa[SAWS], pb[SAWS], inc[SAWS];
    for (c = 0; c < cases; c++) {
        int32_t bc = (int32_t)(dsp_rand(&s) & 32767) << 5, bs = (int32_t)(dsp_rand(&s) & 32767) << 5;
        int32_t g = (int32_t)(dsp_rand(&s) >> 3) + (1 << 28), dg = (int32_t)dsp_rand(&s) >> 10;
        uint32_t left = dsp_rand(&s) % (ESTEP + 1);
        n = 1 + dsp_rand(&s) % BLOCK;
        /* supersaw */
        for (i = 0; i < SAWS; i++) {
            pa[i] = pb[i] = dsp_rand(&s);
            inc[i] = dsp_rand(&s) >> (1 + dsp_rand(&s) % 12);
        }
        for (i = 0; i < 2 * BLOCK; i++) ck_a[i] = ck_b[i] = (int32_t)dsp_rand(&s);
        tr_super_c(ck_a, n, pa, inc, bc, bs, c & 1);
        tr_super_emac(ck_b, n, pb, inc, bc, bs, c & 1);
        if (memcmp(ck_a, ck_b, sizeof ck_a) || memcmp(pa, pb, sizeof pa)) { bad++; continue; }
        /* SVF + VCA: t in the even words of ck_a (its copy in ck_b), the
         * mixes in ck_m's two halves, random filters (as flt_svf_check's) */
        {
            struct flt_svf k;
            int32_t h = (int32_t)(dsp_rand(&s) % 32000u) + 700, sa[2], sb[2];
            k.ax = h << 14;
            k.a2 = -(h << 14);
            k.a1 = -(int32_t)(dsp_rand(&s) % (1u << 30));
            k.g4 = (int32_t)(dsp_rand(&s) % 2000000000u) + 3000000;
            k.ob = 0;
            for (i = 0; i < 2; i++) sa[i] = sb[i] = (int32_t)dsp_rand(&s) >> (c & 1 ? 5 : 15);
            for (i = 0; i < BLOCK / ESTEP + 1; i++) ck_e[i] = (int32_t)dsp_rand(&s) >> 10;
            for (i = 0; i < BLOCK; i++) {
                ck_a[2 * i] = ck_b[2 * i] = (int32_t)dsp_rand(&s) >> (c & 2 ? 8 : 19);
                ck_m[i] = ck_m[BLOCK + i] = (int32_t)dsp_rand(&s) >> 4;
            }
            tr_svf_vca_c(ck_a, ck_m, n, sa, &k, g, dg, left, ck_e);
            tr_svf_vca_emac(ck_b, ck_m + BLOCK, n, sb, &k, g, dg, left, ck_e);
            if (memcmp(ck_m, ck_m + BLOCK, BLOCK * sizeof ck_m[0]) || memcmp(sa, sb, sizeof sa)) bad++;
        }
    }
    return bad;
}

/* bench (tools/bench): the EMAC loops whatever the check says (qemu's EMAC differs) */
void trance_bench_emac(void) { tr_super = tr_super_emac; tr_svf_vca = tr_svf_vca_emac; }
#endif

static void tr_init(uint32_t rate)
{
    uint32_t s = 0x1234ABCD;
    int i, j, k;
    sr = rate;
    fxr = rate / 2;
#if defined(__mcoldfire__) && defined(DM_BOOTCHECK) && !defined(XBENCH)
    BOOTCHECK("trance emac", tr_emac_check(300));          /* a mismatch stops the app: no C fallback */
#endif
    k_rev = k_dly = 0;
    dsp_pitch_init(rate);
    memset(voice, 0, sizeof voice);
    nvoices = VOICES_SDK;
    memset(&seq, 0, sizeof seq);
    for (i = 0; i < VOICES; i++) {
        voice[i].key = -1;
        for (k = 0; k < SAWS; k++)                               /* free-running saws: the SDK's jt_rand() */
            voice[i].ph[k] = 0x80000000u + dsp_rand(&s);
        voice[i].nz = 0x9E3779B9u * (uint32_t)(i + 1);
    }
    s = 0x5EED1234u;                                             /* (apart: the SDK's sequence above) */
    for (i = 0; i < VOICES; i++)
        for (j = 0; j < NPARA; j++)
            for (k = 0; k < SAWS; k++) voice[i].mph[j][k] = 0x80000000u + dsp_rand(&s);
    memset(tape_buf, 0, sizeof tape_buf);
    tape_w = 0;
    dly_now = dly_tone = 0;
    tape_max = (int32_t)(((TAPE / 2 - 4) * fxr / 16000) << 16);  /* the SDK's 8188 samples at 16 kHz */
    memset(&rv, 0, sizeof rv);
    memset(ap1, 0, sizeof ap1); memset(ap2, 0, sizeof ap2);
    memset(line0, 0, sizeof line0); memset(line1, 0, sizeof line1);
    memset(line2, 0, sizeof line2); memset(line3, 0, sizeof line3);
    for (i = 0; i < 4; i++) rv.len[i] = (uint16_t)(LINE16[i] * fxr / 16000);
    rv.ap1n = (uint16_t)(AP1 * fxr / 16000);
    rv.ap2n = (uint16_t)(AP2 * fxr / 16000);
    rv.lfo_inc = 171799u * 16000u / fxr;                         /* 0.00004 per 16 kHz sample */
    rv.wob_c = (int32_t)(((4u * fxr) << 12) / 1000);              /* 4 samples at 16 kHz, Q16 */
    rv.wob_d = (int32_t)(((7u * fxr) << 11) / 1000);              /* 3.5 */
    c_gate = coef_rate((int32_t)(0.01 * ONE30), 32000, sr);
    c_dly = coef_rate((int32_t)(0.002 * ONE30), 16000, fxr);
    c_tone = coef_rate((int32_t)(0.6 * ONE30), 16000, fxr);
    gate_lvl = ONE30;
    gate_hold = 0x7fffffff;
    wet_now = wet_prev = half = 0;
    phase2 = 0;
    tick_acc = 0;
    lfo_ph = 0;
    lfo_mod = 0;
    blk_count = 0;
    for (i = 0; i < TRK_TRACKS_MAX; i++) trk_last[i].v = -1;
    q_r = q_w = 0;
    tr_preset(0);
    P = Pn;
    p_new = 0;
}

const struct xeng xeng_trance = {
    "TRANCE", PAGES, (int)(sizeof PAGES / sizeof PAGES[0]),
    PRESET_NAMES, PRESET_COUNT,
    V, NV + 1,
    tr_init, tr_preset, tr_apply, tr_post, tr_render, tr_busy, 0, TR_UI, 0, 0, 0,
    REV_KNOBS, 8, FADERS, 8, XENG_NO_FILTER, BPM + 1, 0, 0, 0, tr_trk, tr_trk_note, tr_trk_tempo,   /* no fx(): the DSP effect is the user's */
};

/* host test hooks */
void trance_test_internal_fx(int on) { ext_fx = !on; }
