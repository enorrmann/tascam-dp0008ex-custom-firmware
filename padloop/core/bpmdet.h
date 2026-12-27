/* bpmdet.h: the tempo of a recording, from its attacks (control rate: not for the audio task).
 *
 *   struct bpmdet d;
 *   uint16_t *env = pool_alloc(BPMDET_ENV(frames, rate) * 2);
 *   bpmdet_init(&d, rate, env, BPMDET_ENV(frames, rate));
 *   while (...) bpmdet_feed(&d, pcm, n, stereo);      any piece sizes, the whole sound in order
 *   bpm100 = bpmdet_run(&d, 80, 159);                 BPM x 100 in the range, 0 = none found
 *
 * The sound becomes an onset envelope (200 steps a second: the rise of the log level of its low and its high band);
 * the envelope's autocorrelation at a beat, two and four beats picks the tempo inside [lo, hi] (a range of an octave
 * leaves one answer), then the peak is followed out to 8, 16 .. beats, as far as the sound goes: a long steady loop
 * gives hundredths.  32-bit integers only (cfint.h for the sums).  bpmdet_run may be called again with another range.
 */
#ifndef BPMDET_H
#define BPMDET_H

#include <stdint.h>

#define BPMDET_HZ 200u                    /* envelope steps a second */
#define BPMDET_ENV(frames, rate) ((uint32_t)(frames) / ((rate) / BPMDET_HZ) + 1u)

struct bpmdet {
    uint16_t *env;                        /* 0..4095 a step */
    uint32_t cap, n;                      /* steps it takes, steps made (past cap: the sound's rest is not used) */
    uint32_t rate, hop, fill;
    int32_t lp, lp2;                      /* the band split's state, Q8 */
    uint32_t sum[2];
    int32_t lev[2][2];                    /* the bands' last two log levels, Q8 */
};

void bpmdet_init(struct bpmdet *d, uint32_t rate, uint16_t *env, uint32_t cap);
void bpmdet_feed(struct bpmdet *d, const int16_t *x, uint32_t n, int stereo);
uint32_t bpmdet_run(const struct bpmdet *d, uint32_t lo, uint32_t hi);   /* lo, hi: BPM */

#endif
