/* PADLOOP: writing sample files (sfile.h): whole clusters at cluster offsets into "<name>.part", preallocated in
 * one run, renamed when whole (OPTIMIZATIONS.md 6a; the drum machine's wavconv.c / io_fatfs.c).  FatFs calls only
 * (the PC tests run it over stdio). */
#include <string.h>
#include "sfile.h"

void le16_copy(uint8_t *dst, const int16_t *x, uint32_t n)
{
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    if (!(((uintptr_t)dst | (uintptr_t)x) & 3u)) {   /* two values a word: the bytes of each swapped */
        uint32_t *o = (uint32_t *)(void *)dst;
        const uint32_t *p = (const uint32_t *)(const void *)x;
        for (; n >= 2; n -= 2) {
            uint32_t w = *p++;
            *o++ = ((w & 0x00ff00ffu) << 8) | ((w >> 8) & 0x00ff00ffu);
        }
        dst = (uint8_t *)o;
        x = (const int16_t *)(const void *)p;
    }
#endif
    for (; n; n--, x++, dst += 2) {
        dst[0] = (uint8_t)*x;
        dst[1] = (uint8_t)((uint16_t)*x >> 8);
    }
}

int wout_open(wout_t *w, const char *path, uint32_t size, uint8_t *buf)
{
    char part[72];
    memset(w, 0, sizeof *w);
    w->buf = buf;
    w->n = w->pos = 0;
    w->err = 0;
    strncpy(w->path, path, sizeof w->path - 1);
    w->path[sizeof w->path - 1] = 0;
    strcpy(part, w->path);
    strcat(part, ".part");
    f_unlink(part);
    if (f_open(&w->f, part, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return -1;
    f_expand(&w->f, size, 1);             /* one run on the card (no room for one: written as it comes) */
    return 0;
}

static void flush(wout_t *w, uint32_t n)
{
    UINT put = 0;
    if (w->err) return;
    if (f_write(&w->f, w->buf, n, &put) != FR_OK || put != n) w->err = 1;
    w->pos += n;
}

void wout_put(wout_t *w, const void *b, uint32_t n)
{
    const uint8_t *s = (const uint8_t *)b;
    while (n) {
        uint32_t k = WOUT_BUF - w->n < n ? WOUT_BUF - w->n : n;
        memcpy(w->buf + w->n, s, k);
        w->n += k;
        s += k;
        n -= k;
        if (w->n == WOUT_BUF) { flush(w, WOUT_BUF); w->n = 0; }
    }
}

uint32_t wout_from(wout_t *w, FIL *f, uint32_t n)
{
    UINT got = 0;
    if (n > WOUT_BUF - w->n) n = WOUT_BUF - w->n;
    if (f_read(f, w->buf + w->n, n, &got) != FR_OK) got = 0;
    w->n += got;
    if (w->n == WOUT_BUF) { flush(w, WOUT_BUF); w->n = 0; }
    return got;
}

void wout_le16(wout_t *w, const int16_t *x, uint32_t n)
{
    while (n) {
        uint32_t k = (WOUT_BUF - w->n) / 2u;
        if (k > n) k = n;
        le16_copy(w->buf + w->n, x, k);
        w->n += 2u * k;
        x += k;
        n -= k;
        if (w->n == WOUT_BUF) { flush(w, WOUT_BUF); w->n = 0; }
    }
}

int wout_close(wout_t *w, const uint8_t *hdr, uint32_t hl, int keep)
{
    char part[72];
    UINT put = 0;
    int out = w->pos != 0;                /* the first cluster written already */
    if (hdr && !out && w->n >= hl) memcpy(w->buf, hdr, hl);   /* (still in the buffer) */
    if (w->n) flush(w, w->n);
    w->n = 0;
    if (!w->err && f_truncate(&w->f) != FR_OK) w->err = 1;   /* (the preallocated rest given back) */
    if (!w->err && hdr && out &&
        (f_lseek(&w->f, 0) != FR_OK || f_write(&w->f, hdr, hl, &put) != FR_OK || put != hl))
        w->err = 1;
    if (f_close(&w->f) != FR_OK) w->err = 1;
    strcpy(part, w->path);
    strcat(part, ".part");
    if (!keep || w->err) { f_unlink(part); return keep ? -1 : 0; }
    f_unlink(w->path);
    return f_rename(part, w->path) == FR_OK ? 0 : -1;
}
