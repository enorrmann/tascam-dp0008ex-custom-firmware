/* SPDX-License-Identifier: MIT
 * LOOPER: the engine (core/engine.c: audio task; core/store.c: disk task).  Portable C, 44.1 kHz.
 *
 * Time.  Everything counts output frames.  A bar is a whole number of frames (lp_tempo) and a loop a whole number of
 * bars (1, 2, 4 ..: as long as the card has room, 3.4 hours at most), so loops of different lengths never drift.  `pos` is the place in the cycle (the longest
 * loop); a track plays at that bar and place of its own.  A recording starts at bar 1: when the cycle comes round (with no loop yet:
 * the next bar), or after the count-in; bar 1 is there from then on.
 *
 * Tempo.  It may change at any frame.  A loop keeps the frames a bar it was made with (lp_ply_t.bar); at another tempo it is
 * read faster or slower, as a tape, each piece to where the bar says it is at its end: no step, no drift; at its own tempo it
 * is its file's samples.  A take coming in goes on with the bars it began with: the input is read at the inverse rate
 * (vari).  The same loop made for another tempo (stretched: ui/import.c) takes its place while it plays: lp_swap reads
 * it into the one lp_ply_t more there is, it runs along silent, then the two are crossfaded.
 *
 * Input and output.  What is rendered now is heard about 512 frames later, and what the player answers to it comes in
 * later still.  The input's frames are numbered with the output frame heard when they were played (lp_input), so a take
 * lies on the bar the player heard.
 *
 * The threshold (thr).  Stopped: the armed track's bar 1 is where the input goes over it, and the transport starts there.
 * Running, an empty track: its take comes in from every bar 1 it could start at, and starts again at the next one for as
 * long as nothing goes over (wait), so what is kept has its bar 1 in time wherever in it the player comes in.
 *
 * Inserts.  A track may have an effect of its own on the CPU (insfx.c), between its loop and its fader: the loop goes into it
 * at its own level and what comes out has the track's gains, so an echo rings on after STOP.  A file with the effect in it
 * already (FREEZE: insoff.c, ui/import.c) says so in its id, LP_WET: it goes past the insert, which then does not run.
 *
 * Memory and card.  The SDRAM's blocks of 32 KB (LP_BFR frames) are everybody's (engine.c share): a track with nothing has
 * none.  LP_MIN of them play a loop of any length: its first LP_HEAD (a start never waits for the card) and a round for the
 * others, read ahead of the play position by the disk task.  What is left over keeps whole loops in memory, the shortest
 * first: their round grows to all of the loop, and once it has gone in the card is not read any more.  They give it back,
 * playing, when another track needs its LP_MIN.  A take is written into its blocks as it comes in, more of them while there
 * are, and the disk task writes them to its file; when it closes it plays from its first blocks at once.
 *
 * Tasks.  Audio: lp_render, lp_post, lp_input.  Disk: lp_disk_step.  UI: everything else (lp_cmd is a queue). */
#ifndef LP_H
#define LP_H
#include <stdint.h>
#include "sedit.h"
#define INL_LP static inline __attribute__((always_inline))

#define LP_SR       44100u
#define LP_TR       8
#define LP_PLY      (LP_TR + 1)            /* loops in memory: a track's each, and the one being swapped in */
#define LP_BLK      128u                   /* frames a render piece, at most (AUDIO_CHUNK) */
#define LP_BSH      13
#define LP_BFR      (1u << LP_BSH)         /* frames of a block: 32 KB, one card command */
#define LP_BBYTES   (LP_BFR * 4u)
#define LP_HEAD     4u                     /* blocks of a long loop always in memory: 0.74 s */
#define LP_MIN      12u                    /* blocks that play a longer one, or take it in: the head and a round of 1.5 s */
#define LP_GOOD     16u                    /* with these the card may stop for 2 s: what a take has and a loop from the card, while there are */
#define LP_MAXMEM   256u                   /* blocks in all, at most: 8 MB from the first to the last */
#define LP_MINMEM   (LP_PLY * LP_MIN + 1u) /* at least: LP_MIN for everybody, and the one the card's driver may be reading into */
#define LP_SEAM     256u                   /* the crossfade at a loop's end, into what came in before its start */
#define LP_PRE      4096u                  /* frames kept from before a take's start: 93 ms (a first hit ahead of the beat) */
#define LP_HIST     8192u                  /* the input's last frames, always kept: they become a take's pre */
#define LP_PRESTR   (LP_PRE + 4u)          /* a loop's pre: and the loop's first frame after them */
#define LP_PREBYTES ((LP_PLY * LP_PRESTR + LP_HIST) * 4u)   /* lp_init's pre */
#define LP_MAXFR    (1u << 29)             /* a take, frames: a 2 GB file, 3.4 hours (positions are signed 32-bit) */
#define LP_MAXBARS  32768u                 /* and bars (16 bits); the card's free space comes first (ui/disk.c) */
#define LP_RECSTEPS 11                     /* lengths to choose beforehand: 1, 2, 4 .. 1024 bars */
/* what lp_input's count does not see, frames: 16 in the output's and the input's FIFOs and on their way through the task
 * (measured on the emulator, tools/bench: a take lay 16 frames early), 40 in the codec's filters, out + in (an estimate:
 * not measured on the unit) */
