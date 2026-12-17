/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Philip Bos (ECHOFIELD), DP-008EX port.
 *
 * ECHOFIELD on the TASCAM DP-008EX: the granular engine's interface.
 *
 * A port of ECHOFIELD FM-1's engine (github.com/Philip-Bos/echofield-fm1,
 * app/dsp/engine.c, MIT) to the MCF5249: no FPU, no data cache, 140 MHz.
 * Everything is integer:
 *   - parameters are Q16 fixed point (1.0 = 65536), the same values as the
 *     FM-1's floats (F16(0.35) = 0.35, F16(520) = 520 ms ...);
 *   - the audio is Q15 in int32 (1.0 = 32768) inside the engine, 24-bit
 *     (AUDIO_FS) at its output and on the effect send;
 *   - the source is 16-bit PCM in the SDRAM (the FM-1 read ADPCM from its
 *     flash: here a block copy into the grain's SRAM cache is cheaper than
 *     decoding, and sounds better).
 * The echo, the reverb and the shimmer (the FM-1's half-rate section) run
 * on the effects DSP: dspfx/echofx.c, fed by the engine's send.  The
 * engine computes their parameters (ef_fx) at control rate; the app sends
 * the changes to the DSP.
 */
#ifndef EF_H
#define EF_H
#include <stdint.h>
#include "efrate.h"

#define EF_SR ((uint32_t)EF_SR_HZ)          /* core/efrate.h */
#define F16(x) ((int32_t)((x) * 65536.0 + ((x) >= 0 ? 0.5 : -0.5)))
#define ONE16 65536

/* the source: mono 16-bit PCM, any rate 8..48 kHz, at most EF_MAX_FRAMES */
typedef struct {
    const int16_t *pcm;
    uint32_t frames;
    uint32_t rate;
} ef_source_t;
#define EF_MAX_FRAMES 1040000u            /* read positions are Q20.12 in 32 bits */

/* ---- parameters (the FM-1's ids and order: presets keep them) ---- */
enum {
    P_POSITION, P_TEXTURE, P_SCATTER, P_DRIFT, P_MOTION, P_PITCH, P_SPACE, P_TAPE, P_WIDTH, P_LEVEL, P_HARMONY,
    P_SIZE_MUL, P_DENS_MUL, P_SCAN, P_REVERSE, P_PITCH_RAND, P_SIZE_RAND, P_WINDOW, P_GRAIN_TONE,
    P_FILTER_TYPE, P_CUTOFF, P_RESO, P_DRIVE,
    P_DLY_TIME, P_DLY_FB, P_DLY_MIX, P_DLY_PINGPONG,
    P_REV_SIZE, P_REV_DAMP, P_SHIMMER,
    P_TAPE_WOW, P_TAPE_FLUTTER, P_TAPE_AGE, P_TAPE_NOISE,
    P_OR_ON, P_OR_ROOT, P_OR_SCALE, P_OR_ACTIVITY, P_OR_AMBIG, P_OR_RANGE, P_OR_GLIDE, P_OR_DRONE, P_OR_HOLD,
    P_ATTACK, P_RELEASE, P_KEYMODE, P_VELO,
    P_START, P_END,
    P_MODE,
    P_TAPE_CRACKLE,                       /* (the port's: after the FM-1's) */
    P_COUNT
};

enum { MODE_CLOUD, MODE_DUST, MODE_TAPE, MODE_BLOOM, MODE_PULSE, MODE_DRIFT, MODE_COUNT };
enum { WIN_HANN, WIN_TUKEY, WIN_PERC, WIN_SWELL, WIN_GAUSS, WIN_COUNT };
enum { KEYMODE_GATE, KEYMODE_LATCH };

#define EF_MAX_GRAINS 24u                 /* (FM-1: 32, two cores at 360 MHz) */
#define EF_MAX_NOTES 8u

/* performance effects, momentary */
enum { PUNCH_FREEZE, PUNCH_REVERSE, PUNCH_OCT_UP, PUNCH_OCT_DOWN, PUNCH_STUTTER, PUNCH_HUSH, PUNCH_BLOOM,
       PUNCH_SHIMMER, PUNCH_TAPESTOP, PUNCH_SWEEP, PUNCH_THROW, PUNCH_COUNT };

typedef struct {
    volatile int32_t p[P_COUNT];          /* Q16, written by the UI task */
    volatile uint8_t play;                /* the drone runs (PLAY) */
    volatile uint8_t freeze;
    volatile uint8_t max_grains;          /* 4 .. EF_MAX_GRAINS */
    volatile uint8_t shed;                /* grains taken off by the CPU guard */
    volatile uint32_t punch;              /* bit PUNCH_* */
    volatile int8_t note[EF_MAX_NOTES];   /* semitones from C4 */
    volatile uint8_t vel[EF_MAX_NOTES];
    volatile uint8_t nnotes;
    volatile uint32_t note_seq;           /* bumped at every new note */
    volatile uint32_t dbg_bypass;         /* bit 0 tape, 1 filter, 2 send */
} ef_ctl_t;

/* the DSP effect's values (dspfx/echofx.c parameters, in its units) */
enum { FXP_TIME, FXP_FB, FXP_ECHO, FXP_PING, FXP_REV, FXP_T60, FXP_DAMP, FXP_SHIM, FXP_DRY, FXP_WIDTH, FXP_N };

typedef struct {
    int32_t peak;                         /* Q15, since the UI reset it */
    uint8_t limiting;
    uint8_t grains;
    uint8_t center, spread, head;         /* 0..255 of the sample; head 255 = none */
    int8_t oracle_note;
    uint8_t oracle_event, oracle_moves;
    char oracle_name[16];
    uint8_t pulse_step;
    uint16_t pulse_pat;
    int32_t env;                          /* Q16 */
    uint8_t aud;                          /* LISTEN's playhead 1..255, 0 not listening */
    int16_t fx[FXP_N];                    /* the DSP effect's values, as they should be now */
    int32_t agc;                          /* the automatic gain, Q12 */
    uint32_t loads;                       /* the grains' block copies from the SDRAM, a running count */
} ef_meter_t;

void ef_init(void);
void ef_emac_check(void);                /* CHECK=1 builds, at boot: the EMAC loops and cfint forms; a mismatch stops the app */
ef_ctl_t *ef_ctl(void);
const ef_meter_t *ef_meter(void);
void ef_meter_peak_reset(void);
void ef_set_source(const ef_source_t *src);
int ef_source_idle(void);
const ef_source_t *ef_source_now(void);
/* n <= 256 frames: lr = the dry output, send = the effect send (both 24-bit
 * stereo).  ef_post: on the whole mix (dry + the DSP's return, the kernel's
 * audio_post): the automatic gain's measure, LISTEN, the limiter, RESAMPLE,
 * gain_q15 = the output level (MASTER) */
void ef_render(int32_t *lr, int32_t *send, uint32_t n);
void ef_post(int32_t *lr, uint32_t n, int32_t gain_q15);
void ef_panic(void);
void ef_listen(int on, int loop);
int ef_listening(void);
void ef_reset_time(void);

/* the codec's input (the INPUT jacks or the built-in mics, a stereo pair: A = left, B = right): A, B or both,
 * (A + B) / 2, mono */
enum { EF_IN_OFF, EF_IN_A, EF_IN_B, EF_IN_AB };

/* RESAMPLE: the output (dry + the DSP's return) as heard before MASTER,
 * 22 050 Hz mono 16-bit (ef_post); input = EF_IN_A / B / AB: the codec's
 * input instead, from ef_rec_input */
void ef_rec_start(int16_t *buf, uint32_t cap, int input);
void ef_rec_input(const int32_t *lr, uint32_t n);   /* the kernel's audio_input_start callback (the engine's rate) */
void ef_rec_peak(int32_t *l, int32_t *r);           /* the input's peaks (L = A, R = B) since the last call, 16-bit */
uint32_t ef_rec_stop(void);
uint32_t ef_rec_frames(void);
int ef_rec_on(void);

/* the input into the chain: ch = EF_IN_A / B / AB added to the grains after the gate, before the tape, the filter,
 * the drive and the effect send (played over the drone, through its effects), while on; EF_IN_OFF none.  The input
 * must run (audio_input_start with ef_rec_input).  The render measures its lag for ~250 ms after ch is set: with on
 * = 0 it keeps it, silent, so on = 1 sounds at once (10 ms fade) */
void ef_in_mix(int ch, int on);
/* its level into the chain, Q26 (1 << 26 = 0 dB, up to 31.6 = +30 dB): smoothed over ~6 ms */
#define EF_IN_UNITY (1 << 26)
void ef_in_gain(int32_t q26);
/* its dry: the same frames (and fades) straight to the dry out, x the level (MASTER), past the tape, the filter, the
 * dry factor and the send; Q26 as ef_in_gain, 0 none */
void ef_in_dry(int32_t q26);
typedef struct {
    int32_t worst;                        /* the last second's worst slack, frames (IN_MARGIN after a measure) */
    int32_t lag;                          /* frames in the ring at the last read */
    uint32_t cuts, moves;                 /* reads without their frames (restarts), the read position moved */
    uint8_t on;                           /* it sounds (measured) */
} ef_in_stats_t;
void ef_in_stats(ef_in_stats_t *s);
/* (LOG=1 builds, else zeros) the levels along the chain since the last call, peaks in the bus's units (32768 = full
 * scale): the codec's input A and B, the bus after the gate (the drone), the input as added, the bus after the tape
 * (into the filter), the input's dry as added, the dry out, the send, the mix (dry + the DSP's return), the output; the input's frames at full
 * gain; and now: the play gain, the dry factor, the master, the tape's mix (Q15) */
typedef struct {
    int32_t ca, cb, drone, add, chain, indry, dry, send, mix, out;
    uint32_t full;
    int32_t gate, dry_f, master, tape;
} ef_levels_t;
void ef_levels(ef_levels_t *l);

/* fixed-point window value for the UI: w 0..WIN_COUNT-1, x Q16 0..1 -> Q15 */
int32_t ef_window(int w, int32_t x);

#endif
