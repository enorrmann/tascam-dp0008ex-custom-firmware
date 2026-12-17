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
/* (1.58) a third mono send (fxapi.h FXH_MUX): the render writes it here (24-bit scale, one value a frame, as the
 * send's L), the kernel sends it in the second frame of each pair while audio_send_mux(1) (dspfx_load: a FXH_MUX
 * module) and clears it after each block.  At 44.1 kHz the pair's first frame carries the mean of the two sends, its
 * second the mean of the two aux values: what the DSP's runtime makes of a pair at divider 2 anyway. */
#define AUDIO_AUX_N 64
extern int32_t audio_aux[AUDIO_AUX_N];
void        audio_send_mux(int on);
int32_t     audio_fx_calibrate(uint32_t timeout_ms);  /* wet latency, frames; -1 = no return */
int         audio_hw_ok(void);                        /* 1 = DMA back end running */
/* (1.56) the audio task's time since boot, in prof_t counts (PROF_HZ, kernel.h): the task's loop (the
 * interrupts that land in it included), the application's render + post, the half-rate stage's own work, the
 * audio interrupts (their bodies) and how many.  Test and CPU-log builds (DM_TEST, DM_RTSTATS), zeros elsewhere.
 * Differences of two reads, as the counts wrap (8 minutes) */
struct audio_prof { uint32_t task, app, fill, isr, isr_n; };
void        audio_prof(struct audio_prof *p);
/* (1.59) The codec's input: a stereo pair, the INPUT A / B jacks or the built-in mics (A = left, B = right), each
 * channel with its own gain (knob A / B, and its own mode here), the codec's ADC -> main IIS1 RX -> PDIR1.
 * audio_input_source sets each channel to one of the stock INPUT SETTING modes (its mic switch, GPIO 14 / 17, and
 * its codec input gain, 0x4F / 0x50, over the QSPI); task context, it takes the QSPI.
 * audio_input_start(fn): PDIR1's "full" interrupt (level 6, every 3 frames: ~14,700 a second, only while on)
 * fills a ring at 44.1 kHz; the audio task hands it to fn as it arrives, each pass before the render (not in step
 * with the render: the input is real time, the render runs ahead), interleaved stereo at 24-bit scale (16 bits of it) at audio_rate():
 * at 22.05 kHz through the half-band decimator (halfband.h hb_down_emac: flat to 8.6 kHz, aliases under -55 dB
 * above 13.5 kHz), up to 64 frames a call.  fn runs in the audio task: no blocking, no files.
 * audio_input_stop: no more calls once it returns (from a task below the audio task's priority). */
enum { AUDIO_IN_MIC_LOW, AUDIO_IN_MIC_HIGH, AUDIO_IN_LINE_LOW, AUDIO_IN_LINE_MID, AUDIO_IN_LINE_HIGH, AUDIO_IN_MODES };
typedef void (*audio_input_fn)(const int32_t *lr, uint32_t frames, void *ctx);
int         audio_input_source(int mode_a, int mode_b);   /* 0 = ok, -1 = bad mode, -2 = the QSPI timed out */
void        audio_input_start(audio_input_fn fn, void *ctx);
void        audio_input_stop(void);
extern volatile uint32_t audio_input_irqs, audio_input_over, audio_input_lost;   /* interrupts, PDIR1 overruns, frames lost (the task late) */
extern volatile uint32_t audio_send_irqs, audio_send_under, audio_send_drop, audio_send_unov, audio_ret_resync, audio_send_storm, audio_send_resync;
extern volatile int audio_tone_left_only;         /* blocks rendered late */

#endif
