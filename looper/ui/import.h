/* SPDX-License-Identifier: MIT
 * LOOPER: samples into tracks, in the background (import.c), and the browser that picks them (browse.c). */
#ifndef IMPORT_H
#define IMPORT_H
#include <stddef.h>
#include <stdint.h>
#include "lp.h"
#include "song.h"

/* what a track's loop is made from, and how (the SAMPLE page) */
enum { FROM_NONE, FROM_FILE, FROM_TAKE };                     /* SRCn.WAV, what was imported; a take of the track */
typedef struct {
    uint8_t from, fit, rev;                /* fit: FIT_* (song.h) */
    int8_t pitch, gain;                    /* semitones; dB or SM_AUTO */
    uint16_t id, made;                     /* the take it is made from; the take it made */
    uint16_t bars;
    uint32_t frames, a, b, rate;           /* the source's; the range; its rate */
    char name[12];
} edit_t;
extern edit_t edits[LP_TR];

void imp_start(void);
void edit_of(int t);                      /* edits[t] for what the track plays now */
void edit_defaults(int t);
int  imp_file(int t, const char *path);   /* 0: started.  Copied into the song as it is, with the defaults: a tape */
int  imp_render(int t, uint32_t bpm10);   /* edits[t]; at another tempo (FIT_SONG), or 0 */
int  imp_defrag(void);                    /* the song's takes that are in pieces, one by one; how many */
uint32_t imp_song_bpm(int t);             /* FIT_SONG: tenths */
int  imp_busy(int *t, int *pct);          /* 1: at it (t -1: defrag).  Another version of a take is not told here: what the user asks for
                                           * comes first, and stops it */
/* take k of track t made again: len frames (another tempo: k->fit), and through i (its insert; 0 none).  0: started */
int  imp_ver(int t, const take_t *k, uint32_t len, const ins_t *i);
int  imp_ver_at(uint32_t *len, uint16_t *sfx, int *pct);      /* 1 + the track, and what it makes; 0 none */
void imp_ver_stop(void);                  /* not wanted any more; not waited for */
void imp_cancel(void);                    /* what is under way given up; returns when the card is free of it */
/* UI loop.  1: a job ended: t its track, err why not (0: EDIT.TMP is its take, for disk_adopt), bpm10 the tempo it was made
 * for (0: the song's), replace: over the take it made before, not beside it */
typedef struct { int t, how; const char *err; take_t k; uint32_t bpm10; const edit_t *e; } imp_done_t;   /* how, k: disk_adopt's; e: an import's */
int  imp_done(imp_done_t *d);

typedef struct { uint32_t rate, bits, ch, frames; int flt; } wav_info_t;
const char *wav_info(const char *path, wav_info_t *i);        /* 0, or why not */
int  pv_play(const char *path, char *line, size_t n);         /* its first seconds, through the output.  1: it sounds */
void pv_stop(void);
int  browse_pick(char *out, size_t n);    /* 1: a WAV, its path */
#endif
