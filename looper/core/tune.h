/* SPDX-License-Identifier: MIT
 * LOOPER's voice tuner: the input's pitch, and the input moved to the nearest note of a scale before it is monitored and
 * recorded.  On the CPU: the input comes into it, not into the effects' DSP (kernel/src/audio.c, PDIR1).
 *
 * Pitch.  The pair's sum at 11 kHz, its normalised autocorrelation (McLeod's).  Looked for at 5.5 kHz over 23 ms, all the
 * lags of 66..1100 Hz, the first peak near the highest one, a slice a piece; then followed every 256 frames (5.8 ms) at
 * 11 kHz round the last one, over the newest two periods (12 ms at least), and at a few periods (the error over their
 * number: under a cent).  The correction comes ~6 ms after the voice at 220 Hz, TN_DELAY counted.
 * Correction.  A delay line read at 2^(cents / 1200) of the speed, eight-tap sinc, whose delay goes round TN_DELAY: half
 * a period (or a few) away from it, a jump of whole periods with a crossfade.  Both channels alike: the image stays.  Where
 * there is no pitch (consonants, breath, silence) the delay goes back to TN_DELAY and the signal passes as it is, bit by
 * bit.  The take's place in time counts it (lp_input).
 *
 * Checks: looper/host (tune). */
#ifndef TUNE_H
#define TUNE_H
#include <stdint.h>

#define TN_DELAY 384u                     /* frames, 8.7 ms: half the longest period and what the taps need */
enum { TN_OFF, TN_LISTEN, TN_CORRECT };
enum { TN_CHROMATIC, TN_MAJOR, TN_MINOR, TN_HARMONIC, TN_PENTA, TN_PENTA_MIN, TN_BLUES, TN_SCALES };

typedef struct {
    uint8_t key, scale;                    /* 0 = C; TN_* */
    uint16_t speed;                        /* ms to go two thirds of the way; 0: at once */
    uint8_t amount;                        /* % */
    uint16_t ref10;                        /* A4, tenths of a Hz */
} tn_par_t;
typedef struct { int voiced; int32_t cents, note; } tn_view_t;   /* cents: 6900 = A4; note: the one it is taken to, semitones */

void tn_init(void);
void tn_set(const tn_par_t *p);           /* any time (UI) */
void tn_start(void);                      /* (audio) from silence */
void tn_run(int16_t *lr, uint32_t n, int mode);   /* (audio) up to 64 frames, in place; TN_CORRECT: TN_DELAY frames later */
void tn_view(tn_view_t *v);
#endif
