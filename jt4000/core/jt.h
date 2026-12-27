/*
 * JT-4000 on the DP-008EX: portable synth core (no kernel, no FatFs).
 * Builds for the DP-008EX and for the PC (host/, renders WAV files).
 *
 * Patch = the JT-4000 Micro's own 64-byte preset record (stock firmware
 * 1.1.5, map from github.com/HelgeSverre/jt4000-sdk docs/FIRMWARE-MAP.md),
 * so banks and single presets travel as JT-4000 SysEx (.syx) both ways.
 * Bytes the JT-4000 leaves unused carry this port's extras; 0 there = the
 * JT-4000's own behaviour, so a real JT dump sounds as on the JT.
 */
#ifndef JT_H
#define JT_H

#include <stdint.h>
#include <stddef.h>

#if defined(__mcoldfire__)
#define JT_FAST_CODE __attribute__((section(".ovl.text"), noinline))   /* SRAM0 while the JT engine plays (tools/mkld.py) */
#define JT_FAST_DATA __attribute__((section(".sram.data"), aligned(4)))
#define JT_INLINE    static inline __attribute__((always_inline))
#else
#define JT_FAST_CODE
#define JT_FAST_DATA
#define JT_INLINE    static inline
#endif

#define JT_VERSION      "1.0.0"
#define JT_PATCH_SIZE   64
#define JT_PRESETS      32
#define JT_NAME_LEN     9
#define JT_MAXV         16          /* voice pool; the JT-4000 has 4 */
#define JT_SUB          16          /* frames per control step (envelopes, LFOs, filter coefficients) */
#define JT_MAX_BLOCK    256

/* ---- 64-byte preset record: byte offsets ---- */
enum {
    JO_OSC1_WAVE = 0, JO_OSC2_WAVE = 1, JO_OSC1_PARAM = 2, JO_OSC2_PWM = 3,
    JO_OSC1_COARSE = 4, JO_OSC1_FINE = 5, JO_OSC2_COARSE = 6, JO_OSC2_FINE = 7,
    JO_BALANCE = 8,                 /* stored as 0x40 + value (0..63, 31 = centre) */
    JO_CUTOFF = 12, JO_RESO = 13,
    JO_FENV_A = 14, JO_FENV_D = 15, JO_FENV_S = 16, JO_FENV_R = 17,
    JO_AENV_A = 18, JO_AENV_D = 19, JO_AENV_S = 20, JO_AENV_R = 21,
    JO_FENV_AMT = 22,
    /* extras of this port, in bytes the JT-4000 does not use (0 = JT behaviour) */
    JO_X_FTYPE = 23,                /* filter: 0 ladder 24 dB, 1 acid 18 dB, 2 warm */
    JO_X_KEYTRK = 24,               /* cutoff follows the note 0..99 */
    JO_X_LFO2DST = 25,              /* LFO2 to: 0 PWM / osc1 param, 1 pitch, 2 VCF, 3 VCA */
    JO_X_DRIFT = 26,                /* analog drift 0..99 */
    JO_X_REVSEND = 27,              /* DSP effect send 0..99 (reverb) */
    JO_X_DLYSEND = 28,              /* DSP effect send 0..99 (delay) */
    JO_X_FENVINV = 29,              /* filter envelope inverted: 0 / 1 */
    JO_X_LEVEL = 30,                /* level trim 0..24: -1 dB per step */
    JO_RING_SW = 43, JO_RING_AMT = 44,
    JO_PORTA_MODE = 45, JO_PORTA_AMT = 46,
    JO_LFO1_WAVE = 47, JO_LFO2_WAVE = 48,
    JO_LFO1_SPEED = 49, JO_LFO1_AMT = 50, JO_LFO2_SPEED = 51, JO_LFO2_AMT = 52,
    JO_LFO1_DEST = 53,
    JO_NAME = 55                    /* 9 ASCII, space padded */
};
#define JO_X_FIRST JO_X_FTYPE
#define JO_X_LAST  JO_X_LEVEL

enum { W1_OFF, W1_TRI, W1_SQUARE, W1_PWM, W1_SAW, W1_SUPSAW, W1_FM, W1_NOISE, W1_COUNT };
enum { W2_OFF, W2_TRI, W2_SQUARE, W2_PWM, W2_SAW, W2_NOISE, W2_COUNT };
enum { LW_TRI, LW_SQUARE, LW_SH, LW_COUNT };
enum { L1D_PITCH, L1D_VCF };
enum { L2D_PWM, L2D_PITCH, L2D_VCF, L2D_VCA, L2D_COUNT };
enum { PM_PORT, PM_GLIS };

