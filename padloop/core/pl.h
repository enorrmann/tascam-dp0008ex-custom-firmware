/* PADLOOP: a pad sampler / looper for the DP-008EX: the SP-404MKII's sample mode, pattern sequencer, looper,
 * skip-back sampling and effects (no DJ mode; SP404.md: its options one by one).  This header is the engine's
 * whole interface: the pads, the patterns, the shared settings, the commands the UI sends, what it reports.
 *
 * Where it runs (PORTING.md):
 *   pl_render  the kernel's render callback (audio task): the commands, the sequencer, the voices into the three
 *              buses, the input, the effects (core/mfxcf.c), the send to the DSP's effect
 *   pl_post    the kernel's post stage (after the DSP's return): the capture point (sampling, RESAMPLE, skip-back,
 *              the looper's input), the looper's playback, the metronome, the master level (clipped)
 *   pl_input   the kernel's input callback (audio task, real time): sampling from the input, the monitor's ring
 *   pl_strm_service  the disk task (ui/disk.c): the card reads of the streamed voices (core/strm.c)
 * Everything else (allocation, files, sample processing) is the UI task's.
 *
 * A sample (OPTIMIZATIONS.md 6) is a file of the project's folder, written when it came in (import, a take): 16-bit
 * at PL_SR, data at byte 44.  Short ones are in memory whole; a long one is streamed: each pad that plays it keeps
 * the first PL_HEAD frames of its region in memory (a press sounds at once), the rest comes from the card while it
 * plays, through a stream slot's ring (core/strm.c: whole clusters at cluster boundaries, the play order made by
 * the reader: loop, reverse, forward and back).
 */
#ifndef PL_H
#define PL_H

#include <stdint.h>
#include "plrate.h"
#include "mfx.h"                          /* the SP-404MKII's effects: tables, no hardware */

#define PL_BANKS   10                     /* A..J */
#define PL_PADS    8                      /* REC1..REC8 */
#define PL_NPAD    (PL_BANKS * PL_PADS)   /* 80 sample pads */
#define PL_NPAT    (PL_BANKS * PL_PADS)   /* 80 pattern pads */
#define PL_VOICES  24                     /* voices (the CPU guard sheds the oldest past its limit) */
#define PL_PADF    16u                    /* zero frames past every sample's end (the interpolation reads one on) */
#define PL_ROLLS   4                      /* pads rolling at once (as the SP-404) */
#define PL_MGRP    10                     /* MUTE GROUP A..J (1..10; 0 none) */
#define PL_STREAMS 8                      /* streamed voices at once (a slot each: a 64 KB ring) */
#define PL_HEAD    PL_MS(170)             /* frames of a streamed pad's head: covers the first card reads */
#define PL_PEAKS   128                    /* a sample's outline: columns */

enum { PL_BUS1, PL_BUS2, PL_DRY, PL_NBUS };
enum { PL_LOOP_OFF, PL_LOOP_ON, PL_LOOP_PP };   /* LOOP: off, forward, forward and back */

/* a sample (the UI makes it; pads share it): its file in the project's folder, in memory whole or streamed */
typedef struct pl_smp {
    int16_t *pcm;                         /* whole: pool, 16-aligned, interleaved L R when stereo, PL_PADF zero frames
                                           * past the end; 0 = streamed */
    void *fh;                             /* streamed: the open file the stream reads (ui/sfile.c, fast-seek map) */
    uint32_t frames;
    uint32_t data_off;                    /* the file's byte of frame 0 (a multiple of the frame's bytes) */
    uint8_t stereo;
    uint8_t users;                        /* (UI) pads that play it */
    uint8_t peaks[PL_PEAKS];              /* (UI) the outline, 0..255 */
    char file[16];                        /* (UI) its file in the project's folder */
} pl_smp_t;

/* a pad: its sample and how it plays (the UI writes it; the engine reads it at a trigger, and a voice its level,
 * pan and pitch once a block: PORTING.md rule 14) */
