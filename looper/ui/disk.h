/* SPDX-License-Identifier: MIT
 * LOOPER: the disk task (ui/disk.c): the loops' reads, the takes' writes, their files, the song.  Every file of the
 * song is touched by this task only; the UI asks. */
#ifndef DISK_H
#define DISK_H
#include <stdint.h>
#include "song.h"

#define NSONG 99
extern song_t song;                       /* the one open.  The UI changes the tempo, mutes, pans, takes (undo, clear: of a
                                           * track with no take on its way) and then disk_save()s; the disk task adds takes */
extern int song_no;                       /* 1.. */

void disk_start(void);                    /* the task (priority 5: above the UI, below the audio) */
void disk_kick(void);
void disk_save(void);                     /* SONG.BIN when the streams leave time */
void disk_trash(int t, uint32_t id);      /* a take's file, or its other version's (ID_S), that nobody has any more: removed; 0 nothing */
void disk_file(char *b, int n, int t, uint32_t id);   /* its path in the open song */
/* song n opened (its SONG.BIN, or a new one): the engine stopped and empty.  Waits; 0 = ok, 1 = a new song, -1 = no card */
int  disk_open(int n);
int  disk_delete(int n);                  /* song n's folder (not the open one); waits */
/* EDIT.TMP (ui/import.c) becomes track t's: AD_NEW its take k (the one before it to UN/REDO), AD_REPLACE its take, in the
 * place of the one it has, AD_SAME the same take in another file (the loop goes on, from it), AD_VER take k->id's other
 * version: slen frames, sfx in it.  The files that nobody has any more are the caller's to trash (*old's id and sid, 0
 * none: the engine may still be reading them).  Waits; the new id (AD_VER's with ID_S), or -1 */
enum { AD_NEW, AD_REPLACE, AD_SAME, AD_VER };
int  disk_adopt(int t, int how, const take_t *k, take_t *old);
void disk_flush(void);                    /* waits until the takes and the song are on the card (5 s at most) */
void disk_hold(int on);                   /* 1: the task leaves the card alone (returns when it has) */
void disk_forget(void);                   /* the card came back (USB mode): every open file dropped */
int  disk_busy(void);                     /* takes on their way, or the song not saved */
void song_path(char *b, int n, const char *f);   /* a file in the open song's folder */

enum { DE_NONE, DE_FULL, DE_CARD };       /* no room for a take (one bar); a take that could not be saved */
int  disk_error(void);                    /* the last one, once */
int  disk_new_take(void);                 /* 1 + the track whose take was saved, once */

typedef struct { uint32_t rd_n, rd_us, rd_max, wr_n, wr_us, wr_max, prep_ms, save_ms, grow_ms, runs, err; } disk_stats_t;   /* grow_ms: the longest step of a file growing; runs: the last one's pieces on the card */
void disk_stats(disk_stats_t *s);
#endif
