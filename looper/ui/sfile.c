/* SPDX-License-Identifier: MIT
 * LOOPER: a take's file, read by blocks (sfile.h); from PADLOOP's. */
#include <string.h>
#include "kernel.h"
#include "mempool.h"
#include "sfile.h"

struct sfile {
    FIL f;
    DWORD *clmt;
};

/* the fast-seek map: a table too small reports the size it needs in tbl[0]; one retry with that */
static int fastseek(sfile_t *f)
{
    UINT n = 32;
    int tries;
    for (tries = 0; tries < 2; tries++) {
        DWORD *t = (DWORD *)pool_alloc(n * sizeof(DWORD));
        FRESULT r;
        if (!t) return -1;
        t[0] = n;
        f->f.cltbl = t;
        r = f_lseek(&f->f, CREATE_LINKMAP);
        if (r == FR_OK) { f->clmt = t; return 0; }
        f->f.cltbl = 0;
        n = (UINT)t[0];
        pool_free(t);
        if (r != FR_NOT_ENOUGH_CORE || n > 4096) return -1;
    }
    return -1;
}

sfile_t *sf_open(const char *path)
{
    sfile_t *f = (sfile_t *)pool_alloc(sizeof *f);
    if (!f) return 0;
    memset(f, 0, sizeof *f);
    if (f_open(&f->f, path, FA_READ) != FR_OK) { pool_free(f); return 0; }
    if (fastseek(f)) { f_close(&f->f); pool_free(f); return 0; }
    return f;
}

void sf_close(sfile_t *f)
{
    if (!f) return;
    f->f.cltbl = 0;
    f_close(&f->f);
    if (f->clmt) pool_free(f->clmt);
    pool_free(f);
}

uint32_t sf_size(const sfile_t *f) { return (uint32_t)f_size(&f->f); }
uint32_t sf_runs(const sfile_t *f) { return f->clmt ? (uint32_t)(f->clmt[0] - 2u) / 2u : 0; }

static int blocks(sfile_t *f, uint32_t off, void *dst, uint32_t n, int (*rd)(uint32_t, uint32_t, uint8_t *))
{
    FATFS *fs = f->f.obj.fs;
    uint32_t cb, left = n;
    uint8_t *d = (uint8_t *)dst;
    if (!f->clmt || !fs || !fs->fs_type || fs->id != f->f.obj.id) return -1;   /* the card mounted again */
    if ((off & 511u) || (n & 511u) || !n || ((uintptr_t)dst & 3u)) return -1;
    if (off + n > ((uint32_t)f_size(&f->f) + 511u) / 512u * 512u) return -1;
    cb = (uint32_t)fs->csize * 512u;
    while (left) {                        /* one command a cluster run (a file in pieces: one more at each seam) */
        DWORD *t = f->clmt + 1;
        uint32_t ci = off / cb, clst = 0, run = 0, k;
        LBA_t sector;
        for (; *t; t += 2) {              /* (clusters, first cluster) pairs */
            if (ci < t[0]) { clst = t[1] + ci; run = t[0] - ci; break; }
            ci -= t[0];
        }
        if (clst < 2) return -1;
        k = run * cb - off % cb;
        if (k > left) k = left;
        sector = fs->database + (LBA_t)(clst - 2) * fs->csize + (off % cb) / 512u;
        if (rd((uint32_t)sector, k / 512u, d)) return -1;
        off += k;
        d += k;
        left -= k;
    }
    return (int)n;
}

int sf_read_le16(sfile_t *f, uint32_t off, void *dst, uint32_t n) { return blocks(f, off, dst, n, sd_read_le16); }
int sf_read_raw(sfile_t *f, uint32_t off, void *dst, uint32_t n) { return blocks(f, off, dst, n, sd_read); }

int sf_read(sfile_t *f, uint32_t off, void *dst, uint32_t n)
{
    UINT got = 0;
    if (f_lseek(&f->f, off) != FR_OK || f_read(&f->f, dst, n, &got) != FR_OK) return -1;
    return (int)got;
}
