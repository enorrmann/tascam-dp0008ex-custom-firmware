/*
 * MIDI export of a tracker pattern (Standard MIDI File, format 1).
 *
 * The pattern is played once through the tracker's own player, so the file
 * has what is heard: chords, phrases (arpeggios, strums ...), swing, ties,
 * and a new note of a track ends that track's previous one.  Muted tracks
 * are left out.  480 ticks per beat; track 0 = tempo and the pattern name,
 * then one track per instrument used, named after its sample, each on its
 * own channel (channel 10, GM drums, is skipped).  Note: C-4 (the sample's
 * own pitch) = MIDI 60.  The file lasts exactly the pattern: notes that
 * would ring past its end stop there.
 */
#ifndef MIDIFILE_H
#define MIDIFILE_H

#include "tracker.h"

#define MIDI_EXT ".mid"
#define MIDI_PPQ 480

/* name(ctx, inst): the instrument's track name, 0 = not playable (left
 * out, as the player's host does).  Returns the notes written, -1 = could
 * not write the file, -2 = no memory.  *full = 1 when the pattern has more
 * notes than fit (the last ones are left out). */
int midi_export(const char *path, const struct trk_song *s, const char *title,
                const char *(*name)(void *ctx, int inst), void *ctx, int *full);

#endif
