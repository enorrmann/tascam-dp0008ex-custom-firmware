/* SPDX-License-Identifier: MIT
 * LOOPER: a take's file, read by blocks (PADLOOP's ui/sfile.c, the reader): a fast-seek map (a seek reads nothing) and
 * whole sectors of one cluster run straight from the card, int16 byte-swapped by the SD receive loop. */
#ifndef SFILE_H
#define SFILE_H
#include <stdint.h>
#include "ff.h"

typedef struct sfile sfile_t;
sfile_t *sf_open(const char *path);       /* 0 = can't */
void sf_close(sfile_t *f);
uint32_t sf_size(const sfile_t *f);
uint32_t sf_runs(const sfile_t *f);       /* its pieces on the card */
int sf_read_le16(sfile_t *f, uint32_t off, void *dst, uint32_t n);   /* n bytes at off (multiples of 512), dst
                                           * 4-aligned; n or -1 */
int sf_read_raw(sfile_t *f, uint32_t off, void *dst, uint32_t n);    /* the same, the bytes as they are */
int sf_read(sfile_t *f, uint32_t off, void *dst, uint32_t n);        /* any bytes (FatFs); bytes read or -1 */
#endif
