/* PADLOOP: WAV files (ui/wav.c).  A sample is a file of the project's folder in this app's format (16-bit at PL_SR,
 * mono or stereo, data at byte 44), written once when it comes in (OPTIMIZATIONS.md 6). */
#ifndef WAV_H
#define WAV_H

#include <stddef.h>
#include <stdint.h>
#include "pl.h"

typedef struct { uint32_t frames, ms, rate, phases; uint8_t stereo, sinc; } wav_res_t;

/* any WAV (8/16/24/32-bit PCM, 32-bit float, extensible; the first two channels; 4..192 kHz) into dst in this
 * app's format: halvings and the windowed sinc (wav.c).  0 = ok, else an error text */
const char *wav_import(const char *src, const char *dst, wav_res_t *res, void (*progress)(uint32_t, uint32_t));
/* 0 = the file is in this app's format (frames, stereo, data_off out), else why not ("convert": import it) */
const char *wav_ours(const char *path, uint32_t *frames, int *stereo, uint32_t *data_off);
/* one of ours whole into the pool (fh: sf_open's): the frames (16-aligned, PL_SR, PL_PADF zero frames after), *mem
 * the block to free; 0 = no memory / a read failed */
int16_t *wav_read_whole(void *fh, uint32_t data_off, uint32_t frames, int stereo, void **mem);
/* frames [first, first + n) of s in the CPU's order into dst (past the end: zeros).  0 ok */
int wav_frames(const pl_smp_t *s, uint32_t first, uint32_t n, int16_t *dst);
uint32_t wav_peak(const pl_smp_t *s, uint32_t a, uint32_t b, void (*progress)(uint32_t, uint32_t));   /* |max| */
/* frames [a, b) of s into a new file dst, times gain (Q12, 4096 = as it is).  0 ok */
int wav_copy(const pl_smp_t *s, uint32_t a, uint32_t b, const char *dst, uint32_t gain_q12,
             void (*progress)(uint32_t, uint32_t));
/* frames [a, b) with the highs up (EMPHASIS: +6 dB from ~3 kHz) into a new file.  0 ok */
int wav_emphasis(const pl_smp_t *s, uint32_t a, uint32_t b, const char *dst, void (*progress)(uint32_t, uint32_t));
/* SAMPLE MERGE: n sources (frames [a, a + n), gain Q15) summed, or multiplied; stereo if one is.  The longest one's
 * length (MUL: the shortest's).  0 ok */
#define WAV_MERGE_N 4
struct wav_src { const pl_smp_t *s; uint32_t a, n; int32_t gain; };
int wav_merge(const char *dst, const struct wav_src *src, int n, int mul, void (*progress)(uint32_t, uint32_t));
/* a stereo file written as the frames come (BOUNCE; one at a time, the UI task's), room for max of them made first */
int  wav_out_begin(const char *path, uint32_t max);   /* 0 ok */
void wav_out_put(const int16_t *x, uint32_t frames);
int  wav_out_end(uint32_t frames, int ok);   /* 0 ok; ok 0: the file dropped */
uint32_t wav_out_frames(void);            /* the last one's */
/* frames from memory (two pieces: a ring's end and start) into a new file.  0 ok */
int wav_write(const char *path, const int16_t *a, uint32_t na, const int16_t *b, uint32_t nb, int stereo);
void wav_peaks(pl_smp_t *s);              /* its outline (streamed: a small read a column) */
void wav_header(uint8_t *h, uint32_t frames, int stereo);   /* 44 bytes */

/* the browser's preview: the start of any WAV (wav_import's formats) into the pool, 16-bit at its own rate (a 192
 * kHz one: every other frame), the first two channels, 16-aligned, PL_PADF zero frames after; at most max_bytes of the
 * file read and of memory taken (*cut: the file goes on).  s: an in-memory sample of it (its frames the whole count
 * from the start, zeros until read); *rate its rate; *mem the block to free.  ready(ctx): called once the first read
 * is in (s, *rate, *cut set), so it can sound while the rest is read (the reads run far ahead of a voice); after it,
 * no error is returned (a failed read leaves silence).  Reentrant (the import task's buffers untouched).  0 = ok,
 * else why not */
const char *wav_preview(const char *path, uint32_t max_bytes, pl_smp_t *s, uint32_t *rate, int *cut, void **mem,
                        void (*ready)(void *ctx), void *ctx);
int32_t wav_rate_cents(uint32_t rate);   /* 1200 log2(rate / PL_SR): the pitch + fine that play it at its speed */

struct wav_info { uint32_t rate, bits, ch, frames; int flt; };
const char *wav_info(const char *path, struct wav_info *i);
int file_stat(const char *path, uint32_t *size);  /* 1 file, 2 folder, 0 none */

/* ui/browse.c: folders and WAVs anywhere on the card.  1 = a WAV (its path in out), 0 = none.  pv (may be 0): F3 /
 * PLAY on a WAV hears it (play: 1 = playing, its line in info; stop: 1 = one was playing; moving, STOP, leaving stop
 * it) */
typedef struct { int (*play)(const char *path, char *info, int n); int (*stop)(void); } br_preview_t;
int browse_pick(const char *title, const char *home, char *out, size_t n, const br_preview_t *pv);
/* the same, for up to max files (of one folder): SHIFT held, the jog marks what it passes and PICK marks one; the number
 * picked (0 none), each one's path by browse_picked (until the next browse); out the first's */
int browse_more(const char *home, char *out, size_t n, const br_preview_t *pv, int max);
int browse_picked(int i, char *out, size_t n);   /* 1 ok */

#endif
