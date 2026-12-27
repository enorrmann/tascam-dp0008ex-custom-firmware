/* SPDX-License-Identifier: MIT
 * sedit.h: a sample made to loop (kernel 2.5), the part with no screen: portable C, any port, the PC tests
 * (kernel/tools/sedit).  The screen on it is include/seditui.h.
 *
 * The sample is never changed.  A few numbers say which piece of it is the loop (se_par_t), and se_read gives that loop's
 * frames, made as they are asked for: the preview plays them and the port's import writes them, so what is heard is what is
 * made.  The volume is apart (se_gain): an import may have its own.
 *
 *   se_open, se_scan    the sample read once, a piece a call: a table of levels for the outline and for se_auto
 *   se_view             the outline of any part, a column a pixel: the sample's, or the loop's, round its end
 *   se_auto             where the loop starts and how long it is, from its hits: the tempo by the autocorrelation of the
 *                       attacks, kept to whole BPMs when it is that near; the start on the first hit (or the file's start, when
 *                       the file is a loop already); the most bars (1, 2, 4 ..) that there are, up to a beat of them missing */
#ifndef SEDIT_H
#define SEDIT_H
#include <stdint.h>

typedef struct {
    int (*get)(void *ctx, uint32_t pos, uint32_t n, uint32_t *dst);   /* frames L << 16 | R & 0xffff; pos + n <= frames.  0 ok */
    void *ctx;
    uint32_t frames, rate;
} se_src_t;

#define SE_AUTO     99                     /* gain: the peak to -1 dB */
#define SE_GAIN     12                     /* or -12 .. 12 dB */
#define SE_JOIN     99                     /* ms, at most */
#define SE_MINLEN   64                     /* frames of a loop, at least */
#define SE_MAXBARS  1024u
#define SE_BPM_MIN  400                    /* tenths */
#define SE_BPM_MAX  3000

typedef struct {
    int32_t a, b;                          /* the loop: the sample's frames a .. b - 1; before 0 and after its end: silence */
    uint16_t bars;                         /* that are in it: 1, 2, 4 .. SE_MAXBARS */
    uint8_t join;                          /* ms.  The end meets the start: its last ms go into what the sample has before a; with
                                            * nothing before it, what follows b dies away over the start */
    int8_t gain;                           /* dB, or SE_AUTO */
    uint8_t lock;                          /* the length is a tempo's: moving the start moves the end */
} se_par_t;

void se_defaults(se_par_t *p, uint32_t frames, uint32_t bars);        /* all of it */
int  se_read(const se_src_t *s, const se_par_t *p, uint32_t pos, uint32_t n, uint32_t *dst);   /* of the loop; pos + n <= b - a */
int  se_joined(const se_src_t *s, const se_par_t *p);                 /* 1: its end is made to meet its start (join, and something to do it with) */
int32_t se_gain_q12(const se_par_t *p, uint32_t peak);                /* peak: the loop's, for SE_AUTO */
void se_gain(uint32_t *x, uint32_t n, int32_t g);                     /* g Q12, saturated */

uint32_t se_len(uint32_t rate, uint32_t bpm10, uint32_t beats, uint32_t bars);     /* frames of so many bars */
uint32_t se_bpm10(uint32_t rate, uint32_t beats, uint32_t bars, uint32_t len);     /* the tempo of so many frames; 99999: silly */

/* ---- the levels: a block of 64 frames (128, 256 .. in a long sample), its peak and its mean |x[n] - x[n-1]| (the highs: a hit has them) */
typedef struct { uint16_t pk, hf; } se_blk_t;
#define SE_BLKS 16384u                     /* a good table: 64 KB; 1024 at least */
#define SE_TMP  1024u
typedef struct {
    se_src_t s;
    se_blk_t *k;
    uint32_t sh, n, done;                  /* a block's frames, log2; blocks; read */
    int32_t last;
    int err;
    uint32_t conf;                         /* se_auto: how much of the sound repeats at the tempo it found, 0 .. 64 */
    uint32_t tmp[SE_TMP];
} se_t;
void se_open(se_t *e, const se_src_t *s, se_blk_t *blk, uint32_t max);
int  se_scan(se_t *e, uint32_t frames);    /* about so many more; 1: there is more, 0: all read, -1: a read failed */
uint32_t se_peak(const se_t *e, int32_t a, int32_t b);                /* of what has been read */
/* frames from .. from + len of the sample (p 0), or of the loop p, round its end (from >= -its length), in cols columns */
int  se_view(se_t *e, const se_par_t *p, int32_t from, uint32_t len, int16_t *lo, int16_t *hi, uint32_t cols);

int32_t se_attack(se_t *e, int32_t at, uint32_t reach);               /* where the sharpest attack within reach starts; none: at */
#define SE_WORK (32768u + 16384u)          /* bytes se_auto needs, 4-aligned */
/* all read first.  1: found (p: a, b, bars, lock).  0: no beat in it: the silence cut off at both ends, bars as near as the
 * tempo bpm10, the song's, says.  bpm10 also says which of 70 and 140 it is.  name10: the tempo its name gives (0: none), taken
 * when the attacks do not say otherwise */
int  se_auto(se_t *e, se_par_t *p, uint32_t bpm10, uint32_t name10, uint32_t beats, void *work);
uint32_t se_name_bpm10(const char *name);  /* "Loop 125.wav", "95BPM_x": the number from 60 to 200 with bpm after it, or the only one there is; 0 */

/* ---- what the preview plays: frames written ahead of the audio task, which never passes w */
typedef struct {
    int16_t *x;                            /* n stereo frames (and 16 bytes more), n a power of two */
    uint32_t n;
    volatile uint32_t w, r;                /* written, played: since the start */
} se_ring_t;
#endif
