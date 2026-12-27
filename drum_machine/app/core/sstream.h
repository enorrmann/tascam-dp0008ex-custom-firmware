/*
 * Streamed samples: only the head of the sample is in memory, the rest
 * comes from the card while it plays.
 *
 * A voice of a streamed sample plays its first frames from the head (so it
 * starts at once) and takes a stream slot: a ring of int16 frames that the
 * stream service fills from the file, in play order (it wraps at the loop
 * end by itself).  The engine (audio context) only reads the ring; the
 * service (its own task on the unit, called by hand on the PC) is the only
 * one that reads the files.  Ownership of a slot:
 *
 *   FREE  engine: may take it, writes the request, then sets REQ
 *   REQ   service: starts reading at `first`, sets RUN
 *   RUN   service writes frames [wr..), engine reads [rd..wr)
 *   STOP  engine is done with it; the service sets FREE between reads
 *
 * Ring index k = play frame (head length + k); frame k is at
 * ring[(k & SS_MASK) * ch].  The first SS_GUARD frames are repeated after
 * the end of the ring, so a span of up to SS_GUARD frames is contiguous.
 *
 * Card reads start on a 512-byte boundary and are whole sectors, so FatFs
 * moves them straight from the card (no copy through its sector buffer);
 * the file has a fast-seek map (dmf_fastseek), so a seek reads nothing.
 */
#ifndef SSTREAM_H
#define SSTREAM_H

#include "dm.h"

#define SS_COUNT   12               /* streamed voices at once */
#define SS_RB      32768            /* card read: one FAT cluster, at a cluster boundary of the
                                     * file (FatFs reads at most one cluster per call) */
#define SS_RING_BYTES 65536         /* ring of int16 frames: two reads */
#define SS_GUARD   256              /* frames repeated after the ring end */
#define SS_HEAD_MIN 7000            /* frames: the head of a streamed sample is at least this
                                     * (~160 ms), and ends on a read boundary of the file */

enum { SS_FREE, SS_REQ, SS_RUN, SS_STOP };

struct dm_stream {
    volatile uint8_t state;
    uint8_t  loop;
    int16_t *ring;                  /* SS_RING_BYTES + guard; 0 = none */
    uint32_t mask;                  /* frames in the ring - 1 (16384 stereo, 32768 mono) */
    volatile uint32_t wr;           /* frames written (ring index) */
    volatile uint32_t rd;           /* engine: frames before this one are done */
    /* request, written by the engine while FREE */
    const struct sample *smp;
    uint32_t first;                 /* first file frame to deliver */
    uint32_t end;                   /* file frame where the region ends */
    uint32_t ls, le;                /* loop: after le-1 comes ls */
    /* service */
    uint32_t fpos;                  /* next file frame */
    uint32_t next_off;              /* file offset of the next read (multiple of SS_RB) */
    uint8_t  carry[8], carry_n;     /* bytes of frame fpos read already (frame cut by a read) */
    uint8_t  seek;                  /* next read starts again from fpos */
    uint8_t  eof;
};

struct sstream_stats {
    uint32_t reads, kbytes;         /* card reads, KB read */
    uint32_t underruns;             /* engine: sub-blocks that found no data */
    uint32_t busy;                  /* voices that found no free slot (head only) */
    uint32_t errors;                /* failed card reads */
    uint32_t max_us;                /* longest read (unit only) */
    uint32_t rd_us, cv_us;          /* time in card reads / in conversion (unit only) */
    uint32_t slow;                  /* engine: sub-blocks of streamed voices on the per-frame path */
    uint32_t reqs;                  /* engine: streamed voices started */
    uint32_t fs_fail;               /* fast-seek map could not be made */
    uint32_t conv_frames;           /* frames converted into the rings */
    uint32_t seeks;                 /* reads that had to jump (start off the head, loop wrap) */
    uint32_t head_frames;           /* frames a loop took back from the head in memory */
    uint32_t direct;                /* 16-bit reads that went straight into the ring */
    uint8_t  active, peak;          /* slots in use now / most at once */
};

extern struct dm_stream dm_streams[SS_COUNT];
extern struct sstream_stats ss_stats;

/* UI side */
int  sstream_rings(void);           /* allocate the rings (once a streamed sample
                                     * exists); 0 = ok */
void sstream_rings_free(void);      /* no streamed sample left */
uint32_t sstream_ring_bytes(void);  /* memory the rings take now */
void sstream_forget(const struct sample *s);   /* wait until no slot uses s
                                                * (its voices killed first) */
void sstream_hold(int on);          /* 1: no card reads until 0 (USB mode) */
void sstream_set_task(int on);      /* a task runs sstream_service() */
extern void (*sstream_kick)(void);  /* (k2.1) a slot requested (engine): the task woken (it sleeps when none runs) */
int  sstream_active(void);          /* (k2.1) slots running at the last service: 0 = the task may sleep until a kick */

/* service: one card read at most; 1 = did something (call again) */
int  sstream_service(void);

/* platform: microseconds clock for max_us (0 on the PC) */
uint32_t dm_us(void);

#endif
