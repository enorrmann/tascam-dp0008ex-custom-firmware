/*
 * tracker: a small step tracker (picotracker-style editing), reusable.
 *
 * Plain C99, no libraries at all (not even libc): the host gives it a text
 * screen of any size, input events and a callback for the notes it plays.
 *
 *   song    ONE sequence of `length` steps (1..TRK_MAX_STEPS) that holds
 *           every event.  An event sits on a step and belongs to a track
 *           (not shown; it is what the view filter selects).  Tracks are
 *           mono: at most one event per track on a step, and a new note of
 *           a track ends the previous one (the host does the cut).  Any
 *           track can play any instrument.  Columns:
 *             NOTE  C-0..B-9 (C-4 = the instrument's own pitch)
 *             INST  instrument number, hex (range set by the host)
 *             VEL   01..7F (hex)
 *             GATE  01..FF ticks (TRK_TPS ticks per step): how long the
 *                   note sounds.  There is no note-off: it always comes
 *                   from the gate.
 *           Song settings: tempo (BPM) and steps per beat.
 *   player  sample-accurate: trk_play_process() is called from the audio
 *           render with the block size and emits the events with a frame
 *           offset inside that block; each one carries its length in frames.
 *   editor  a filter in the header chooses what is listed: ALL = every
 *           event (one line per event, a step without events shows one
 *           empty line), T1..Tn = only that track's events (one line per
 *           step).  The cursor moves over the header (filter, length,
 *           tempo, and a bank number if the host sets banks) and the event columns; INC / DEC change the value under
 *           it, trk_edit_put() writes an instrument (e.g. from a pad) on the
 *           cursor step.  Rendering goes through a text
 *           callback, so the same code draws on a 21x7 LCD or a terminal.
 *
 * Threading: the player only reads the song; edits from the UI are single
 * byte stores, so no lock is needed.  Start / stop are requests that the
 * player picks up at its next block.
 */
#ifndef TRACKER_H
#define TRACKER_H

#include <stdint.h>

#ifndef TRK_TRACKS
#define TRK_TRACKS     8
#endif
#ifndef TRK_MAX_STEPS
#define TRK_MAX_STEPS  64
#endif
#ifndef TRK_TPS
#define TRK_TPS        6           /* gate ticks per step */
#endif
#define TRK_MAX_COLS   64          /* widest screen line the view composes */

#define TRK_NOTE_EMPTY 0xFF        /* no event */
#define TRK_NOTE_MAX   119         /* B-9 */
#define TRK_NOTE_BASE  48          /* C-4: the instrument's own pitch */

struct trk_ev {
    uint8_t note, inst, vel, gate; /* note TRK_NOTE_EMPTY = no event */
};

struct trk_song {
    struct trk_ev ev[TRK_MAX_STEPS][TRK_TRACKS];   /* [step][track] */
    uint8_t  length;               /* steps, 1..TRK_MAX_STEPS */
    uint16_t bpm;                  /* 20..300 */
    uint8_t  spb;                  /* steps per beat 1..8 (4 = 16ths) */
    uint16_t mute;                 /* bit t = track t muted */
};

void trk_song_init(struct trk_song *s);          /* empty, 16 steps, 120 BPM */
void trk_note_name(uint8_t note, char out[4]);   /* "C#4", "---" */

/* ---------------------------------------------------------------- */
/* player */
struct trk_event {
    uint8_t  track, inst, note, vel;
    uint32_t gate;                 /* frames until the note ends (>= 1) */
};

typedef void (*trk_emit_fn)(void *ctx, uint32_t offset, const struct trk_event *ev);

struct trk_player {
    const struct trk_song *song;
    uint32_t rate;
    volatile uint8_t  playing;
    volatile uint8_t  req;         /* 1 start, 2 stop */
    volatile uint32_t pos;         /* steps played since start */
    volatile uint32_t gen;         /* odd while trk_play_process() updates (seqlock) */
    /* runtime */
    uint32_t next;                 /* step counter of the next step to play */
    uint32_t t_next;               /* Q8 frames from the block start */
    uint32_t step_len;             /* Q8 frames per step */
    uint16_t last_bpm;
    uint8_t  last_spb;
};

