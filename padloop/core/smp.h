/* PADLOOP: what is done to a sample's data (the UI task's; portable, the host tests run it). */
#ifndef SMP_H
#define SMP_H

#include <stdint.h>
#include "pl.h"

/* the waveform's outline: w columns of [a, b), the peak of each (0..255), reading at most `reads` frames a column */
void smp_peaks(const int16_t *pcm, int stereo, uint32_t a, uint32_t b, uint8_t *out, int w, uint32_t reads);
/* to -0.3 dBFS; returns the gain applied (Q12, 4096 = none) */
uint32_t smp_normalize(int16_t *pcm, uint32_t samples);
/* a tempo for a loop of this length: 1, 2, 4 or 8 bars of 4/4 between 70 and 140 BPM (x 10) */
uint32_t smp_bpm_guess(uint32_t frames);
/* chop [a, b): n equal parts (their starts into at[], n + 1 with b) */
void smp_chop_equal(uint32_t a, uint32_t b, int n, uint32_t *at);
/* chop [a, b) at its attacks: starts into at[] (the first is a), at most max; returns how many.  sens 0..100 */
int smp_chop_attacks(const int16_t *pcm, int stereo, uint32_t a, uint32_t b, int sens, uint32_t *at, int max);
/* chop [a, b) where the level passes lvl (16-bit scale) after 50 ms below it: as smp_chop_attacks */
int smp_chop_level(const int16_t *pcm, int stereo, uint32_t a, uint32_t b, int32_t lvl, uint32_t *at, int max);
/* the frame nearest p where the sound crosses zero (within +-w) */
uint32_t smp_zero_near(const int16_t *pcm, int stereo, uint32_t p, uint32_t lim, uint32_t w);

#endif
