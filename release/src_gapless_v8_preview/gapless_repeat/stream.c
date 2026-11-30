/* gapless v8: disk streaming for long native loops, 8 tracks.
 *
 * Measured on the unit (diag_stream, 8 tracks, 8 s loop, 2026-11-24):
 *  - one 1.11 s chunk of 8 tracks takes ~1.0-1.15 s to read: the card is
 *    only just faster than real time, so playback needs the stock 3-chunk
 *    ring (3.34 s; v6/v7 had cut it to 2 chunks for the cache -> jumps);
 *  - the disk task accepts at most 2 pending read-aheads (FUN_00014118,
 *    count in 0x300639, decremented in FUN_000140c8).  A third is REJECTED
 *    and the count reset to 0 while reads are in flight: the queue then runs
 *    away (jumps, server stall, hang at STOP).  The stock server never looks.
 *
 * Here:
 *  - rq_send / rq_gate: a read-ahead is only sent while fewer than 2 are
 *    pending; otherwise it waits in a small FIFO, sent in order from the
 *    server's read-ahead tick (FUN_00030c04, hook 0x30c54).  With the loop
 *    armed nothing is read at/after OUT.
 *  - rr_return replaces FUN_00030ed0 (loop return): the ring restarts at
 *    srv_loop_start (= IN + cache - margin, see srv_arm_fix) with ONE chunk
 *    read by locate (fast: ~1 s, well inside the 2.23 s cache) and the rest
 *    of the ring queued as read-aheads.  The stock code read ring - 1 chunk
 *    in one go (2 chunks with the stock ring: ~2 s).
 * All of this lives in the app extension (RAM verified free on the unit).
 */
#include "ghidra.h"

extern void FUN_00024898(u32 *frames, u32 pos, u32 *frac);
extern void FUN_00030b30(u32 r);                      /* IN re-read done */
extern void FUN_00030ba4(u32 r);                      /* read-ahead done */
extern u32  (*DAT_001004f8)(u32 pos, u32 n, u32 cb);  /* disk 3/2: locate + read */
extern u32  (*DAT_00100500)(u32 pos, u32 n, u32 cb);  /* disk 3/5: read-ahead */
extern void ds_re_cb(u32 r) __attribute__((weak));    /* diag_stream, if built in */

#define PENDING     ((s8)MEM8(0x300639))
#define SRV_STATUS  MEM32(0x2ebc84)
#define SRV_TRIG    MEM32(0x2ebc88)
#define SRV_POS     MEM32(0x2ebc8c)
#define SRV_NEXT    MEM32(0x2ebc90)
#define SRV_E80     MEM8(0x2ebc80)
#define SRV_IN      MEM32(0x2ebcd8)
#define SRV_LONG    MEM8(0x2ebce4)
#define SRV_LSTART  MEM32(0x2ebce8)
#define SRV_OUT     MEM32(0x2ebd18)
#define MAIN_SLOT   MEM32(0x100b28)
#define CHUNK       MEM32(0x100a54)

#define EXT  __attribute__((section(".ext.gapless.text")))
#define EXTD __attribute__((section(".ext.gapless.data")))
#define NQ 4

EXTD static struct { u32 pos, n, cb; } q[NQ] = { { 0, 0, 0 } };
EXTD static u32 qn = 0;

EXT static void rq_pop_send(void)
{
    u32 pos = q[0].pos, n = q[0].n, cb = q[0].cb;
    for (u32 i = 1; i < qn; i++) { q[i - 1].pos = q[i].pos; q[i - 1].n = q[i].n; q[i - 1].cb = q[i].cb; }
    qn--;
    DAT_00100500(pos, n, cb);
}

/* send a read-ahead now if the disk task has room and nothing is queued */
EXT void rq_send(u32 pos, u32 n, u32 cb)
{
    if (!qn && PENDING < 2) { DAT_00100500(pos, n, cb); return; }
    if (qn < NQ) { q[qn].pos = pos; q[qn].n = n; q[qn].cb = cb; qn++; }
}

/* FUN_00030c04's read-ahead decision (a2 = 0x2ebc84).  1 = skip this tick */
EXT u32 rq_gate(void)
{
    u32 mode = SRV_STATUS & 0x7f00;
    if (mode != 0x100) qn = 0;                 /* loop gone: drop queued reads */
    if (qn) {
        if (PENDING < 2) rq_pop_send();
        return 1;                              /* queued reads go first */
    }
    if (PENDING >= 2) return 1;                /* never get rejected */
    if (mode == 0x100 && SRV_NEXT >= SRV_OUT) return 1;  /* nothing past OUT */
    return 0;
}

/* replaces FUN_00030ed0 (native loop return / arm) */
EXT u32 rr_return(void)
{
    SRV_POS = SRV_IN;
    FUN_00024898((u32 *)0x2ebcd0, SRV_IN, (u32 *)0x2ebcdc);
    if (SRV_LONG && !SRV_E80) {
        u32 s = MAIN_SLOT;
        u32 rf = MEM32(0x100a64 + 16 * s) / MEM32(0x100a58 + 16 * s);  /* ring frames */
        u32 ch = CHUNK, st = SRV_LSTART;
        SRV_NEXT = st + rf;                    /* whole ring requested below */
        SRV_TRIG = st + ch;
        qn = 0;
        DAT_001004f8(st, ch, (u32)(ds_re_cb ? ds_re_cb : FUN_00030b30));
        for (u32 p = st + ch; p < st + rf; p += ch) {
            u32 n = st + rf - p;
            rq_send(p, n < ch ? n : ch, (u32)FUN_00030ba4);
        }
    }
    SRV_E80 = 1;                               /* DSP on the cache until the locate read is done */
    return 0;
}
