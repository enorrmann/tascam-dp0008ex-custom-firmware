/* PADLOOP: sample files on the card (ui/sfile.c reads, ui/wout.c writes; OPTIMIZATIONS.md 6, the drum machine's
 * app/ui/io_fatfs.c):
 *   reading   a fast-seek map (CLMT: a seek reads nothing), and the stream's read: whole sectors of one cluster run
 *             straight from the card, int16 byte-swapped by the SD receive loop (sd_read_le16)
 *   writing   the file preallocated in one run (f_expand), written in whole clusters at cluster offsets (the header
 *             in the first), under "<name>.part", renamed when it is whole */
#ifndef SFILE_H
#define SFILE_H
#include <stdint.h>
#include "ff.h"

typedef struct sfile sfile_t;
sfile_t *sf_open(const char *path);       /* read, with its fast-seek map; 0 = can't */
void sf_close(sfile_t *f);
uint32_t sf_size(const sfile_t *f);
int sf_read_le16(void *f, uint32_t off, void *dst, uint32_t n);   /* pl_read_fn: n bytes at off (multiples of 512),
                                           * dst 4-aligned, one SD command a cluster run; n or -1 */
int sf_read(sfile_t *f, uint32_t off, void *dst, uint32_t n);     /* any bytes (FatFs); bytes read or -1 */

#define WOUT_BUF 32768u                   /* a write: one cluster (PL_SS_RB) */
typedef struct {
    FIL f;
    uint8_t *buf;                         /* WOUT_BUF bytes (the caller's) */
    uint32_t n, pos;                      /* bytes in buf; bytes written before them */
    int err;
    char path[64];
} wout_t;
int  wout_open(wout_t *w, const char *path, uint32_t size, uint8_t *buf);   /* path.part, size preallocated; 0 ok */
void wout_put(wout_t *w, const void *b, uint32_t n);
uint32_t wout_from(wout_t *w, FIL *f, uint32_t n);         /* n bytes of f from where it is, straight into buf (32 KB at
                                           * most; whole sectors where both are); how many came */
void wout_le16(wout_t *w, const int16_t *x, uint32_t n);   /* n int16 values, little-endian */
/* the rest written; hdr (the first hl bytes, the sizes now known) put again; the file cut to its length; renamed
 * to path (keep) or removed.  0 ok */
int  wout_close(wout_t *w, const uint8_t *hdr, uint32_t hl, int keep);
void le16_copy(uint8_t *dst, const int16_t *x, uint32_t n);   /* int16 -> little-endian bytes */

#endif
