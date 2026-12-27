/* SPDX-License-Identifier: MIT
 * LOOPER: a sample made into a loop (offline, portable; ui/import.c runs it in the background): a range of 16-bit stereo
 * frames at 44.1 kHz becomes exactly `out` frames.
 *   SM_STRETCH  the time changes, the pitch stays: pieces of the source, spliced where they match (WSOLA); every attack
 *               sm_scan found starts a piece on its own time, so hits stay whole, once each and in place
 *   SM_REPITCH  as a tape: a windowed sinc
 *   SM_CUT      as it is: cut, or silence after it
 * and the pitch (a stretch, then the sinc), reversed, the gain, the loop's end made to meet its start. */
#ifndef SAMPLE_H
#define SAMPLE_H
#include <stdint.h>

enum { SM_STRETCH, SM_REPITCH, SM_CUT };
#define SM_AUTO  99                        /* gain: the peak to -1 dB */
#define SM_NON   2048u                     /* attacks kept, at most */
#define SM_WORK  (320u * 1024u)            /* bytes sm_* need, 16-aligned */

typedef struct {
    int (*get)(void *ctx, uint32_t pos, uint32_t n, uint32_t *dst);   /* frames L << 16 | R & 0xffff; pos + n <= frames.  0 ok */
    void *ctx;
    uint32_t frames;
} sm_src_t;

typedef struct {
    uint8_t fit, rev;
    int8_t pitch, gain;                    /* semitones -12 .. 12; dB, or SM_AUTO */
    uint32_t a, b;                         /* the source's frames a .. b - 1 */
    uint32_t out;                          /* frames to make */
    uint32_t rate;                         /* the source's, 0: 44.1 kHz (SM_REPITCH: whatever it is) */
    uint8_t joined;                        /* its end meets its start already (dsplib/sedit.h's seam) */
} sm_par_t;

typedef struct {
    int (*put)(void *ctx, const uint32_t *x, uint32_t n);             /* 0 ok */
    void (*progress)(uint32_t done, uint32_t total);                  /* may be 0 */
    void *ctx;
} sm_dst_t;

/* 0 ok, -1 a read or a write failed, -2 more than four times as fast */
int sm_render(const sm_src_t *s, const sm_par_t *p, const sm_dst_t *d, void *work);
/* the rate alone: n frames at rate fo of the source, in order, at rate fi */
int sm_convert(const sm_src_t *s, uint32_t fi, uint32_t fo, uint32_t n, const sm_dst_t *d, void *work);
/* the attack nearest to frame a (12 ms at most), from its start; none: a */
uint32_t sm_attack(const sm_src_t *s, uint32_t a, void *work);
#endif
