/* PADLOOP: the disk task (ui/disk.c): the card's reads for the streamed voices (core/strm.c) and the takes' writes
 * (REC, RESAMPLE: the engine's ring to their file as it fills, OPTIMIZATIONS.md 6).  Above the UI, below audio. */
#ifndef DISK_H
#define DISK_H
#include <stdint.h>

void disk_start(void);
void disk_kick(void);                     /* wake it (a voice asked for a stream; the engine's pl_strm_kick) */
void disk_hold(int on);                   /* 1: no card access from it until 0 (USB, power off); returns once out */

/* a take: path.part preallocated for max frames; the task writes the ring in whole clusters as the engine fills it
 * (pl_rec_start with the same ring after this) */
int  take_open(const char *path, int16_t *ring, uint32_t ring_frames, uint32_t max, int stereo);
/* the engine stopped (pl_rec_stop): the rest of its frames written, the header, the file cut and renamed (keep) or
 * removed; waits for it.  0 ok */
int  take_close(uint32_t frames, int keep);
int  take_on(void);

typedef struct { uint32_t writes, wr_us, max_us; uint32_t lost; } take_stats_t;
void take_stats(take_stats_t *s);

#endif
