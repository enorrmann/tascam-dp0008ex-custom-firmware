/* SPDX-License-Identifier: MIT
 * ECHOFIELD DP-008EX: the sources: the factory sounds (in the image, IMA
 * ADPCM: decoded into PCM when chosen), WAV files from the card, RESAMPLE's
 * takes written as WAV. */
#ifndef SOUNDS_H
#define SOUNDS_H
#include <stddef.h>
#include <stdint.h>
#include "ef.h"

struct fsound {
    const char *name;
    uint32_t rate, frames;
    const uint8_t *b, *e;
};
extern const struct fsound FSOUND[];
extern const int NFSOUND;

/* a source in the memory pool (pcm 16-aligned, free with pool_free(pcm)) */
int snd_factory(int i, ef_source_t *s);   /* 0 = ok */
int snd_factory_find(const char *name);   /* index, -1 */
/* 8/16/24/32-bit PCM, 32-bit float, extensible; mixed to mono; over 48 kHz
 * halved; longer than EF_MAX_FRAMES cut.  0 = ok, else an error text;
 * progress(done, total) while it reads */
const char *snd_wav_load(const char *path, ef_source_t *s, void (*progress)(uint32_t, uint32_t));
int snd_wav_save(const char *path, const int16_t *pcm, uint32_t frames, uint32_t rate);   /* 0 = ok */
/* a WAV's header: 0 = one this reads, else the error text */
struct snd_info { uint32_t rate, bits, ch, frames; int flt; };
const char *snd_wav_info(const char *path, struct snd_info *i);
/* 1 file, 2 folder, 0 none; its size and its 8.3 name (sfn, may be 0) */
int snd_stat(const char *path, uint32_t *size, char *sfn, size_t n);
/* byte copy, dst replaced (removed when it fails); 0 = ok */
int snd_copy(const char *src, const char *dst, void (*progress)(uint32_t, uint32_t));

/* ui/browse.c: folders and WAVs anywhere on the card, the factory sounds in
 * the pseudo-folder FACTORY (in home).  cur: the source playing (where it
 * opens).  1 = a WAV (its path in out), 2 = a factory sound (*fac), 0 = none */
int browse_pick(const char *title, const char *home, const char *cur, char *out, size_t n, int *fac);

#endif
