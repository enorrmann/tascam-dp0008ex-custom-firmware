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
/* (k2.2) AUDIO_CHUNK: the frames of a render call at 44.1 kHz (half of them at 22.05): 64, or 128 in a port's CFLAGS
 * (-DAUDIO_CHUNK=128), the whole DMA block in one call.  An engine's fixed work a call (each voice's set-up: its
 * envelope, its window's prefetch, its span's bounds) then goes over twice the frames.  Nothing is heard later: the
 * calls of 64 came in pairs back to back anyway (a block is rendered when the converter has taken one), so a command
 * never reached the second of a pair.  The cost: the two call buffers twice the size (1 KB more of SRAM) and the
 * engine's own. */
#ifndef AUDIO_CHUNK
#define AUDIO_CHUNK 64
#endif

/* lr = dry output; send = the effect send bus (same format), both written by the callback (zeros when nothing is
 * sent).  (k2.1) Returns 1 when it wrote them; 0 when the block is silence: NEITHER written, the kernel takes both
 * as zeros (no send packed: once the ring holds only zeros nothing is written there; the effects return mixed only
 * if it brings sound; the output blocks the same).  An engine returns 0 only when nothing of it sounds any more:
 * voices, inputs, its effects' tails (each engine knows them; OPTIMIZATIONS.md section 0).
 * (k2.2) AUDIO_DRY: lr written, the send silent and NOT written (nothing goes to the DSP's effect: its level at 0, no
 * voice on a send bus): the kernel packs no send, and once the ring holds only zeros its interrupt is parked as in a
 * silence (11,025 a second less) and a return that brings nothing is not mixed. */
#ifndef AUDIO_DRY
#define AUDIO_DRY 2                       /* (dsplib/silence.h has it too: the engines' PC builds) */
#endif
typedef int (*audio_render_fn)(int32_t *lr, int32_t *send, uint32_t frames, void *ctx);
/* 1.54: called after the effects return is mixed in, before the output is packed: lr (24-bit scale) may be changed
 * in place (a master stage on the whole mix: level, limiter, recording).  Audio task, SRAM-speed code wanted.
 * (k2.1) sound 1: lr holds the mix; 0: the mix is silence and lr was NOT written (garbage): the post returns 0 (the
 * output silence, lr not read) or writes all of lr itself and returns 1.  Returns 1 when lr holds the output.
 * (k2.2) out: where the converter's words of these frames go (one a frame, L in 31:16 and R in 15:0: cfint.h
 * cf_pack_dac(l, r), rounded and saturated).  A post whose last loop already has each sample in a register (its
 * master level) writes them there itself and returns AUDIO_PACKED: the kernel then does not read lr (its own pass over
 * the block, ~35 cycles a frame, gone).  Returning 1 as before, the kernel packs lr. */
#ifndef AUDIO_PACKED
#define AUDIO_PACKED 2
#endif
typedef int (*audio_post_fn)(int32_t *lr, uint32_t *out, uint32_t frames, int sound, void *ctx);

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
#define AUDIO_AUX_N AUDIO_CHUNK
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
/* (2.2, 2026-12-25 b) the same a part at a time (a log build of LOOPER: what the input does after each): the mic switches,
 * 0x57, 0x5A, the gain of A, of B */
#define AUDIO_IN_SW  1u
#define AUDIO_IN_57  2u
#define AUDIO_IN_5A  4u
#define AUDIO_IN_GA  8u
#define AUDIO_IN_GB  16u
#define AUDIO_IN_ALL 31u
int         audio_input_source_part(int mode_a, int mode_b, unsigned parts);
void        audio_input_start(audio_input_fn fn, void *ctx);
void        audio_input_stop(void);
/* (2.2, 2026-12-25) a codec that came up wrong gives exact zeros: a second of them and it is taken down, reset and set up
 * again (1.2 s, the output muted), twice at most.  sys_get_event calls it; a UI that waits any other way calls it itself.
 * audio_input_dead: 0 alive, 1 / 2 cycled once / twice, 3 no use; audio_codec_sets: how many times it was
 * set again or cycled.  (k2.4) No call waits: the cycle goes a step a call.
 * audio_codec_off: the codec's power down, for hw_power_off only (interrupts masked, 0.8 s) */
void        audio_codec_off(void);
void        audio_input_watch(void);
#ifndef DM_NOLOG                             /* (log builds only) */
/* (2.2, 2026-12-25 b) the codec asked what is wrong (audio.c codec_probe): audio_input_watch does it when
 * audio_input_probe asked, and only then (k2.4: it holds its caller 3 s).  A row a step: why (3 asked), the step
 * (0 as it was, 1 0x57, 2 0x52, 3 0x51, 4 0x5A and the gains, 5 the rest to 0x59, 6 the mic switches turned over, 7 back),
 * the peak of A and B and 10 x the mean of |x| of each over 200 ms, 16-bit scale.  audio_probe_n counts the rows. */
#define AUDIO_PROBE_ROWS 16u
void        audio_input_probe(void);
extern volatile uint32_t audio_probe_n;
extern uint16_t audio_probe_row[AUDIO_PROBE_ROWS][6];
#endif
#ifdef AUDIO_SPY                             /* (a log build) the words as they are: from the codec (in), or a block to it and
                                              * the DSP's return for it (out, ret; ret 0: none). In the audio task */
typedef void (*audio_spy_fn)(const uint32_t *in, const uint32_t *out, const uint32_t *ret, uint32_t frames);
extern volatile audio_spy_fn audio_spy;
#endif
extern volatile uint8_t audio_input_dead;
extern volatile uint32_t audio_codec_sets;
/* (2.2) the codec's collapse (both channels loud and equal: audio_input_watch gives
 * the application silence for its input while it lasts, k2.4; the output plays on):
 * how many; and, as diagnostics, the twin frames seen, the frames with both at the rails, the watch's passes with a word out of frame (PDIR1's ~s s), PDIR1's
 * L / R resyncs (INTERRUPTSTAT bit 11) */
extern volatile uint32_t audio_codec_collapses, audio_input_twins, audio_input_rails, audio_input_frm, audio_input_resync;
extern volatile uint32_t audio_input_irqs, audio_input_over, audio_input_lost;   /* interrupts, PDIR1 overruns, frames lost (the task late) */
extern volatile uint32_t audio_send_irqs, audio_send_under, audio_send_drop, audio_send_unov, audio_ret_resync, audio_send_storm, audio_send_resync;
extern volatile uint32_t audio_ret_quiet;    /* (k2.2) passes whose return was not mixed (the send parked, nothing back) */
extern volatile uint8_t audio_send_bench;   /* (k2.1) RTBENCH: the send's rare path (C) keeps its ring full, the
                                             * level-6 windows (the audio task masked) then time the common one */
extern volatile int audio_tone_left_only;         /* blocks rendered late */

#endif
