/*
 * Sample freeze: a kit sample is rendered once with its settings now
 * (region, tune, reverse, mode, filter, envelopes, pitch envelope,
 * wavetable, grains) into a new sample in RAM.  With freeze on the slot
 * plays that copy as a plain voice: no filter, grains, crossfade or pitch
 * envelope per note, only resampling for the note's pitch.  Live on the
 * copy: the note, velocity (Vel sens), volume, pan, release, choke,
 * detune, auto pan, level jitter.  Unison is baked: all its voices are
 * in the copy, which then plays as one voice (the cheap way to a supersaw).
 *
 * Off is lossless: the copy is dropped (and its file deleted), the sample
 * and its settings were never changed.  Every time freeze is turned on, or
 * a baked setting changes while it is on, the copy is rendered again and
 * saved in the project (app.c fz_poll); opening the project loads it.
 * Not with Chop (the note picks a slice: nothing single to bake).
 */
#ifndef FREEZE_H
#define FREEZE_H

#include "dm.h"

#define FZ_MAX_SECS 30                      /* longest copy (one-shot) */

/* render ks (its sample whole in RAM) at rate; NULL + *err on failure */
struct sample *fz_build(const struct kit_slot *ks, uint32_t rate, const char **err);
void           fz_free(struct sample *z);  /* engine lets go first; NULL = nothing */
/* what the copy depends on: a different key = render again.  env_on =
 * the project's envelope setting (off: notes at full level) */
uint32_t       fz_key(const struct kit_slot *ks, int env_on);
int            fz_possible(const struct kit_slot *ks);   /* 0 = chop on / no sample */
uint32_t       fz_bytes(const struct sample *z);
/* the copy on the card (project FROZEN/NN.wav, a normal 16-bit WAV with a
 * "dmfz" chunk holding the key): opening a project loads it instead of
 * rendering when the key still matches.  fz_save: 0 = ok (written to
 * .part, then renamed).  fz_load: NULL = missing, not ours or stale. */
int            fz_save(const struct sample *z, const char *path, uint32_t key);   /* key 0: plain WAV (resample) */
/* settings for a kit sample that plays a resampled copy of ks as ks's
 * frozen copy sounds: the live settings of ks, the rest neutral */
void           fz_resample_params(const struct kit_slot *ks, struct sound_params *out);
struct sample *fz_load(const char *path, uint32_t key, const char *name);

#endif
