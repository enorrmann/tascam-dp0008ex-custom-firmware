/* SPDX-License-Identifier: MIT
 * (k2.1) Silence through a render made of pieces (sub-blocks, the spans between events).  A render returns 0 when
 * the block is silence and it wrote NOTHING (audio.h: the kernel then takes lr and send as zeros and skips the work
 * on them).  A render of several pieces calls snd_piece after each: a silent piece stays unwritten while every piece
 * before it was silent too; once one sounds, the silent ones get their zeros (those before it and those after).
 * snd_done gives the call's answer.  The rule: work done more often than it changes anything (OPTIMIZATIONS.md
 * section 0); each engine decides when it is silent (its voices, inputs and effect tails). */
#ifndef SILENCE_H
#define SILENCE_H
#include <stdint.h>
#include <string.h>

#ifndef AUDIO_PACKED
#define AUDIO_PACKED 2                    /* (kernel audio.h: a post stage wrote the converter's words itself) */
#endif
#ifndef AUDIO_DRY
#define AUDIO_DRY 2                       /* (kernel audio.h: lr written, the send silent and not written) */
#endif
/* (k2.2) a piece may also answer 2 (audio.h AUDIO_DRY: lr written, the send silent and not written): the send has
 * its own count, zeros written to its silent pieces only once another piece's send sounds */
typedef struct { uint32_t quiet, squiet; int snd, ssnd; } snd_pieces;   /* quiet: the silent frames at the start, not written */
#define SND_PIECES { 0, 0, 0, 0 }

/* the piece at frame at (n frames) of lr / send (send may be 0) has just been rendered; s: 0 silent, 1 it sounded,
 * 2 it sounded and its send is silent (not written) */
static inline void snd_piece(snd_pieces *p, int32_t *lr, int32_t *send, uint32_t at, uint32_t n, int s)
{
    if (s) {
        if (!p->snd && p->quiet)
            memset(lr, 0, p->quiet * 2u * sizeof(int32_t));
        p->snd = 1;
    } else if (p->snd)
        memset(lr + 2u * at, 0, n * 2u * sizeof(int32_t));
    else
        p->quiet += n;
    if (!send)
        return;
    if (s == 1) {
        if (!p->ssnd && p->squiet)
            memset(send, 0, p->squiet * 2u * sizeof(int32_t));
        p->ssnd = 1;
    } else if (p->ssnd)
        memset(send + 2u * at, 0, n * 2u * sizeof(int32_t));
    else
        p->squiet += n;
}
static inline int snd_done(const snd_pieces *p) { return p->ssnd ? 1 : p->snd ? AUDIO_DRY : 0; }
/* for a caller that wants the buffer written whatever the render said (tests, benches) */
static inline void snd_fill(int s, int32_t *lr, int32_t *send, uint32_t n)
{
    if (!s) memset(lr, 0, n * 2u * sizeof(int32_t));
    if (s != 1 && send) memset(send, 0, n * 2u * sizeof(int32_t));
}
#endif
