/*
 * Audio output HAL.
 *
 * The application registers one render callback; the kernel calls it from
 * the audio context with a block of interleaved stereo frames to fill
 * (signed, full scale = +/-AUDIO_FS, i.e. 24-bit range in int32).
 * The callback must not block, allocate or touch the file system.
 *
 * Back ends:
 *   "dma"   - DMA0 feeds PDOR3 (codec DAC + DSP, 16-bit), DMA1 brings the
 *             DSP's output back through PDIR2 (kernel 1.04, audio.c).
 *   "null"  - no sound: a high-priority task calls the callback in real
 *             time (blocks of about 1 ms), so the engine and the sequencer
 *             run with the right timing.
 */
#ifndef AUDIO_H
#define AUDIO_H

#include <stdint.h>

#define AUDIO_FS        0x7fffff          /* full scale of a rendered sample */
#define AUDIO_MAX_BLOCK 256               /* frames per callback, upper bound */

/* lr = dry output; send = the effect send bus (same format), always
 * written by the callback (zeros when nothing is sent) */
typedef void (*audio_render_fn)(int32_t *lr, int32_t *send, uint32_t frames, void *ctx);
/* 1.54: called after the effects return is mixed in, before the output is
 * packed: lr (24-bit scale) may be changed in place (a master stage on the
 * whole mix: level, limiter, recording).  Audio task, SRAM-speed code wanted. */
typedef void (*audio_post_fn)(int32_t *lr, uint32_t frames, void *ctx);

void        audio_init(void);             /* system layer, once at boot */
void        audio_test_tone(uint32_t ms);
void        audio_log_regs(const char *what);
void        audio_capture_start(void);     /* diagnostic, see sys.c */
int         audio_capture_done(void);
void        audio_capture_arm(void);       /* start on the first sound */
extern int32_t cap_out[], cap_in1[], cap_in3[];
#define     CAP_N 8192  /* 440 Hz, replaces the app output */
extern volatile uint32_t audio_irqs, audio_underruns, audio_txerr;   /* irqs = DMA0 blocks, underruns in frames */
extern volatile uint32_t audio_dmaerr, audio_in_irqs, audio_kicks;
extern volatile uint32_t audio_overloads;    /* times the render fell behind real time */
extern volatile uint32_t audio_render_max_us, audio_render_sum_us, audio_render_n;
extern volatile int32_t audio_in_peak[4];
extern volatile int audio_in_meter;           /* 1 = keep audio_in_peak up to date (test screens) */
/* rate 44100, or 22050 (kernel 1.55): the callback and the post stage then run at 22.05 kHz with half the
 * frames per call (32), the send and return at that rate too; the kernel brings the output up to 44.1 kHz */
int         audio_start(uint32_t rate, audio_render_fn fn, void *ctx);
void        audio_stop(void);
uint32_t    audio_rate(void);
void        audio_post(audio_post_fn fn, void *ctx);   /* 0 = none (1.54) */
const char *audio_backend(void);
uint32_t    audio_frames(void);           /* frames rendered since start */
uint32_t    audio_queued(void);
void        audio_pause(int on);          /* diag: IRQ + render task off (1) / on (0) */           /* frames rendered but not yet played (latency) */
uint32_t    audio_load_pct(void);         /* render time / block time, % */
uint32_t    audio_overruns(void);
/* DSP probe (dspprobe.c) */
void        audio_tap(uint32_t *buf, uint32_t words_pow2);   /* 0 = off */
uint32_t    audio_tap_pos(void);          /* words written so far */
void        audio_dac_from_dsp(int on);
/* effects send / return (1.44, dspfx.c) */
void        audio_fx_return(int32_t q15);             /* return level, 0 = not mixed */
int32_t     audio_fx_calibrate(uint32_t timeout_ms);  /* wet latency, frames; -1 = no return */
int         audio_hw_ok(void);                        /* 1 = DMA back end running */
/* (1.56) the audio task's time since boot, in prof_t counts (PROF_HZ, kernel.h): the task's loop (the
 * interrupts that land in it included), the application's render + post, the half-rate stage's own work, the
 * audio interrupts (their bodies) and how many.  Test and CPU-log builds (DM_TEST, DM_RTSTATS), zeros elsewhere.
 * Differences of two reads, as the counts wrap (8 minutes) */
struct audio_prof { uint32_t task, app, fill, isr, isr_n; };
void        audio_prof(struct audio_prof *p);
const char *audio_hb_mode(void);            /* (1.56) the half-band up: "emac" (checked at boot) or "C" */
extern volatile uint32_t audio_send_irqs, audio_send_under, audio_send_drop, audio_send_unov, audio_ret_resync, audio_send_storm, audio_send_resync;
extern volatile int audio_tone_left_only;         /* blocks rendered late */

#endif
