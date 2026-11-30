/*
 * Tracker pattern files (TRACK EDIT): plain text, made to be read and
 * edited by hand on a PC.  One event per line, written the way the
 * TRACK EDIT screen shows it:
 *
 *   ; drum machine pattern
 *   [pattern]
 *   format = dmtrk 1
 *   length = 16          steps, 1..64
 *   bpm = 120            20..300
 *   spb = 4              steps per beat, 1..8
 *   mute =               muted tracks, e.g. "2 5"
 *
 *   [events]
 *   ; step track = note inst vel gate
 *   00 T1 = C-4 01 64 06
 *   04 T2 = D#4 09 7F 0C
 *
 * step: decimal from 00 (as on screen); track T1..T8; note C-0..B-9
 * (C-4 = the sample's own pitch, '#' for sharps); inst, vel, gate: hex as
 * on screen (inst 01..80 = sample of the kit, vel 01..7F, gate in ticks,
 * 06 = one step).  Lines that do not parse are skipped.
 */
#ifndef PATFILE_H
#define PATFILE_H

#include "tracker.h"

#define PAT_EXT ".pat"

int trkpat_save(const char *path, const struct trk_song *s);
int trkpat_load(const char *path, struct trk_song *s);   /* 0 ok, -1 no file */

#endif
