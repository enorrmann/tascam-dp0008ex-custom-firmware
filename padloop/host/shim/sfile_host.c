/* PADLOOP host tests: ui/sfile.c's reads over stdio (the same rules: sf_read_le16 takes whole 512-byte sectors into a
 * 4-aligned buffer; the PC is little-endian, so no swap) */
#include <stdlib.h>
#include <string.h>
#include "sfile.h"

struct sfile { FILE *f; uint32_t size; };

sfile_t *sf_open(const char *path)
{
    sfile_t *f = calloc(1, sizeof *f);
    if (!f || !(f->f = fopen(path, "rb"))) { free(f); return 0; }
    fseek(f->f, 0, SEEK_END);
    f->size = (uint32_t)ftell(f->f);
    return f;
}
void sf_close(sfile_t *f) { if (f) { fclose(f->f); free(f); } }
uint32_t sf_size(const sfile_t *f) { return f->size; }
int sf_read_le16(void *fh, uint32_t off, void *dst, uint32_t n)
{
    sfile_t *f = (sfile_t *)fh;
    size_t got;
    if ((off & 511u) || (n & 511u) || !n || ((uintptr_t)dst & 3u)) return -1;
    if (off + n > (f->size + 511u) / 512u * 512u) return -1;
    fseek(f->f, (long)off, SEEK_SET);
    got = fread(dst, 1, n, f->f);
    if (got < n) memset((uint8_t *)dst + got, 0, n - got);
    return (int)n;
}
int sf_read(sfile_t *f, uint32_t off, void *dst, uint32_t n)
{
    if (fseek(f->f, (long)off, SEEK_SET)) return -1;
    return (int)fread(dst, 1, n, f->f);
}