/* ---- parameters (UI, CC map, validation) ---- */
enum {
    JP_OSC1_WAVE, JP_OSC1_PARAM, JP_OSC1_COARSE, JP_OSC1_FINE,
    JP_OSC2_WAVE, JP_OSC2_PWM, JP_OSC2_COARSE, JP_OSC2_FINE,
    JP_BALANCE, JP_RING_SW, JP_RING_AMT,
    JP_LFO1_WAVE, JP_LFO1_DEST, JP_LFO1_SPEED, JP_LFO1_AMT,
    JP_LFO2_WAVE, JP_LFO2_DEST, JP_LFO2_SPEED, JP_LFO2_AMT,
    JP_CUTOFF, JP_RESO, JP_FENV_AMT, JP_FENV_INV, JP_FENV_A, JP_FENV_D, JP_FENV_S, JP_FENV_R,
    JP_FTYPE, JP_KEYTRK,
    JP_AENV_A, JP_AENV_D, JP_AENV_S, JP_AENV_R,
    JP_PORTA_MODE, JP_PORTA_AMT, JP_DRIFT, JP_LEVEL, JP_REVSEND, JP_DLYSEND,
    JP_COUNT
};
enum { PG_OSC, PG_LFO, PG_VCF, PG_VCA, PG_COUNT };

struct jt_param {
    const char *name;               /* <= 10 chars */
    uint8_t off, min, max, def;
    uint8_t cc;                     /* JT-4000 MIDI CC, 0 = none */
    uint8_t page;                   /* PG_* */
    uint8_t ext;                    /* 1 = extra of this port (not on the JT-4000) */
    const char *const *names;       /* value names, 0 = number */
};
extern const struct jt_param jt_params[JP_COUNT];
extern const char *const jt_page_name[PG_COUNT];

typedef struct { uint8_t b[JT_PATCH_SIZE]; } jt_patch;

/* OSC1 / OSC2 Tune byte: semitones + 12, signed.  The JT-4000 stores 0..24
 * (-12..+12); this port also -12..36 as int8 (-24..+24).  Logical value
 * (jt_get / jt_set) 0..48, 24 = 0 st. */
static inline int jt_coarse_st(uint8_t b)
{
    int s = (int8_t)b;
    return s < -12 || s > 36 ? 0 : s - 12;
}

int  jt_get(const jt_patch *p, int id);                 /* logical value (balance 0..63) */
void jt_set(jt_patch *p, int id, int v);                /* clamped */
void jt_fmt(const jt_patch *p, int id, char *buf, size_t n);   /* value as shown */
void jt_from_cc(jt_patch *p, int id, int v127);         /* a 0..127 control (CC scaling: v x range / 127) */
int  jt_param_of_cc(int cc);                            /* -1 = none */
void jt_name_get(const jt_patch *p, char *buf);         /* 10 bytes: trimmed, 0-terminated */
void jt_name_set(jt_patch *p, const char *s);
void jt_validate(jt_patch *p);                          /* out of range -> default (as the JT on load) */
void jt_init_patch(jt_patch *p);                        /* defaults ("INIT") */
void jt_jt_compatible(jt_patch *p);                     /* extras cleared (for a real JT-4000) */
void jt_factory(jt_patch bank[JT_PRESETS]);             /* this port's factory bank (names of the JT's) */

/* ---- SysEx (Behringer, model 00 01 38): F0 00 20 32 00 01 38 cmd ... F7 ---- */
#define JT_SYX_ALL_SIZE   (7 + 1 + 2048 + 1 + 1)        /* cmd 10: all 32 presets */
#define JT_SYX_ONE_SIZE   (7 + 1 + 64 + 1 + 1 + 1)      /* cmd 15: one preset (+ 00) */
int jt_syx_bank(const jt_patch bank[JT_PRESETS], uint8_t *out);   /* bytes written */
int jt_syx_one(const jt_patch *p, uint8_t *out);
/* parse a .syx file (bank dump 10, single 15, or the dump replies); fills
 * bank (all 32) or bank[0] (single). Returns presets read, 0 = not JT-4000 data */
int jt_syx_parse(const uint8_t *d, uint32_t n, jt_patch bank[JT_PRESETS]);

/* ---- global settings (not in the preset) ---- */
enum { VM_POLY, VM_MONO, VM_UNISON, VM_COUNT };
enum { AM_UP, AM_DOWN, AM_UPDOWN, AM_RANDOM, AM_ORDER, AM_COUNT };
enum { RT_4, RT_8, RT_8T, RT_16, RT_16T, RT_32, RT_COUNT };
enum { SC_CHROM, SC_MAJOR, SC_MINOR, SC_DORIAN, SC_MIXO, SC_HARMMIN, SC_PENTMAJ, SC_PENTMIN, SC_BLUES, SC_COUNT };
#define JT_CHORD_MAX 4

