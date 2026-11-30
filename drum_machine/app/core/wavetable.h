/*
 * Wavetable tables built from a sample (mode "wave"), once, by the UI task:
 *
 *   frames   in-between frames precalculated: the table is expanded to
 *            `want` frames, each a crossfade of its two original
 *            neighbours (what a real-time crossfade would play, done once)
 *   mipmap   one band-limited copy of every frame per octave (integer FFT):
 *            level L has n >> L samples and harmonics up to (n >> L) / 4,
 *            so a note reads the level whose top harmonic stays under
 *            Nyquist (no aliasing); the same cost per sample as level 0
 *
 * The engine only reads a table; the app swaps tables with
 * engine_kill_table() before freeing the old one.
 */
#ifndef WAVETABLE_H
#define WAVETABLE_H

#include "dm.h"

#define WT_LEVELS   9               /* 4096 .. 16 samples */
#define WT_MIP_MAX  4096            /* largest frame with mipmaps (FFT size) */
#define WT_MIP_MIN  16              /* smallest level */

struct wtable {
    /* what it was built from (the app rebuilds when one changes) */
    const struct sample *smp;
    const int16_t *sdata;
    uint32_t st, en, n;             /* region and frame size */
    uint16_t want;                  /* frames asked for, 0 = as in the file */
    uint8_t  mip;                   /* asked for mipmaps */
    /* the table */
    uint8_t  ch;
    uint8_t  levels;                /* 1 = no mipmaps */
    uint32_t nf;                    /* frames */
    uint32_t len[WT_LEVELS];        /* samples per frame at each level */
    int16_t *lv[WT_LEVELS];         /* level L: nf frames of len[L] (x ch) */
    uint32_t bytes;                 /* memory used */
};

/* frame size of a wave slot (0 = the file's clm, else 2048), clamped to the region */
uint32_t wt_frame_size(const struct kit_slot *ks);
/* the region of a slot in the sample: st..en */
void wt_region(const struct kit_slot *ks, uint32_t *st, uint32_t *en);
/* frames a slot's "WT frames" setting asks for (0 = off) */
uint32_t wt_want_frames(int code);
/* NULL = not needed (no expansion and no mipmap would change anything),
 * out of memory or bad input; *err says which */
struct wtable *wt_build(const struct sample *s, uint32_t st, uint32_t en, uint32_t n,
                        uint32_t want, int mip, const char **err);
void wt_free(struct wtable *t);
/* level for a level-0 step (Q16 samples per output frame) */
int wt_level(const struct wtable *t, uint32_t step0);

#endif
