/*
 * SD stream service: long files are played from the card through a ring
 * buffer per stream.  A dedicated task (the only one that touches the files
 * of the streams) keeps every ring topped up in chunks; the audio path only
 * calls stream_read(), which never blocks and never touches the file system.
 *
 * Each ring is split in two halves (double buffering): the task refills a
 * half as soon as the reader has emptied it, so the reader always has at
 * least half a ring of slack (e.g. 64 KB = 0.37 s of 44.1 kHz stereo).
 */
#ifndef STREAM_H
#define STREAM_H

#include <stdint.h>

#define STREAM_MAX      16
#define STREAM_CHUNK    8192        /* bytes per file read */

struct stream_stats {
    uint32_t opened, reads, bytes, underruns, max_read_us;
};

void stream_service_start(void);

/* Open path and stream bytes [offset, offset+length) into the caller's
 * ring memory ring_mem (ring_size = power of two, >= 2 * STREAM_CHUNK).
 * loop = 1: when the end is reached, continue at loop_offset.
 * Blocks the caller until the first chunk is in.  Returns id >= 0 or < 0. */
int      stream_open(const char *path, uint32_t offset, uint32_t length,
                     void *ring_mem, uint32_t ring_size, int loop, uint32_t loop_offset);
void     stream_close(int id);                  /* asynchronous, safe anywhere but the audio path */

/* Audio path (any context, never blocks): */
uint32_t stream_read(int id, void *dst, uint32_t n);   /* bytes copied */
uint32_t stream_avail(int id);
int      stream_done(int id);                   /* end reached and ring drained */
void     stream_restart(int id, uint32_t offset); /* request: flush and refill from offset */

void     stream_get_stats(struct stream_stats *s);

#endif