typedef struct {
    pl_smp_t *smp;                        /* 0 = empty pad */
    int16_t *head;                        /* a streamed sample's: the region's first head_n frames in play order
                                           * (reverse: end - 1 down), PL_PADF zero frames after, 16-aligned; 0 =
                                           * none (a press then waits for the card) */
    uint32_t head_n, head_a, head_b;      /* the region [head_a, head_b) it was made for */
    uint8_t head_rev;
    uint8_t vol;                          /* 0..127 (SP-404 VOLUME) */
    int8_t pan;                           /* -50..50 */
    int8_t pitch;                         /* semitones -12..12 */
    int8_t fine;                          /* cents -50..50 */
    uint8_t speed;                        /* 50..150 %: with the pitch, as a record (vinyl) */
    uint8_t gate;                         /* plays while the pad is held */
    uint8_t loop;                         /* PL_LOOP_* */
    uint8_t rev;                          /* reverse */
    uint8_t oneshot;                      /* plays to its end, a press while it plays does nothing */
    uint8_t sync;                         /* BPM SYNC: its speed follows the tempo (bpm10 -> the tempo) */
    uint8_t bus;                          /* PL_BUS1, PL_BUS2, PL_DRY */
    uint8_t mgrp;                         /* mute group 1..PL_MGRP, 0 none */
    uint8_t att, rel;                     /* fade in / out, 0..127 (127 = 3 s) */
    uint8_t hold;                         /* 1..100 %: how much of the region plays (the SP-404's HOLD) */
    uint16_t bpm10;                       /* its tempo x 10, 0 = not set */
    uint32_t start, end, lpt;             /* frames: the region [start, end), the loop point */
    char name12[12];                      /* (UI) the name of the builds before; name's start */
    /* (added with the SP-404MKII's options: a PROJECT.BIN from before has the fields above only, these read as 0) */
    uint8_t fixvel;                       /* FIXED VELOCITY: every hit (live, pattern, roll) at 127 */
    uint8_t bpm_c;                        /* BPM SET MANU-F: the tempo's hundredths (bpm10 + bpm_c / 10), 0..9 */
    uint8_t bpm_fine;                     /* (UI) BPM SET: 0 MANU (0.1), 1 MANU-F (0.01) */
    uint8_t vari;                         /* PL_VARI_*: VINYL MODE Yes, else No with its VARI MODE */
    uint8_t hum, grate, groove;           /* Groove: Humanize 0..3; Rate 1..15 (0 = 8); its template, 0 off, 1..8 */
    uint8_t rsv_;
    char name[24];                        /* (UI) up to 23 characters (none in an older file: name12) */
} pl_pad_t;
/* the speed and the pitch: together, as a record (0: what every older project has), or each its own (samples in
 * memory only: a streamed one plays as a record) */
#define PL_PAN_ML (-51)                   /* pan: MONO (Left), MONO (Right): that channel on both sides */
#define PL_PAN_MR 51
enum { PL_MOT_FX = 1, PL_MOT_MUTE = 2, PL_MOT_FXERASE = 4 };   /* motions played; the effects' erased */
enum { PL_VARI_VINYL, PL_VARI_OFF, PL_VARI_BACKING, PL_VARI_ENSEMBLE };

/* a pattern: events sorted by tick (PL_PPQN a quarter note); its length bars x beats quarter notes */
typedef struct {
    uint32_t tick;
    uint8_t pad;                          /* 0..PL_NPAD-1 (any bank) */
    uint8_t vel;                          /* 1..127 */
    int8_t note;                          /* semitones on the pad's pitch (chromatic, TR-REC pitch) */
    uint8_t pass;                         /* (engine) the pass it was recorded in: not played again in it */
    uint16_t len;                         /* ticks it is held (gate pads), 0 = a trigger */
    uint16_t rsv;                         /* a TR-REC step's: 128 + its ticks off the step (shuffle, START); a motion's:
                                           * the effect; else 0 */
} pl_ev_t;
/* events that are no notes (pad): EFX MOTION: note = bus x 16 + item (0: the effect, rsv, on / off, vel; 1..: CTRL n
 * at vel); PAD MUTE MOTION: pad `note` muted (vel 1) or not */
