/* PADLOOP: the engine's sample rate, in one place: a build option (Makefile SR=44100, the default, or SR=22050).
 *
 * 44 100 Hz (the default, as the drum machine): the whole band, samples kept to ~20 kHz.
 * 22 050 Hz (SR=22050, PORTING.md rule 6): the kernel's half rate (audio_start(22050): the output goes back up to
 * 44.1 kHz through a 31-tap half-band FIR, flat to 8.6 kHz, -1.4 dB at 10 kHz; samples cut at ~10 kHz on import).
 * Half the per-sample work of every voice, bus effect, looper and skip-back write, and twice the seconds of sample
 * memory.
 * Samples are kept at this rate: a WAV at another rate is converted when it is imported, so a voice at its own pitch
 * steps exactly one frame a frame.  A project records its rate (ui/proj.c): the other build does not touch it.
 * Every time and frequency of the engine is written from PL_SR (the host tests run at both: host/Makefile SR=).
 */
#ifndef PLRATE_H
#define PLRATE_H

#ifndef PL_SR_HZ
#define PL_SR_HZ 44100
#endif
#if PL_SR_HZ != 22050 && PL_SR_HZ != 44100
#error "PL_SR_HZ: 22050 or 44100"
#endif
#define PL_SR ((uint32_t)PL_SR_HZ)

/* frames of the engine's block: the kernel's render call, a whole DMA block (the Makefile's AUDIO_CHUNK=128, k2.2):
 * 128 at 44.1 kHz and 64 at 22.05 (2.9 ms both).  It was 32 at both rates, a 64-frame call at 44.1 rendered as two:
 * every voice's fixed work a block (its pad's fields, the envelope, the prefetch's plan and DMA start, the span's
 * bounds: ~920 cycles, more than mixing its 32 frames) was paid four times in the time it is paid once now.  Events
 * keep their frame inside the block (a voice's delay); a command was never heard sooner than a DMA block (audio.h
 * AUDIO_CHUNK).  The bus effects still run in pieces of PL_FXBLK (their parameters' smoothing and stepped
 * coefficients as before). */
#ifndef PL_BLK                            /* (host/Makefile's blkcheck renders the same scene at another size) */
#if PL_SR_HZ == 44100
#define PL_BLK    128u
#else
#define PL_BLK    64u
#endif
#endif
#define PL_FXBLK  32u                     /* frames of a bus effect's piece */
#define PL_PPQN   96u                     /* sequencer ticks a quarter note */
#define PL_MS(ms) ((uint32_t)((uint64_t)(ms) * PL_SR_HZ / 1000u))   /* constants only (64-bit at compile time) */

#endif