#define LP_IOLAT    (16 + 40)
#define LP_MAXBEATS 8
#define LP_BPM_MIN  400                    /* tenths */
#define LP_BPM_MAX  3000

enum { LP_EMPTY, LP_LOAD, LP_LOOP, LP_REC };                 /* a track */
enum { TK_NONE, TK_REC, TK_TAIL, TK_DONE };                  /* its take: coming in; closed, on its way to the card; there */
enum { CLICK_OFF, CLICK_REC, CLICK_ON };                     /* count-in and takes only; always */
enum { MON_OFF, MON_AUTO, MON_ON };                          /* AUTO: a track armed or recording */
enum { FMT_STEREO, FMT_A, FMT_B, FMT_AB };                   /* what of the pair is recorded */
enum { LPE_NONE, LPE_SLOW };                                 /* a take given up: the card behind */

/* UI -> audio, in order (lp_cmd) */
enum { OP_PLAY, OP_STOP, OP_FINISH, OP_ARM, OP_DISARM, OP_ABORT, OP_CLEAR, OP_LOAD, OP_SWAP };

typedef struct {                           /* a loop in memory, as it plays */
    uint8_t *map;                          /* its blocks (lp_at): the loop's first LP_HEAD, then the round's (res: the loop's, in order) */
    uint32_t own, ring;                    /* how many; of them the round's */
    int16_t *pre;                          /* LP_PRE frames before its start, and its first one again */
    uint32_t len, nblk;                    /* frames (0: none), blocks */
    uint32_t bar;                          /* its frames a bar: the tempo it was made at */
    uint32_t ri, rf;                       /* its frames an output frame, 32.32 (1, 0: at its own tempo) */
    volatile uint32_t id;                  /* its file (song.h take_t); 0: the take its track has just recorded */
    uint32_t ph, fr;                       /* the place it plays next: frame, 16 bits of fraction */
    int32_t cur_b;                         /* the round's block playing, -1: in the head (or resident) */
    uint32_t next_b;                       /* the round's block after it */
    volatile uint32_t gen, sb, seq;        /* a new round: its first block; blocks of it played */
    volatile uint32_t fgen, fill;          /* disk: the round it fills; blocks of it read */
    uint32_t nb, ld_b;                     /* disk: the next block of the round; of a load */
    uint16_t bars;
    volatile uint16_t lead;                /* the last frames of pre the loop ends with: LP_SEAM, or more when the first hit
                                            * began before bar 1 (all of it is kept, where it was played) */
    volatile uint8_t ready;                /* a load is in */
    uint8_t res, no;                       /* res: all of it in memory; no: 0 .. LP_PLY - 1 */
    uint8_t wet;                           /* id has LP_WET */
} lp_ply_t;

typedef struct {
    lp_ply_t *volatile p;                  /* its loop; the take coming in is written into the same blocks */
    int32_t tgt[4], cur[4];                /* gains, Q31: dry L R, send L R (UI: tgt; audio: cur) */
    uint32_t a;                            /* a take: the output frame it starts at */
    uint32_t tb;                           /* its frames a bar: the tempo's where it began */
    volatile uint32_t tlen, n;             /* its length (0: not known yet), frames in */
    volatile uint32_t tbars;               /* tlen's bars */
    uint32_t done;                         /* disk: its blocks written, of the start dgen */
    uint32_t xi, xf, si, sf;               /* the tempo moved while it comes in: the output frame its next one was heard
                                            * at, 32.32, and the step from one to the next */
    int16_t last[2];                       /* the input's frame before this piece */
    volatile uint8_t tgen, dgen;           /* a take's starts (audio); the one the disk task is at */
    uint32_t pre_w;                        /* a in the input's count */
    volatile uint16_t pre_n;               /* of p->pre, in place */
    volatile uint8_t st, tk, rel;          /* rel: fades out, then this state + 1 */
    uint8_t mute, vs;                      /* vs: xi .. are in use */
    uint32_t new_len, new_id;              /* OP_LOAD's */
    uint16_t new_bars;
    uint8_t patched;
    volatile uint16_t maxb;                /* the bars the card has room for in its take's file (disk task) */
} lp_trk_t;