#define PL_EV_FX   0xf0
#define PL_EV_MUTE 0xf1
#define PL_PASS_GONE 254                  /* (pass) erased while it played: seq_purge takes it out */
#define PL_SEQ_END 127                    /* pl_seq_play: nothing next, the pattern stops at its end */
typedef struct {
    pl_ev_t *ev;                          /* pool; 0 = empty pattern */
    uint16_t n, cap;
    uint8_t bars;                         /* 1..64 */
    uint8_t beats;                        /* quarter notes a bar, 1..7 */
    uint16_t bpm10;                       /* its tempo x 10 */
    uint8_t ls, ll;                       /* LOOP START, LENGTH: the bars that play (ll 0: all of it) */
} pl_pat_t;
#define PL_PAT_TICKS(p) ((uint32_t)(p)->bars * (p)->beats * PL_PPQN)

/* the settings the UI writes and the engine reads (single words: no lock) */
typedef struct {
    volatile uint16_t bpm10;              /* the tempo x 10, 400..2000 */
    volatile uint8_t roll_div;            /* index of PL_ROLL_DIV */
    volatile uint8_t route_b;             /* 0: TYPE A (bus 1 -> bus 2 in series), 1: TYPE B (in parallel) */
    volatile uint8_t mute_bus;            /* MUTE BUS: the buses' inputs off (their effects ring on) */
    /* the effects: [MFX_IN] the input's, [MFX_B1..B4] the buses'.  Written, then fx_dirty = 1: the render takes them */
    volatile uint8_t fx_type[MFX_NI], fx_on[MFX_NI], fx_dirty[MFX_NI];
    volatile int16_t fx_v[MFX_NI][MFX_NPAR];
    void (*volatile fx_get)(int i, int type, int16_t *v);   /* an effect's values as the UI keeps them (a motion turns
                                           * it on; the audio task calls it) */
    volatile uint8_t fx_bypass;           /* 1: none of them (they start from rest after) */
    volatile uint8_t dry_b3;              /* DRY Routing: the DRY bus into BUS 3 (else after BUS 4) */
    volatile uint8_t sc_src, sc_tgt;      /* SIDE CHAIN: 1 DRY, 2..5 BUS 1..4; target 0 off */
    volatile uint32_t sc;                 /* THRESHOLD | RATIO << 8 | RELEASE << 16 | GAIN x 10 dB << 24 */
    volatile int32_t send;                /* the DSP effect's send (an extra), Q15 (0..32767) */
    volatile uint8_t fx_insert;           /* the DSP module is an insert (FXH_INSERT): all the mix to it, no dry */
    volatile int32_t master;              /* the output level, Q15 */
    volatile uint8_t ext_on;              /* EXT SOURCE: the input heard (on ext_bus) */
    volatile uint8_t ext_bus;             /* PL_BUS1, PL_BUS2, PL_DRY */
    volatile uint8_t ext_ch;              /* PL_IN_STEREO, PL_IN_A, PL_IN_B, PL_IN_AB */
    volatile int32_t ext_gain;            /* Q15 */
    volatile uint8_t metro;               /* PL_METRO_* */
    volatile uint8_t metro_vol;           /* 0..5 */
    volatile uint8_t max_voices;          /* 4..PL_VOICES */
    volatile uint8_t shed;                /* voices the CPU guard took away (UI writes) */
    volatile uint8_t sb_gate;             /* skip-back: 1 records only after a sound (AUTO TRIG), 0 always */
    volatile int32_t trig_lvl;            /* AUTO TRIG level, 16-bit scale */
    volatile uint32_t erase[(PL_NPAD + 31) / 32];        /* a pattern's hits of these pads erased as they come */
    volatile uint32_t mute_erase[(PL_NPAD + 31) / 32];   /* ... and their mute motions */
    volatile uint8_t motion;              /* PL_MOT_* */
    volatile uint8_t solo;                /* TR-REC HOLD: this pad (+ 1) alone in the pattern, 0 all */
    volatile uint8_t ptn_sx;              /* PTN Change Mode: 1 SX, the samples go on; 0 MKII, they stop */
    volatile uint8_t bank_vol[PL_BANKS];  /* BANK VOLUME 0..127 (a square law, as a pad's VOLUME); pl_pad_changed after */
    volatile uint32_t pad_mute[(PL_NPAD + 31) / 32];   /* Pad MUTE: bit p, its voices play on silent */
    volatile uint8_t rev_type;            /* PL_REV_404 / PL_REV_303: REVERSE pressed while a pad sounds */
    volatile int8_t in_pan;               /* the input's PAN -50..50 (heard and sampled; LEVEL: ext_gain) */
    volatile uint8_t bank_mute;           /* Bank Mute: a sample that starts ends the other banks' */
    volatile uint8_t ngate;               /* Noise Gate: 0 off, 1 -9, 2 -12, 3 -18 dB, 4 -Inf */
    volatile uint8_t out_sh;              /* LINE OUT: 0, 1 +6, 2 +12 dB */
    volatile uint16_t lp_rate;            /* the looper's PLAY-RATE x 10 %: 10..1990 (1000 = as recorded; 0 = 1000) */
} pl_ctl_t;
enum { PL_REV_404, PL_REV_303 };          /* from the region's end point again / turned where it is */
enum { PL_CH_LEGATO, PL_CH_MONO, PL_CH_POLY };   /* CHROMATIC: how notes of one pad meet */

