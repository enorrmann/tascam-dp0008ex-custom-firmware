/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments (SLOOP / Felucca, core/seq.c, core/drums.c)
 * Copyright (C) 2026 the DP-008EX port: this module, taken out of SLOOP
 *
 * drumseq: SLOOP's drum-track sequencer as a module, without its sounds.  16 lanes (one per drum sound), up to 64
 * steps, each lane of a step with a level (normal, ghost, soft, hard) and a ratchet (x1..x4 hits in its step); per
 * step a nudge (1/64 of a step early or late) and a fill condition; parameter locks; LEN, DIV (1/4 .. 2 bars, the
 * triplets) and SWING; live recording (overdub, quantised or not), note repeat (rolls, recorded as ratchets),
 * erase while held, mutes per lane, fills, one step of undo, a metronome, a count-in and the free take (an empty
 * pattern played freely, the loop's length sets the tempo).  What it plays goes out through dseq_io_t.hit: the
 * host plays the sound.  Behaviour sample-for-sample that of SLOOP 2.8.3's drum track (host/: the check).
 *
 * Time: the transport clock (dseq_clock_t) counts units, one unit = one sample at 1 BPM: a beat is fs * 60 units at
 * any tempo, every division is a whole number of units, a tempo change moves everything together.  The host
 * renders in blocks of n samples (SLOOP: 32) and calls, once a block, before rendering it:
 *
 *     dseq_block_begin(d, n);       transport requests, the count-in, the free take's clock, the fill bar
 *     ... dseq_hit / dseq_roll_on / dseq_roll_off / dseq_erase_on / dseq_erase_off (the keys and MIDI of the block)
 *     dseq_block_end(d);            the steps, the ratchets, the metronome, the rolls; the clock moves on n x BPM
 *
 * or dseq_tick(d, n) when nothing is played by hand.  Events fire at the start of the block (SLOOP: one step a block
 * at most, the nudges in 1/64 of a step): the timing resolution is the block.
 *
 * Memory: the pattern (dseq_pat_t, 820 bytes: read at a step, not a sample) and the optional undo and free-take
 * buffers are the host's, wherever it wants them (SDRAM: PORTING.md rule 19); dseq_t (336 bytes) is the playhead.
 * Not reentrant: one context calls it (the audio task), the UI's edits under the host's own lock (SLOOP:
 * fm1_irq_off).  Integer only, no malloc, no libc but memset / memcpy.
 */
#ifndef DSEQ_H
#define DSEQ_H
#include <stdint.h>

#ifndef DSEQ_NSTEP
#define DSEQ_NSTEP 64u           /* steps of a pattern (SLOOP: 64; a multiple of 4, at most 252) */
#endif
#ifndef DSEQ_NLOCK
#define DSEQ_NLOCK 24u           /* parameter locks of a pattern (several may share a step) */
#endif
#ifndef DSEQ_TAKE_MAX
#define DSEQ_TAKE_MAX 192u       /* hits a free take keeps */
#endif
#define DSEQ_LANES 16u           /* the step format packs 16 lanes */
#define DSEQ_NROLL 4u            /* rolls at once */
#define DSEQ_NONE 0xFFFFFFFFu
_Static_assert(DSEQ_NSTEP % 4u == 0u && DSEQ_NSTEP >= 4u && DSEQ_NSTEP <= 252u, "DSEQ_NSTEP: 4..252, a multiple of 4");
_Static_assert(DSEQ_NLOCK <= 255u, "DSEQ_NLOCK: at most 255");

enum { DSEQ_LV_NORM, DSEQ_LV_GHOST, DSEQ_LV_SOFT, DSEQ_LV_HARD };   /* a hit's level (vel 100, 42, 72, 127) */
enum { DSEQ_FC_NORM, DSEQ_FC_FILL, DSEQ_FC_NOFILL };              /* a step plays always / in a fill / not in one */
enum {                                                             /* DIV: a step is */
    DSEQ_DIV_4, DSEQ_DIV_8, DSEQ_DIV_16, DSEQ_DIV_32,              /* 1/4 .. 1/32 */
    DSEQ_DIV_8T, DSEQ_DIV_16T,                                     /* 1/8T, 1/16T */
    DSEQ_DIV_HALF, DSEQ_DIV_BAR, DSEQ_DIV_2BAR,                    /* 2, 4, 8 beats */
    DSEQ_NDIV
};
enum { DSEQ_CLICK_OFF, DSEQ_CLICK_REC, DSEQ_CLICK_ON };           /* the metronome: off, while recording, while playing */
enum { DSEQ_ROLL_8, DSEQ_ROLL_16, DSEQ_ROLL_32, DSEQ_ROLL_32T, DSEQ_ROLL_64 };   /* note repeat's rate */
enum {                                                             /* what a hit is (dseq_io_t.hit) */
    DSEQ_K_STEP,                 /* a step of the pattern */
    DSEQ_K_RATCHET,              /* a further hit of a ratcheted step */
    DSEQ_K_ROLL,                 /* a roll (note repeat) */
    DSEQ_K_LIVE                  /* dseq_hit: a key or MIDI note, played through (the host sends its own MIDI) */
};
#define DSEQ_MICRO_MIN (-32)     /* a step's nudge in 1/64 of its length: half a step early .. */
#define DSEQ_MICRO_MAX 31        /* .. just under half a step late */
#define DSEQ_LOCK_FREE 0xFFu

typedef struct {                 /* a step (10 bytes, SLOOP's dstep_t): */
    uint8_t on[2];               /* bit per lane */
    uint8_t lvl[4];              /* 2 bits per lane (lane k: byte k / 4, bits 2 (k % 4)): DSEQ_LV_* */
    uint8_t rat[4];              /* 2 bits per lane: hits - 1 */
} dseq_step_t;

typedef struct {                 /* a lock: on step `step` the host's parameter `param` is `val` (SLOOP's plock_t) */
    uint8_t step;                /* DSEQ_LOCK_FREE: a free slot */
    uint8_t param;               /* the host's parameter id (dseq_io_t.lockable says which) */
    int16_t val;
} dseq_lock_t;

typedef struct {                 /* a pattern: what a project keeps */
    dseq_step_t step[DSEQ_NSTEP];
    int8_t micro[DSEQ_NSTEP];    /* each step's nudge, DSEQ_MICRO_MIN..MAX */
    dseq_lock_t lock[DSEQ_NLOCK];/* unsorted */
    uint8_t fill[DSEQ_NSTEP / 4];/* each step's condition, 2 bits: DSEQ_FC_* */
    uint8_t len;                 /* LEN, 1..DSEQ_NSTEP */
    uint8_t div;                 /* DIV, DSEQ_DIV_* */
    uint8_t swing;               /* the pattern's SWING, 0 (50 %) .. 100 (75 %), added to the clock's */
} dseq_pat_t;

typedef struct {                 /* the transport clock; several sequencers may share one (one of them, or the host, */
    uint32_t beat;               /* moves it: dseq_init's own_clock): beats since PLAY */
    uint32_t pos;                /* units into that beat */
    uint32_t beat_u;             /* units a beat: fs x 60 */
    uint32_t fs;
    int16_t bpm;                 /* tempo (SLOOP: 40..240) */
    uint8_t swing;               /* the global SWING 0..100 (MPC: 50 %..75 %), added to each pattern's */
} dseq_clock_t;

typedef struct {                 /* the host's side; ctx goes back to each; every member but hit may be 0 */
    void *ctx;
    /* a hit to play: lane 0..15, vel 1..127 (its level's: dseq_lvl_vel(lvl, 100)), lvl DSEQ_LV_*, kind DSEQ_K_* */
    void (*hit)(void *ctx, uint32_t lane, uint32_t vel, uint32_t lvl, uint32_t kind);
    /* lane < 0: what the sequencer sent so far ends (a new step, STOP: SLOOP's MIDI out note-offs);
     * lane 0..15: a roll on that lane ended */
    void (*off)(void *ctx, int32_t lane);
    void (*click)(void *ctx, uint32_t accent);           /* the metronome / count-in: accent on a bar's first beat */
    /* parameter locks: the host's parameter id now, set it, may it be locked, its range (0: none) */
    int32_t (*param_get)(void *ctx, uint32_t id);
    void (*param_set)(void *ctx, uint32_t id, int32_t v);
    int (*lockable)(void *ctx, uint32_t id);
    int32_t (*clamp)(void *ctx, uint32_t id, int32_t v);
    /* undo: the host's own (sess: a session id, the same id twice marks once); 0: dseq_undo_t if given */
    void (*undo_mark)(void *ctx, uint32_t sess);
    /* armed recording: is the whole project empty (a free take then); 0: this pattern's emptiness */
    int (*project_empty)(void *ctx);
} dseq_io_t;

typedef struct {                 /* one step back (the host's, optional: dseq_init) */
    uint8_t valid, undone;
    uint8_t len;
    uint32_t sess;
    dseq_step_t step[DSEQ_NSTEP];
    int8_t micro[DSEQ_NSTEP];
} dseq_undo_t;

typedef struct {                 /* the free take's hits (the host's, optional: dseq_init) */
    struct { uint16_t t; uint8_t lane, lvl; } ev[DSEQ_TAKE_MAX];   /* t: blocks since its first hit */
    uint32_t n;
} dseq_take_t;

typedef struct {
    dseq_pat_t *pat;
    dseq_clock_t *clk;
    dseq_undo_t *undo;
    dseq_take_t *take;
    dseq_io_t io;
    uint8_t own_clock;           /* dseq_block_end moves the clock, dseq_play resets it */
    /* settings (the host sets them, any time) */
    uint8_t click_mode;          /* DSEQ_CLICK_* */
    uint8_t roll_rate;           /* DSEQ_ROLL_* */
    uint8_t quant_off;           /* live recording keeps the timing as the step's nudge (a step empty before) */
    uint8_t rec_tempo;           /* armed on an empty project: 0 a free take, 1 record at the tempo set */
    uint8_t rec_count;           /* armed: 0 the first hit starts, 1 PLAY counts in one bar first */
    uint8_t ext_clock;           /* an external clock drives (dseq_block_begin_ext; no count-in) */
    uint16_t mute;               /* lanes the sequencer skips (bit per lane; the keys still play them) */
    uint8_t fill_held;           /* a fill while set */
    uint8_t fill_arm;            /* the next bar is a fill (cleared when it starts) */
    uint32_t rec_lat;            /* samples from a key to the ear (SLOOP: 512): recording takes them back */
    /* state, read only for the host */
    uint8_t playing;
    uint8_t rec;                 /* recording (overdub) */
    uint8_t rec_wait;            /* armed: waits for a hit (dseq_arm) */
    uint8_t ci_on, ci_beat;      /* the count-in runs, its beats so far - 1 */
    uint8_t take_on;             /* a free take runs */
    uint8_t take_bars;           /* a take closed: its bars (1, 2, 4), 0xFF dropped; the host clears it */
    uint8_t rec_go;              /* recording just started (the host clears it) */
    uint8_t er_flash;            /* something was erased (the host clears it) */
    uint8_t active;              /* something was recorded */
    uint8_t last_lane;           /* the last lane played by hand */
    uint8_t fill_now;            /* this block is a fill */
    uint16_t seq_idx;            /* the step playing */
    uint32_t pass;               /* loops played since PLAY */
    uint32_t ticks;              /* blocks since PLAY */
    /* internals */
    uint32_t seq_abs;            /* the step of the transport grid last played, DSEQ_NONE */
    uint8_t seq_den, seq_skip, roll_rec, fill_bar_on;
    int8_t rec_m;
    uint8_t req, take_req;
    uint32_t rat_lanes;          /* ratchet hits played in this step, 2 bits a lane */
    uint32_t rskip_abs;          /* live recording put hits into the step about to play: */
    uint16_t rskip_lanes;        /* not triggered again there */
    uint16_t er_lanes;           /* lanes being erased */
    uint32_t undo_sess, er_sess;
    uint32_t fill_last_bar, click_last;
    uint32_t ci_u, take_t;
    uint32_t adv, blk;
    struct { uint8_t on, lane, lvl; uint32_t key, last, rec_abs; } roll[DSEQ_NROLL];
    uint8_t lk_n;                /* the locks in force: the parameter, its base, what the lock set */
    uint8_t lk_param[DSEQ_NLOCK];
    int16_t lk_base[DSEQ_NLOCK];
    int16_t lk_set[DSEQ_NLOCK];
} dseq_t;

/* ---- set up */
void dseq_clock_init(dseq_clock_t *c, uint32_t fs);           /* 90 BPM, no swing, at 0 */
void dseq_pat_init(dseq_pat_t *p);                              /* empty, LEN 16, DIV 1/16, no swing */
/* io may be 0 (silent); undo, take may be 0 (none) */
void dseq_init(dseq_t *d, dseq_pat_t *pat, dseq_clock_t *clk, int own_clock, const dseq_io_t *io, dseq_undo_t *undo,
               dseq_take_t *take);

/* ---- once a block (n samples) */
void dseq_block_begin(dseq_t *d, uint32_t n);
void dseq_block_begin_ext(dseq_t *d, uint32_t n, uint32_t units);   /* ext_clock: units the clock moves (MIDI clock) */
void dseq_block_end(dseq_t *d);
void dseq_tick(dseq_t *d, uint32_t n);                          /* begin + end */

/* ---- transport (requests: done at the next dseq_block_begin) */
void dseq_play(dseq_t *d);                                      /* PLAY (armed with COUNT: the count-in; a take: closes it) */
void dseq_play_ext(dseq_t *d);                                  /* a MIDI START */
void dseq_stop(dseq_t *d);                                      /* STOP (ends recording, arming, a take) */
void dseq_record(dseq_t *d, int on);                            /* overdub on / off now */
void dseq_arm(dseq_t *d, int on);                               /* armed: the first hit starts (or a free take) */
void dseq_take_close(dseq_t *d);                                /* the free take's REC: the loop closes (next block) */
void dseq_take_drop(dseq_t *d);                                 /* its PLAY: dropped (next block) */

/* ---- played by hand (between dseq_block_begin and dseq_block_end) */
void dseq_hit(dseq_t *d, uint32_t lane, uint32_t lvl);         /* plays it, records it when recording */
void dseq_roll_on(dseq_t *d, uint32_t key, uint32_t lane, uint32_t lvl);   /* note repeat until dseq_roll_off(key) */
void dseq_roll_off(dseq_t *d, uint32_t key);
void dseq_rolls_off(dseq_t *d);
void dseq_erase_on(dseq_t *d, uint32_t lane);                  /* the lane goes from the step playing and every step */
void dseq_erase_off(dseq_t *d, uint32_t lane);                 /* entered while held (stopped: from all steps) */

/* ---- the pattern */
int dseq_step_has(const dseq_t *d, uint32_t step, uint32_t lane);
uint32_t dseq_step_mask(const dseq_t *d, uint32_t step);       /* bit per lane */
uint32_t dseq_step_lvl(const dseq_t *d, uint32_t step, uint32_t lane);
uint32_t dseq_step_rat(const dseq_t *d, uint32_t step, uint32_t lane);
void dseq_step_set(dseq_t *d, uint32_t step, uint32_t lane, uint32_t lvl, uint32_t rat);
void dseq_step_clr(dseq_t *d, uint32_t step, uint32_t lane);
void dseq_step_toggle(dseq_t *d, uint32_t step, uint32_t lane);   /* (on: normal level, no ratchet) */
int32_t dseq_micro(const dseq_t *d, uint32_t step);
void dseq_micro_set(dseq_t *d, uint32_t step, int32_t m);
uint32_t dseq_fill(const dseq_t *d, uint32_t step);
void dseq_fill_set(dseq_t *d, uint32_t step, uint32_t c);
void dseq_set_len(dseq_t *d, uint32_t len);
void dseq_set_div(dseq_t *d, uint32_t div);
void dseq_set_swing(dseq_t *d, uint32_t swing);
int dseq_lock_set(dseq_t *d, uint32_t step, uint32_t param, int32_t v);   /* 0: no slot left, or not lockable */
void dseq_lock_del(dseq_t *d, uint32_t step, uint32_t param);  /* param DSEQ_NONE: every lock of the step */
int dseq_lock_find(const dseq_t *d, uint32_t step, uint32_t param);   /* its slot, -1 none */
int dseq_step_locked(const dseq_t *d, uint32_t step);           /* a lock or a nudge on it */
int dseq_empty(const dseq_t *d);
void dseq_clear(dseq_t *d);                                     /* empty (undo: one step back); LEN, DIV stay */
void dseq_locks_restore(dseq_t *d);                             /* the locks in force let go (a pattern loaded) */

/* ---- undo */
uint32_t dseq_undo_session(dseq_t *d);                          /* a new session id (an edit of the host's) */
void dseq_undo_mark(dseq_t *d, uint32_t sess);                  /* before an edit (the host's) */
int dseq_undo(dseq_t *d);                                       /* back / forward again; 0: nothing to undo */

/* ---- a pattern in bytes (portable: byte order fixed): DSEQ_PACK_SIZE */
#define DSEQ_PACK_SIZE (12u + DSEQ_NSTEP * 11u + DSEQ_NLOCK * 4u)
void dseq_pack(const dseq_pat_t *p, uint8_t *buf);
int dseq_unpack(dseq_pat_t *p, const uint8_t *buf, uint32_t n);   /* 0, -1: not a pattern (p left as it was) */

/* ---- helpers */
uint32_t dseq_lvl_vel(uint32_t lvl, uint32_t vel);              /* a level's velocity (normal: vel) */
uint32_t dseq_vel_lvl(uint32_t vel);                            /* a MIDI velocity's level */
uint32_t dseq_gm_note(uint32_t lane);                           /* SLOOP's lanes as General MIDI drum notes */
uint32_t dseq_gm_lane(uint32_t note);                           /* a GM note's lane (the nearest sound) */
#endif
