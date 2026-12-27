/* PADLOOP: a pattern's events, the UI's side (the engine plays them, engine.c seq_tick).  Every change here runs
 * between pl_seq_lock and pl_seq_unlock when the pattern may be playing.  Memory: seq_mem / seq_mem_free (the
 * pool on the unit, malloc on the PC), given by the caller. */
#ifndef SEQ_H
#define SEQ_H

#include <stdint.h>
#include "pl.h"

void *seq_mem(uint32_t bytes);
void  seq_mem_free(void *p);

/* quantize: the grid's ticks (index QZ_*): GRID by strength; SHUFFLE 16 / 8 all the way, shuffle -50..50 (% of the
 * grid the off-beat steps are late) */
enum { QZ_OFF, QZ_32, QZ_16T, QZ_16, QZ_8T, QZ_8, QZ_4T, QZ_4, QZ_S16, QZ_S8, QZ_N };
extern const uint8_t QZ_TICKS[QZ_N];
extern const char *const QZ_NAME[QZ_N];
uint32_t seq_quantize(uint32_t tick, int qz, int shuffle, int strength, uint32_t len);

int  seq_insert(pl_pat_t *p, const pl_ev_t *e);   /* sorted by tick (after those at its tick); 0 ok, -1 no memory */
int  seq_find_open(const pl_pat_t *p, int pad, uint32_t tick, uint8_t pass);   /* the last event of pad at or
                                                 * before tick recorded in pass, len 0: its index, -1 */
uint32_t seq_erase(pl_pat_t *p, int pad);    /* pad's events (-1: all); how many */
int  seq_copy(pl_pat_t *dst, const pl_pat_t *src);   /* 0 ok, -1 no memory */
void seq_free(pl_pat_t *p);                  /* its events (an empty pattern) */
int  seq_double(pl_pat_t *p);                /* twice as long, the events repeated */
/* the hits in [a, b) of the pads in mask (0: all) */
void seq_requantize(pl_pat_t *p, int qz, int shuffle, int strength, const uint32_t *mask, uint32_t a, uint32_t b);
void seq_remove(pl_pat_t *p, int i);         /* event i */
uint32_t seq_purge(pl_pat_t *p);             /* the events erased while it played (PL_PASS_GONE); how many */
int  seq_crop(pl_pat_t *p);                  /* the bars that play (ls, ll) only; 0 ok */
uint32_t seq_drop(pl_pat_t *p, int kind);    /* every event of a motion (PL_EV_*) */
uint32_t seq_cut(pl_pat_t *p, const uint32_t *mask, uint32_t a, uint32_t b);   /* the hits of mask's pads in [a, b) */
void seq_keep(pl_pat_t *p, const uint32_t *mask);   /* only the hits of mask's pads (motions stay) */
/* TR-REC: steps of PL_PPQN / 4 */
#define SEQ_STEP ((int32_t)(PL_PPQN / 4)) /* (signed: shuffle, START go below it) */
int  seq_home(const pl_pat_t *p, const pl_ev_t *e);   /* the step an event belongs to */
void seq_reshuffle(pl_pat_t *p, int from, int to);    /* the steps placed with shuffle `from`: with `to` */
uint32_t seq_count(const pl_pat_t *p, int pad);

#endif