enum { PL_IN_STEREO, PL_IN_A, PL_IN_B, PL_IN_AB };
/* metro: bits, the CLICK tab's Metronome:REC (sampling, resampling, the looper recording) and Metronome:PTN (a
 * pattern recording); a count-in clicks whatever they are */
enum { PL_METRO_OFF = 0, PL_METRO_REC = 1, PL_METRO_PTN = 2 };
#define PL_NROLL 9
extern const uint8_t PL_ROLL_DIV[PL_NROLL];   /* ticks: 1/4 1/8 1/16 1/32 1/64 3/8 3/16 3/32 3/64 (the SP's order and names:
                                           * 3/8 = eighth-note triplets) */
extern const char *const PL_ROLL_NAME[PL_NROLL];

/* ---- set-up and the kernel's callbacks ---- */
void      pl_init(void);
pl_ctl_t *pl_ctl(void);
pl_pad_t *pl_pad(int i);
void      pl_pad_changed(void);           /* a pad's level / pan / pitch / speed / sync / tempo changed: the voices follow */
void      pl_in_feed(int on);             /* the render reads the input (EXT SOURCE, the looper from the input) */
pl_pat_t *pl_pat(int i);
int  pl_render(int32_t *lr, int32_t *send, uint32_t n);   /* (k2.1) 0: silence, nothing written (audio.h) */
int  pl_post(int32_t *lr, uint32_t *out, uint32_t n, int sound);   /* (k2.1) sound 0: lr not written; returns 0: the output
                                                     * silence, lr not written (audio.h audio_post_fn) */
void pl_input(const int32_t *lr, uint32_t n);
void pl_emac_check(void);                 /* CHECK=1 builds: the EMAC loops against their C models at boot */
/* the effects' delay lines (core/mfxcf.c): the bytes effect k ([MFX_IN] .. [MFX_B4]) asks for now, 0 none; the UI
 * task gives them (16-aligned, 0 to take them back: it returns once the render does not use them) and an effect
 * without its memory plays dry */