struct jt_global {
    uint8_t voice_mode;             /* VM_* */
    uint8_t voices;                 /* 1..JT_MAXV (poly / unison) */
    uint8_t uni_detune;             /* 0..99 */
    uint8_t spread;                 /* stereo spread of the voices 0..99 */
    uint8_t legato;                 /* mono / unison: 1 = no retrigger while a key is held */
    uint8_t arp_on, arp_mode, arp_oct, arp_rate, arp_gate, arp_latch;   /* oct 1..4, gate 5..100 % */
    uint8_t bpm;                    /* 40..240 */
    uint8_t swing;                  /* 50..75 % */
    uint8_t root, scale;            /* pads: degrees of the scale from root */
    int8_t  octave;                 /* -3..+3, pads start at C3 + 12 * octave */
    int8_t  tune;                   /* master fine tune -50..+50 cents */
    uint8_t chord_on, chord_n;      /* chord memory: notes played per key */
    int8_t  chord[JT_CHORD_MAX];    /* intervals from the key, [0] = 0 */
    uint8_t seq_transpose;          /* keys transpose the playing sequence */
    uint8_t preset;                 /* last preset */
    uint8_t master;                 /* 0..127 output level */
    uint8_t seq_sel;                /* sequence slot */
};
void jt_global_defaults(struct jt_global *g);
void jt_global_validate(struct jt_global *g);

/* ---- step sequencer ---- */
#define JT_SEQ_STEPS 64
#define JT_SEQS      8
enum { SQ_REST = 0, SQ_TIE = 1 };   /* step values; 2..127 = MIDI note */
struct jt_seq {
    uint8_t len;                    /* 1..JT_SEQ_STEPS */
    uint8_t rate;                   /* RT_* */
    uint8_t gate;                   /* 5..100 % */
    uint8_t pad;
    uint8_t step[JT_SEQ_STEPS];
    uint8_t acc[JT_SEQ_STEPS];      /* 1 = accent (louder, brighter) */
};
void jt_seq_clear(struct jt_seq *s);

/* ---- engine (synth.c) ---- */
struct jt_engine_stats { uint8_t voices, peak, cap; uint32_t blocks, overloads; };
void jt_engine_init(uint32_t rate);
void jt_engine_patch(const jt_patch *p);    /* the patch the voices read live (pointer kept) */
void jt_engine_global(const struct jt_global *g);
/* audio context only (the player calls them): */
void jt_voice_on(int note, int accent);
void jt_voice_off(int note);
void jt_voices_release(void);
void jt_voices_kill(void);
/* lr: interleaved stereo, AUDIO_FS = 0x7fffff; send: effect bus (mode as dspfx_send_mode) */
int jt_engine_render(int32_t *lr, int32_t *send, uint32_t frames);   /* (k2.1) 0: silence, nothing written */
void jt_engine_send_mode(int m);            /* 1 reverb, 2 delay, 3 both (L rev R dly), 4 insert */
void jt_engine_master(int v127);
void jt_engine_set_clock(uint32_t (*us)(void));   /* CPU guard on (microsecond clock) */
void jt_engine_stats(struct jt_engine_stats *s);
int  jt_voice_active(int i, int *note, int *level);   /* for the display */

/* ---- player (player.c): keys, chord, arpeggiator, sequencer, clock ----
 * The UI posts commands (any task); the render drains them (audio context). */
enum { JC_KEY_ON = 1, JC_KEY_OFF, JC_ALL_OFF, JC_PANIC, JC_SEQ_PLAY, JC_SEQ_STOP, JC_ARP_CLEAR,
       JC_NOTE_ON, JC_NOTE_OFF };   /* NOTE_*: straight to the voices (preview), no arp / chord */
void jt_player_init(struct jt_global *g, struct jt_seq *seqs);
int  jt_post(int cmd, int arg);                 /* 0 = queued */
void jt_player_block(uint32_t frames);          /* audio context: before rendering frames */
int jt_render(int32_t *lr, int32_t *send, uint32_t frames);   /* player + engine, sub-blocks of the clock; (k2.1) 0: silence,
                                                                * nothing written (dsplib/silence.h) */
int  jt_seq_playing(void);
int  jt_seq_pos(void);                          /* step playing, -1 = stopped */
int  jt_arp_count(void);                        /* notes in the arpeggio */
int  jt_pad_note(const struct jt_global *g, int pad);   /* note of pad 0..7 */

#endif
