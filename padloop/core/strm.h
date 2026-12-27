/* PADLOOP: the stream slots, shared by the engine (core/engine.c: a voice takes one, reads its ring) and the reader
 * (core/strm.c: fills it from the card).  Each flag has one writer, so no state is lost between the two tasks (the
 * drum machine's sstream.h has one state both write: a STOP written while the reader turns REQ into RUN is lost):
 *
 *   want   (engine) 1: a voice holds the slot (its request written first); 0: let go
 *   state  (reader) FREE / RUN; FREE again only once want is 0 (it may be writing into the ring until then)
 *
 * The engine takes a slot at want 0 and FREE.  Ring frame j is play-order frame skip + j of the voice, stored at
 * index (z + j) & mask; the ring's first PL_SS_GUARD frames are repeated after its end, so a span of up to
 * PL_SS_GUARD frames is contiguous.  z puts the frames of a cluster-aligned read at index 0 or at the ring's middle:
 * those reads go straight from the card into the ring. */
#ifndef STRM_H
#define STRM_H
#include "pl.h"

enum { SS_FREE, SS_RUN };

typedef struct {
    volatile uint8_t want;                /* (engine) */
    volatile uint8_t state;               /* (reader) */
    volatile uint8_t eof;                 /* (reader) the play's end written, or a read failed */
    uint8_t ch;                           /* 1 / 2 */
    uint8_t loopm, rev0;                  /* (request) PL_LOOP_*, the first pass reverse */
    int8_t dir;                           /* (reader) +1 / -1 */
    int16_t *ring;                        /* ((mask + 1) + PL_SS_GUARD) frames + a line */
    uint32_t mask, z;
    volatile uint32_t wr;                 /* ring frames written (reader) */
    volatile uint32_t rd;                 /* ring frames done with (engine) */
    const pl_smp_t *smp;                  /* (request) */
    int32_t a, b, l;                      /* (request) the region, the loop point */
    uint32_t skip;                        /* (request) play-order frames before ring frame 0 */
    int32_t x, lo;                        /* (reader) the next file frame; going down, the lowest */
} pl_ss_t;

extern pl_ss_t pl_ss[PL_STREAMS];
extern void (*pl_ss_kick)(void);

#endif