uint32_t pl_fx_need(int k);
void     pl_fx_mem(int k, void *mem, uint32_t bytes);
uint32_t pl_fx_have(int k);

/* ---- commands (UI task -> the next block) ---- */
void pl_pad_on(int pad, int vel, int note);   /* note: semitones on the pad's pitch (chromatic) */
void pl_pad_off(int pad);                 /* a gate pad let go */
void pl_pad_hold(int pad);                /* HOLD: a held gate pad keeps playing (its release ignored) */
void pl_pad_retrig(int pad, int vel);     /* HOLD + a pad: from its start again (a LOOP pad does not stop) */
void pl_pad_reverse(int pad);             /* its REVERSE changed while it sounds: ctl rev_type says how it turns */
void pl_note_on(int pad, int vel, int note, int mode);   /* CHROMATIC: PL_CH_* (LEGATO: a voice of the pad that sounds
                                           * glides to the note) */
void pl_note_off(int pad, int note);      /* CHROMATIC: that note's gate let go */
void pl_stop_all(void);                   /* every voice (a short fade), the rolls, the pattern */
void pl_pad_stop(int pad);                /* that pad's voices (a short fade) */
void pl_roll(int pad, int on);            /* ROLL held + pad */
void pl_roll_none(void);                  /* every roll ends (ROLL on, pressed again) */
uint32_t pl_pad_left(int pad, int *loop); /* the frames left (at its rate) of pad's newest sounding voice; 0 none;
                                           * *loop = 1: it loops (no end) */
int32_t pl_pad_pos(int pad);              /* the sample's frame pad's newest voice plays; -1 none (or not known: a
                                           * streamed loop) */
void pl_pause(int on);                    /* every voice holds still (SHIFT + HOLD) */
void pl_kill(int pad);                    /* a pad's voices off now (before its sample is freed); waits a block */
uint32_t pl_playing(int bank);            /* bit k: pad k of the bank sounds */
int  pl_voices(void);                     /* voices sounding */

/* ---- the sequencer (render side; the UI edits patterns under pl_seq_lock) ---- */
void pl_seq_play(int pat);                /* from its start (a pattern playing: queued for its end) */
void pl_seq_play_now(int pat);            /* switch at once */
void pl_seq_stop(void);
void pl_seq_play_from(int pat, int bar);  /* switch at once, from bar (0 = its start) */
void pl_seq_seek(int bars);               /* the playing pattern a bar or more on / back (its beat kept) */
int  pl_seq_playing(void);                /* pattern playing, -1 none */
int  pl_seq_queued(void);                 /* the next one, -1 none */
void pl_seq_rec(int on, int count_in);    /* real-time recording (overdub) into the playing pattern; count_in bars;
                                           * -1: WAIT (the pattern held at its top until a live hit or a sound) */
int  pl_seq_recording(void);              /* 1 recording, 2 counting in, 3 waiting (WAIT), 4 waiting for the top, 5
                                           * rehearsal */
enum { PL_REC_OFF, PL_REC_ON, PL_REC_REHEARSE, PL_REC_NOW };   /* pl_seq_rec's on: (ON) from the pattern's top; (NOW)
                                           * from where it is */
uint32_t pl_seq_tick(void);               /* position in the playing pattern (ticks) */
void pl_seq_lock(void);                   /* the UI changes a pattern's events: the render leaves them alone */
void pl_seq_unlock(void);                 /* ... and finds its place again */
int  pl_cmds(void);                       /* commands not taken yet */
uint32_t pl_clock_tick(void);             /* the free-running beat clock (rolls, the metronome, sync) */
/* real-time recording: what the render heard (pad on / off), for the UI to write into the pattern */
typedef struct { uint32_t tick; uint8_t pat, pad, vel, pass; int8_t note; uint8_t off; } pl_rec_ev_t;
int  pl_rec_get(pl_rec_ev_t *e);          /* 1 = one */
/* quantize for the recording (applied by the UI when it writes the event) */