void trk_play_init(struct trk_player *p, const struct trk_song *s, uint32_t rate);
void trk_play_start(struct trk_player *p);       /* any task; from step 0 */
void trk_play_stop(struct trk_player *p);        /* any task; notes end by their gate */
/* audio context: emits the events of the next `frames` frames, in time order */
void trk_play_process(struct trk_player *p, uint32_t frames, trk_emit_fn emit, void *ctx);
/* step under the play head, -1 when stopped */
int  trk_play_step(const struct trk_player *p);
/* any task: the step nearest to what is heard now, for realtime recording
 * (quantize).  behind = frames the output is behind the last render (audio
 * still queued).  *ahead = 1 if that step has not been played yet in this
 * pass (the hit came early), so a host can write it after it passes.
 * -1 when stopped. */
int  trk_play_nearest(const struct trk_player *p, uint32_t behind, int *ahead);

/* ---------------------------------------------------------------- */
/* editor */
enum {
    TRK_IN_UP, TRK_IN_DOWN, TRK_IN_LEFT, TRK_IN_RIGHT,
    TRK_IN_INC, TRK_IN_DEC,        /* fine: 1 / semitone */
    TRK_IN_INC_BIG, TRK_IN_DEC_BIG,/* coarse: octave / 0x10 / one step */
    TRK_IN_TOGGLE,                 /* empty line: insert the last event; else delete it */
    TRK_IN_PAGE_UP, TRK_IN_PAGE_DOWN
};

/* trk_edit_input() / trk_edit_put() result bits */
#define TRK_R_REDRAW   1
#define TRK_R_PREVIEW  2           /* host: play ed->pv (track ed->pv_track) */

enum { TRK_COL_NOTE, TRK_COL_INST, TRK_COL_VEL, TRK_COL_GATE, TRK_NCOLS };
enum { TRK_HDR_VIEW, TRK_HDR_LEN, TRK_HDR_BPM, TRK_HDR_BANK, TRK_NHDR };

#define TRK_ALL (-1)               /* filter: every track */

struct trk_editor {
    struct trk_song *song;
    const struct trk_player *player;   /* may be 0: no play head shown */
    int filter;                    /* TRK_ALL or a track 0..TRK_TRACKS-1 */
    int hdr;                       /* 1 = cursor on the header line */
    int step;                      /* cursor line: step ... */
    int trk;                       /* ... and the event's track, -1 = empty line */
    int col;                       /* TRK_COL_* (or TRK_HDR_* on the header) */
    int top;                       /* first line on screen (line index) */
    struct trk_ev last;            /* what an insert writes */
    uint8_t inst_min, inst_max;    /* instrument range (default 0..255) */
    int banks, bank;               /* banks > 0: header field B1..Bn (bank 0..banks-1),
                                    * for the host (e.g. which instruments pads play) */
    int pv_track;                  /* preview request (TRK_R_PREVIEW) */
    struct trk_ev pv;
    int vis_rows;                  /* event lines of the last draw (paging) */
};

void trk_edit_init(struct trk_editor *ed, struct trk_song *s, const struct trk_player *p);
void trk_edit_set_filter(struct trk_editor *ed, int filter);   /* TRK_ALL or a track */
int  trk_edit_input(struct trk_editor *ed, int in);
/* instrument on the cursor step, with the last note, velocity and gate.
 * Filter Tn: it becomes the instrument of track n's event on the step
 * (created if missing).  ALL: an event with that instrument on the step is
 * selected, else a new one goes on the first free track.  0 = no room. */
int  trk_edit_put(struct trk_editor *ed, int inst);

/* ---------------------------------------------------------------- */
/* view: the host draws text cells; inv = 1 for the cursor (inverted) */
struct trk_display {
    int cols, rows;                /* text cells available to the tracker */
    void (*text)(void *ctx, int col, int row, const char *s, int inv);
    void *ctx;
};

void trk_view_draw(struct trk_editor *ed, const struct trk_display *d);

#endif
