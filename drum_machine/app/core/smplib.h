/*
 * Sample library: loads WAV files into sample memory (int16) and shares
 * them: a file used by several slots, tracks or kits is loaded once
 * (reference counted).  Paths are absolute; kits keep their samples in
 * their project's SAMPLES folder (files.h).  DM_LIB_ROOT is only where the
 * sample browser starts.
 *
 * RAM or stream: each kit slot says whether it wants its sample whole in
 * memory or streamed (kit_slot.stream).  A sample is loaded whole when at
 * least one of its users wants that; when all of them stream it, only its
 * first frames (the head, smp_head_frames) are in memory, its file stays open and the
 * stream service (sstream.h) reads the rest while it plays.  A sample no
 * longer than the head is always whole.
 */
#ifndef SMPLIB_H
#define SMPLIB_H

#include "dm.h"
#include "wav.h"
#include "sstream.h"

#define DM_ROOT          "/DRUMS"
#define DM_LIB_ROOT      "/DRUMS/SAMPLES"
#define SMP_MAX          128                /* samples in memory */
#define SMP_RAM_MAX_DEF  60                 /* KB: default of the RAM / stream limit */

void           smp_init(void);
/* path = absolute file path; stream = what this user wants (1 = head +
 * stream); returns a referenced sample or NULL (*err gets a message) */
struct sample *smp_get(const char *path, int stream, const char **err);
void           smp_put(struct sample *s, int stream);  /* drop a reference taken with that stream */
void           smp_rename(const char *from, const char *to);   /* a loaded file moved / was copied */
/* the file at path changed (converted on import): load it again, same
 * RAM / stream choice; *old_rate = the rate it had; NULL = not loaded / failed */
struct sample *smp_reload(const char *path, uint32_t *old_rate);
int            smp_count(void);
int            smp_streamed(void);                     /* samples with only the head in memory */
struct sample *smp_at(int i);                           /* loaded samples, for lists */
/* memory the file takes in RAM when loaded whole (int16, 1-2 channels); 0 = not a WAV */
uint32_t       smp_ram_bytes(const char *path);
/* frames of the head of a streamed file: at least SS_HEAD_MIN, up to the
 * first SS_RB boundary of the file after that */
uint32_t       smp_head_frames(uint32_t data_off, uint32_t block);
static inline uint32_t smp_mem(const struct sample *s)  /* bytes of s in memory now */
{
    return s ? s->loaded * s->channels * 2 : 0;
}

#endif
