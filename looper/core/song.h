/* SPDX-License-Identifier: MIT
 * LOOPER: what a song keeps (SONG.BIN) and its takes' files, as bytes: portable, tested on the PC.
 * A song is a folder, /LOOPER/SONGnn: SONG.BIN and a WAV a take, T<track>_<id>.WAV (16-bit stereo 44.1 kHz; the samples
 * start at byte 32768, so every block of the loop is one aligned 32 KB run of the card).
 * A take keeps the tempo it was made at (len / bars frames a bar), and an imported one its samples as they were in its WAV,
 * at 44.1 or 48 kHz (its header says): the engine plays it at the speed its bars ask for.  The same loop may be beside it made for the song's
 * tempo (a fit that is not FIT_REPITCH), with the track's insert in it (FREEZE), or both, S<track>_<id>.WAV: always from the
 * take, so it can be made again for any other. */
#ifndef SONG_H
#define SONG_H
#include <stdint.h>
#include "lp.h"

#define TAKE_HDR 32768u
#define SONG_FX  1200
#define SONG_MAX (64 + LP_TR * 56 + SONG_FX)
#define ID_MAX   0x7fffu                   /* one count for both kinds of file */
#define ID_S     0x8000u                   /* with it: an S file */

/* how a loop goes into its bars, and follows the tempo: as a tape; its pitch kept (made again for each tempo, in the
 * background; until then as a tape); its speed and pitch kept, cut or silence after it (the same); the song takes the
 * sample's tempo (when it is made; then a tape) */
enum { FIT_REPITCH, FIT_STRETCH, FIT_CUT, FIT_SONG };
typedef struct {
    uint16_t id, bars;                                               /* id 0: none */
    uint32_t len;
    uint8_t beats, fit;                                              /* a bar's; FIT_REPITCH .. FIT_CUT */
    uint16_t sid;                                                    /* its S file, with ID_S; 0: none */
    uint32_t slen;
    uint16_t sfx;                                                    /* the insert in the S file (ins_key); 0: none */
    uint16_t rate;                                                   /* its file's: LP_SR or 48000.  Not in SONG.BIN: the header's */
} take_t;
typedef struct { uint8_t type, on, frz; int16_t v[6]; } ins_t;       /* mfx.h's effect and values; frz: FREEZE */
typedef struct { take_t cur, prev; uint8_t mute, pan; ins_t ins; } strk_t;   /* prev: UN/REDO's */
typedef struct {
    uint16_t bpm10, next_id;
    uint8_t beats;
    uint16_t rec_bars;                                               /* 0 free, 1, 2, 4 .. 1024 */
    strk_t t[LP_TR];
    uint16_t fxn;
    uint8_t fx[SONG_FX];                                             /* the effects' snapshot (fxui_save) */
} song_t;

void song_new(song_t *s);
int  song_pack(const song_t *s, uint8_t *b);                         /* bytes, at most SONG_MAX */
int  song_unpack(song_t *s, const uint8_t *b, int n);                /* 0; -1 not a song.  A take that is not whole bars is dropped */
uint16_t ins_key(const ins_t *i);                                    /* of its effect and values, never 0; 0: it does nothing */
int  bars_step(uint32_t bars);                                       /* rec_bars as 0 (free), 1 .. LP_RECSTEPS */
int  song_empty(const song_t *s);
int  take_ok(uint32_t len, uint32_t bars, uint32_t beats);           /* 1: whole bars, that the engine can play at any tempo */
void take_header(uint8_t *h, uint32_t frames, uint32_t lead, uint32_t rate);   /* h: TAKE_HDR bytes, zeroed; lead: lp_trk_t's */
uint32_t take_rate(const uint8_t *h);                                /* of its first 64 bytes */
uint32_t take_lead(const uint8_t *h);                                /* of a take file's first 64 bytes */
uint32_t take_frames(const uint8_t *h, uint32_t size);               /* a take file's frames from its header's start and its size; 0: not one */
#endif