/* ---- capture: sampling, RESAMPLE, skip-back, looper (buffers from the UI's pool) ---- */
enum { PL_SRC_INPUT, PL_SRC_MIX };
/* a take into a ring of int16 frames (stereo: interleaved; ring frames a power of 2) that the disk task writes to
 * the card as it fills (ui/disk.c); it stops itself after max frames.  ch: PL_IN_* for the input (STEREO keeps
 * both), for the mix stereo = 1 keeps both, else (L + R) / 2 */
/* how a take starts: now; at a sound (AUTO TRIG); at a sound or a live hit (COUNT-IN WAIT); after bars of
 * count-in at beats a bar (COUNT-IN 1MEAS / 2MEAS: the metronome clicks it) */
enum { PL_RS_NOW, PL_RS_SOUND, PL_RS_WAIT, PL_RS_COUNT, PL_RS_PAD };   /* (PAD: a live hit only) */
void pl_rec_start(int16_t *ring, uint32_t ring_frames, uint32_t max, int src, int stereo, int ch, int how, int bars,
                  int beats);
uint32_t pl_rec_stop(void);               /* frames recorded */
int  pl_rec_on(void);                     /* 1 waiting (a sound / a hit), 2 recording, 3 counting in, 0 off (stopped
                                           * itself: max) */
void pl_rec_go(int bars, int beats);      /* a waiting take starts: now, or after bars of count-in */
uint32_t pl_rec_frames(void);             /* frames written into the ring since the start */
void pl_rec_done(uint32_t frames);        /* (writer) frames [0, frames) are on the card: their room again */
uint32_t pl_rec_lost(void);               /* frames dropped (the ring full: the card behind) */
void pl_in_peak(int32_t *a, int32_t *b);  /* the input's peaks (16-bit) since the last call */

/* skip-back: a ring of the mix (stereo), always written while set and gated by AUTO TRIG */
void pl_sb_set(int16_t *ring, uint32_t frames, uint32_t held);   /* 0 = off; frames a multiple of PL_BLK; held: what
                                           * the ring has already, from its first frame (as well a multiple) */
uint32_t pl_sb_avail(void);               /* frames held */
/* the last frames held, for a file: the ring held still (pl_sb_release after), the oldest at ring frame a, n in
 * all (they wrap at the ring's end, len frames) */
const int16_t *pl_sb_hold(uint32_t want, uint32_t *a, uint32_t *n, uint32_t *len);
void pl_sb_release(void);

/* the looper */
enum { LP_OFF, LP_ARMED, LP_REC, LP_PLAY, LP_DUB, LP_STOP };
void pl_loop_set(int16_t *buf, int16_t *undo, uint32_t cap);   /* 0 = none; cap frames (stereo) */
void pl_loop_rec(uint32_t len, int dub_after, int gate);   /* len frames (0 = free: until pl_loop_next) */
void pl_loop_next(void);                  /* REC again: end the first pass (free) / dub on / off */
void pl_loop_dub(int on);
void pl_loop_play(int on);                /* stopped <-> playing */
void pl_loop_clear(void);
int  pl_loop_undo(void);                  /* undo / redo the last pass (not while recording): 1 done */
typedef struct { uint8_t st, src, can_undo, undone; uint32_t pos, len; } pl_loop_info_t;
void pl_loop_info(pl_loop_info_t *i);
void pl_loop_param(int32_t play_q15, int32_t rec_q15, int32_t fb_q15, int src);   /* src: PL_SRC_INPUT / MIX */