typedef struct {
    /* set by the UI */
    int32_t master;                        /* Q15 */
    int32_t in_gain[2];                    /* Q27: 1 << 27 = 0 dB, up to 24 dB */
    int32_t mon_g, mon_send;               /* Q31 */
    int32_t click_g;                       /* Q15 */
    uint8_t click, countin, monitor, fmt, fx_insert;
    uint16_t rec_bars;                     /* 0 = free */
    int32_t thr;                           /* 16-bit level that starts a take, 0 none */
    uint8_t tune_rq;                       /* the voice tuner (tune.h: TN_*); taken when no take is coming in */
    int32_t io_lat;                        /* frames in the converters, out and in (LP_IOLAT) */
    /* the transport (audio) */
    uint8_t run, stopping, closing, stop_after;
    uint8_t early;                         /* PLAY: before bar 1, the loops' leads alone */
    uint8_t tick_, snap_;                  /* pos has just come to a beat; the next piece's gains at once (a start) */
    int8_t armed, rec;                     /* tracks, -1 none */
    uint8_t tune;                          /* tune_rq as it is */
    volatile uint8_t wait;                 /* rec's take: nothing over thr yet */
    uint8_t hit_on;
    uint32_t hit, thr_from;                /* the last time over it, output frame; not before this input frame */
    int32_t rec_pos, rec_bar;              /* pos and bar at the take's bar 1 */
    volatile uint8_t err;                  /* LPE_*: the UI clears it */
    volatile uint8_t aborted;              /* 1 + the track whose take was given up: the UI clears it */
    uint32_t now;                          /* output frames rendered since the start */
    int32_t pos;                           /* frames since bar 1 (negative: the count-in) */
    uint32_t rem;                          /* 1/4096 of a frame more: what the tempo's changes left over */
    int32_t bar;                           /* pos's bar */
    uint32_t beat;                         /* and beat */
    uint32_t cyc, cyc_bars;                /* the longest loop; 0: none */
    uint32_t bar_fr, beats, bpm10;
    uint32_t max_bars;                     /* of this tempo's: LP_MAXFR */
    uint32_t beat_at[LP_MAXBEATS + 1];
    int16_t *mem;                          /* the blocks */
    uint32_t mem_n, mem_free, mem_more;    /* how many; nobody's; of them a take may still have */
    volatile uint8_t share;                /* who has which is to be looked at again */
    volatile uint16_t io_b;                /* the one the disk task is reading into, LP_MAXMEM none */
    uint32_t in_n;                         /* input frames so far */
    int32_t in_off;                        /* output frame heard - input frame (before io_lat) */
    int32_t in_dev;
    uint8_t in_lock;
    /* figures (LOG) */
    volatile int32_t in_pk[2], out_pk;     /* 16 bits; the reader clears them */
    volatile int32_t mt_pk[2];             /* in_pk for the meter */
    uint32_t under, late, spans, blocks, mon_cuts, mon_jumps, takes, swaps;
    volatile uint8_t ins_run, ins_cut;     /* tracks, a bit each: the insert runs; turned off, the CPU did not get there (until
                                            * the next lp_insert of any) */
    volatile uint8_t under_tr;             /* under's tracks, a bit each; the reader clears them */
    uint32_t io_err, rd_n, wr_n;
    int32_t min_left;                      /* the least a stream had ahead of it, frames */
} lp_eng_t;

extern lp_trk_t lp_t[LP_TR];
extern lp_eng_t lp_e;

/* mem: n blocks, 16-aligned; pre: LP_PREBYTES, 16-aligned; LP_GUARD bytes more at the end of each (the mixing loop looks one
 * frame past its last) */
#define LP_GUARD 16u
void lp_init(int16_t *mem, uint32_t n, int16_t *pre);
uint32_t lp_more_mem(int16_t *mem, uint32_t bytes);   /* before any audio: another piece, above mem; the blocks it gave (they lie whole
                                                    * blocks from the first piece's: a part of one is lost) */
INL_LP int16_t *lp_at(const lp_ply_t *p, uint32_t slot) { return lp_e.mem + ((uint32_t)p->map[slot] << (LP_BSH + 1)); }
/* n frames of memory (LP_GUARD bytes more after them) straight to the output, the transport apart; x 0: stops, and
 * lp_previewing() 0 says the memory is free */
void lp_preview(const int16_t *x, uint32_t n);
int  lp_previewing(void);
void lp_preview_ring(se_ring_t *r);        /* the same from a ring that is written while it sounds (sedit.h: the sample editor); 0: stops */
int  lp_tempo(uint32_t bpm10, uint32_t beats);     /* at any time.  0: done; -1: other beats a bar, with a loop or a take there; or
                                                    * a loop of hours that would not fit in pos */
