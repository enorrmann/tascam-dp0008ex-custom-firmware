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

typedef void (*audio_render_fn)(int32_t *lr, uint32_t frames, void *ctx);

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
extern volatile uint32_t audio_render_max_us, audio_render_sum_us, audio_render_n;
extern volatile int32_t audio_in_peak[4];
extern volatile int audio_in_meter;           /* 1 = keep audio_in_peak up to date (test screens) */
int         audio_start(uint32_t rate, audio_render_fn fn, void *ctx);
void        audio_stop(void);
uint32_t    audio_rate(void);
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
extern volatile int audio_tone_left_only;         /* blocks rendered late */

#endif