/* ---- what the engine measured (the UI's screen and the CPU log) ---- */
typedef struct {
    uint32_t cyc[6];                      /* us summed: commands + sequencer, voices, bus effects, input, post, all */
    uint32_t blocks, voice_blocks;
    int32_t pk_bus[PL_NBUS], pk_mix, pk_out, pk_in;   /* peaks, 16-bit scale, since the last read: the buses after
                                                       * their effects (TYPE A: bus 2 holds bus 1; (k2.2) 0 while
                                                       * no bus effect is on and none muted: the voices mix straight
                                                       * into the output), the mix as the post gets it (the DSP's
                                                       * return in it); 0 but pk_in without DM_RTSTATS (LOG=1) */
    uint32_t in_cuts, in_moves;
    int32_t in_worst, in_lag;
    uint32_t stage_lines;                 /* SDRAM lines brought into SRAM by the voices (by the CPU) */
    uint32_t shed_kills;                  /* voices taken by the CPU guard or the voice limit */
    uint32_t pf_plans, pf_hits;           /* windows the DMA brought in / spans that read one */
    uint32_t ss_reqs, ss_busy;            /* streamed voices started / that found no free slot (head only) */
    uint32_t ss_wait, ss_under;           /* blocks a streamed voice waited for its first frames / ran out mid-play */
} pl_stats_t;
void pl_stats(pl_stats_t *s);             /* and clears the peaks */

/* ---- streams (core/strm.c) ---- */
/* the card read: n bytes at file offset off (both multiples of 512) into dst (4-aligned), the int16 values in the
 * CPU's byte order; n or < 0.  us: a microsecond clock (0: no times) */
typedef int (*pl_read_fn)(void *fh, uint32_t off, void *dst, uint32_t n);
#define PL_SS_RB      32768u              /* a stream read: one cluster, at a cluster boundary of the file */
#define PL_SS_RING    65536u              /* a slot's ring: two reads */
#define PL_SS_GUARD   512u                /* frames repeated after the ring's end (a block's span at 8x: 258) */
#define PL_SS_SLOT    (PL_SS_RING + PL_SS_GUARD * 4u + 16u)
#define PL_STRM_MEM   (PL_STREAMS * PL_SS_SLOT + PL_SS_RB + 16u)
void pl_strm_setup(void *mem, pl_read_fn rd, uint32_t (*us)(void));   /* mem: PL_STRM_MEM bytes, 16-aligned; 0 =
                                           * none (no streamed sample) */
int  pl_strm_ready(void);                 /* rings set */
int  pl_strm_active(void);                /* (k2.1) streams running at the last service: 0 = the disk task may sleep */
int  pl_strm_service(void);               /* (disk task) one card read at most; 1 = it read (call again) */
int  pl_strm_uses(const pl_smp_t *s);     /* (UI) slots still on s (its pads' voices off first: pl_kill; then wait
                                           * for 0 before its file closes) */
void pl_strm_hold(int on);                /* 1: no card reads until 0 (USB, the files closed); wait for pl_strm_busy 0 */
int  pl_strm_busy(void);                  /* the reader is in a read */
void pl_strm_kick(void (*fn)(void));      /* called (audio task) when a voice asks for a stream: wakes the reader */
int  pl_head_users(const int16_t *head);  /* (UI) voices still reading this head (free it at 0) */
typedef struct {
    uint32_t reads, kbytes, direct, bounced, errors;   /* card reads; straight into a ring / through the buffer */
    uint32_t rd_us, max_us;               /* time in card reads, the longest */
    uint8_t active, peak;                 /* slots in use now, most at once */
} pl_strm_stats_t;
void pl_strm_stats(pl_strm_stats_t *s);   /* totals since the start */

/* ---- the voices' prefetch (ui/prefetch.c on the unit): DMA copies the next voice's window into SRAM while the CPU
 * mixes the one before (OPTIMIZATIONS.md 3b); start returns where the frames at src are in dst ---- */
typedef const void *(*pl_pf_start_fn)(void *dst, const void *src, uint32_t bytes);
typedef void (*pl_pf_wait_fn)(void);     /* (a DMA fault stops the app there: no fallback) */
void pl_prefetch(pl_pf_start_fn start, pl_pf_wait_fn wait, int16_t *b0, int16_t *b1, uint32_t bytes);   /* 0: off */

#endif