uint32_t lp_bar_frames(uint32_t bpm10, uint32_t beats);
int  lp_empty(void);                               /* no loop, no take */
void lp_gains(int t, int vol, int pan, int send);  /* 0..127, pan 64 = centre; t's mute goes in */
int  lp_cmd(int op, int arg);                      /* 0: queued */
int  lp_load(int t, uint32_t id, uint32_t len, uint32_t bars);   /* the loop in t's file id: read by the disk task, then plays */
int  lp_swap(int t, uint32_t id, uint32_t len, uint32_t bars);   /* the same with no gap: what t plays goes on until the other can take its place.
                                                    * One at a time: -1 while lp_swapping().  It may be given up (t recorded over,
                                                    * loaded, cleared): then t's p->id is not id at the end */
int  lp_swapping(void);
#define LP_WET 0x10000u                    /* with a file's id: its insert is in it, at half the level */
/* t's insert: an effect of mfx.h (0 none), on or not, its six values */
void lp_insert(int t, int type, int on, const int16_t *v);
uint32_t lp_ins_need(int t);               /* bytes of memory it asks for now, 0 none; what it has */
uint32_t lp_ins_have(int t);
void lp_ins_mem(int t, void *mem, uint32_t bytes);   /* 0: taken away: free it a render later (lp_e.blocks) */
void lp_busy(uint32_t part);               /* audio task, a block's time: 64 = all there is */
lp_ply_t *lp_shadow(int *t);                /* disk: the one being swapped in and its track, or 0 */
void lp_kick(void (*fn)(void));                    /* wakes the disk task */
void lp_locks(uint32_t (*lock)(void), void (*unlock)(uint32_t));   /* the audio task kept out for some instructions of the disk task's */
uint32_t lp_lock(void);
void lp_unlock(uint32_t s);

/* the samples' windows by DMA (kernel prefetch.h) */
typedef const void *(*lp_pf_start_fn)(void *dst, const void *src, uint32_t bytes);
typedef void (*lp_pf_wait_fn)(void);
void lp_prefetch(lp_pf_start_fn start, lp_pf_wait_fn wait, int16_t *b0, int16_t *b1, uint32_t cap);

/* audio task: 24-bit scale, interleaved; the kernel's contract (audio.h): 0 silence, 1, AUDIO_DRY / AUDIO_PACKED */
int  lp_render(int32_t *lr, int32_t *send, uint32_t n);
int  lp_post(int32_t *lr, uint32_t *out, uint32_t n, int sound);
void lp_input(const int32_t *lr, uint32_t n, uint32_t queued);   /* queued: output frames rendered, not played yet */

/* what the player hears now (UI) */
typedef struct {
    uint8_t run, countin;                  /* countin: bars left, 0 none */
    int8_t rec, armed;
    uint8_t closing, stop_after;
    uint8_t wait;                          /* the armed track waits for the threshold */
    int32_t bar;                           /* from 0 */
    uint32_t beat, in_beat;                /* in_beat: sixteenths of the beat gone */
    uint32_t cyc_bars, rec_bars;           /* rec_bars: the take's length when known */
    uint32_t to_start;                     /* bars until the armed track starts */
    uint32_t prog[LP_TR];                  /* 0..16: where each loop is */
} lp_view_t;
void lp_view(lp_view_t *v);

/* disk task (store.c).  Block b of p, a loop of track t: rd its file into dst; wr the take's: src, frames of it.  0 = ok */
typedef struct {
    int (*rd)(int t, const lp_ply_t *p, uint32_t b, int16_t *dst, uint32_t frames);
    int (*wr)(int t, uint32_t b, const int16_t *src, uint32_t frames);
    int (*wr_ok)(int t);                   /* t's take file has room for its next block */
    void (*lead)(int t, lp_ply_t *p);      /* p's first block is in: its pre and lead, if its file has them (may be 0) */
} lp_io_t;
int  lp_disk_step(const lp_io_t *io);      /* the most urgent block; 0 = nothing to do */
int32_t lp_disk_slack(void);               /* frames until the first stream runs dry (0x7fffffff: none) */
void lp_take_saved(int t);                 /* a TK_DONE take is in its place on the card */

uint32_t lp_fit_bars(uint32_t frames, uint32_t bar);   /* the most bars, 1, 2, 4 .., in so many frames; 0: not one */
uint32_t lp_pow2_bars(uint32_t x, uint32_t bar, uint32_t grace, uint32_t max);   /* the bars a take stopped at x keeps */
#endif
