/* SPDX-License-Identifier: MIT
 * The sample editor's screen (kernel 2.5): the outline, where the loop starts and ends, how many bars it is and at what
 * tempo, its volume, how its end meets its start; heard while it is moved.  What it does to the sound is dsplib/sedit.h,
 * the sample is never changed: the port makes the loop from the se_par_t it gets back (se_read).
 *
 *   PAN 1-6, or <<| |>> and the jog    start, end, bars, tempo, volume, seam        PAN 7, F3   zoom (ASSIGN + F3: out)
 *   jog           a pixel of what is on the screen (tempo: 1 BPM); ASSIGN + jog: 1/16 of it, a frame at least (0.1 BPM)
 *   F1 AUTO       the loop found from its hits (se_auto); ASSIGN + F1: all of the sample again
 *   UN/REDO       the selected value as it is at first; ASSIGN + UN/REDO: all of them as they were when the editor was opened
 *                 (the start stops at the sample's first frame, the end at its last: turned on for half a second, it goes past)
 *   F2 SEAM       the end and the start side by side, and PLAY goes round them only
 *   PLAY STOP     the loop, round and round
 *   F4            done
 * To add it to a port: src/seditui.c and dsplib/sedit.c (rsdot.c) in its Makefile, a sedit_host_t, and a way to sound a se_ring_t
 * (../../../looper: ui/wave.c, core/engine.c preview).  Memory, from the pool while it is open: 64 KB of levels, 128 KB of
 * ring (half of each, or a quarter, when there is no more). */
#ifndef SEDITUI_H
#define SEDITUI_H
#include "kernel.h"
#include "sedit.h"

typedef struct {
    se_src_t src;
    const char *name, *done;               /* the title; F4's word */
    uint32_t out_rate;                     /* the audio's: the ring's frames */
    uint32_t bpm10, name10;                /* se_auto's: the song's tempo; the name's, or 0 */
    uint8_t beats;                         /* a bar's */
    int (*idle)(void);                     /* the port's own work, every ~10 ms; 1: leave (the card went away) */
    void (*play)(se_ring_t *r);            /* sound what is written of it, from r->r on (moving r->r on); 0: stop, and
                                            * return when the audio task has let it go */
    void (*key)(const struct panel_event *e);   /* the keys that are not the editor's (STOP, when nothing plays here); may be 0 */
} sedit_host_t;

/* p: what it starts from and what is left in it, whatever ends it.  The key that did (K_F4: done; K_HOME, K_MENU,
 * K_TRACK_EDIT), SEDIT_GONE (idle said so, or a read failed) or SEDIT_NOMEM */
enum { SEDIT_GONE = -1, SEDIT_NOMEM = -2 };
int sedit_screen(const sedit_host_t *h, se_par_t *p);
/* the last one's, for a log: the sample's levels read, ms (the rest of the editor's work in it); AUTO's own ms (0: not asked), what it
 * found, its conf; the least the ring had ahead while it played, frames, and how many times it was dry */
typedef struct { uint32_t scan_ms, auto_ms, conf, low, dry; int found; } sedit_stats_t;
extern sedit_stats_t sedit_stats;
#endif
