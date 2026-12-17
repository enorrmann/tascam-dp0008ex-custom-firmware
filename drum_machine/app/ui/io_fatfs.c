/* dmio.h on the DP-008EX: FatFs files, sample pool memory, UI progress. */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "mempool.h"
#include "uikit.h"
#include "dmio.h"
#include "engine.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "ff.h"

struct dmfile {
    FIL  f;
    char buf[256];               /* read-ahead for dmf_gets */
    UINT n, pos;
    DWORD *clmt;                 /* fast-seek map (dmf_fastseek) */
};
struct dmdir { DIR d; };

dmfile *dmf_open(const char *path, int mode)
{
    dmfile *f = pvPortMalloc(sizeof *f);
    if (!f) return 0;
    memset(f, 0, sizeof *f);
    if (f_open(&f->f, path, mode == DMF_WRITE ? (FA_WRITE | FA_CREATE_ALWAYS) : FA_READ) != FR_OK) {
        vPortFree(f);
        return 0;
    }
    return f;
}

void dmf_close(dmfile *f)
{
    f_close(&f->f);
    if (f->clmt) vPortFree(f->clmt);
    vPortFree(f);
}

/* FatFs fast seek: the file's cluster runs in a table, so f_lseek finds a
 * cluster without reading the FAT.  A table too small for the file reports
 * the size it needs in tbl[0]; one retry with that. */
int dmf_fastseek(dmfile *f)
{
    UINT n = 32;
    int tries;
    for (tries = 0; tries < 2; tries++) {
        DWORD *t = pvPortMalloc(n * sizeof(DWORD));
        FRESULT r;
        if (!t) return -1;
        t[0] = n;
        f->f.cltbl = t;
        r = f_lseek(&f->f, CREATE_LINKMAP);
        if (r == FR_OK) { f->clmt = t; return 0; }
        f->f.cltbl = 0;
        n = (UINT)t[0];
        vPortFree(t);
        if (r != FR_NOT_ENOUGH_CORE || n > 4096) return -1;
    }
    return -1;
}

uint32_t dm_us(void) { return TEST_US(); }   /* stream / import stats: test build only */

int dm_fragments(const char *path)
{
    FIL f;
    DWORD t[4];                           /* size, one run (length, first cluster), end */
    FRESULT r;
    int n = 0;
    if (f_open(&f, path, FA_READ) != FR_OK) return 0;
    t[0] = 4;
    f.cltbl = t;
    r = f_lseek(&f, CREATE_LINKMAP);
    if (r == FR_OK) n = 1;
    else if (r == FR_NOT_ENOUGH_CORE) n = (int)((t[0] - 2) / 2);   /* t[0] = items needed */
    f.cltbl = 0;
    f_close(&f);
    return n;
}

int dmf_read_le16(dmfile *f, uint32_t off, void *dst, uint32_t n)
{
    FATFS *fs = f->f.obj.fs;
    DWORD *t = f->clmt;
    uint32_t cb, ci, clst = 0, run = 0;
    LBA_t sector;
    if (!t || !fs || !fs->fs_type || fs->id != f->f.obj.id) return -1;   /* card remounted */
    if ((off & 511) || (n & 511) || !n || ((uintptr_t)dst & 3)) return -1;
    if (off + n > ((uint32_t)f_size(&f->f) + 511) / 512 * 512) return -1;
    cb = (uint32_t)fs->csize * 512u;
    ci = off / cb;
    for (t++; *t; t += 2) {                       /* CLMT: (clusters, first cluster) pairs */
        if (ci < t[0]) { clst = t[1] + ci; run = t[0] - ci; break; }
        ci -= t[0];
    }
    if (clst < 2 || off % cb + n > run * cb) return -1;
    sector = fs->database + (LBA_t)(clst - 2) * fs->csize + (off % cb) / 512;
    return sd_read_le16((uint32_t)sector, n / 512, dst) == 0 ? (int)n : -1;
}

int dmf_expand(dmfile *f, uint32_t size)
{
    return f_expand(&f->f, size, 1) == FR_OK ? 0 : -1;
}

static SemaphoreHandle_t lock_mtx;
void dm_lock(int on)
{
    if (!lock_mtx) {
        taskENTER_CRITICAL();
        if (!lock_mtx) {
            static StaticSemaphore_t buf;
            lock_mtx = xSemaphoreCreateMutexStatic(&buf);
        }
        taskEXIT_CRITICAL();
    }
    if (on) xSemaphoreTake(lock_mtx, portMAX_DELAY);
    else xSemaphoreGive(lock_mtx);
}

int dmf_read(dmfile *f, void *b, uint32_t n)
{
    UINT br = 0;
    f->n = f->pos = 0;
    return f_read(&f->f, b, n, &br) == FR_OK ? (int)br : -1;
}

int dmf_write(dmfile *f, const void *b, uint32_t n)
{
    UINT bw = 0;
    return f_write(&f->f, b, n, &bw) == FR_OK ? (int)bw : -1;
}

int dmf_seek(dmfile *f, uint32_t off)
{
    f->n = f->pos = 0;
    return f_lseek(&f->f, off) == FR_OK ? 0 : -1;
}

uint32_t dmf_size(dmfile *f) { return (uint32_t)f_size(&f->f); }

int dmf_gets(dmfile *f, char *out, int n)
{
    int k = 0, any = 0;
    for (;;) {
        char c;
        if (f->pos >= f->n) {
            f->pos = 0;
            if (f_read(&f->f, f->buf, sizeof f->buf, &f->n) != FR_OK || !f->n)
                break;
        }
        c = f->buf[f->pos++];
        any = 1;
        if (c == '\n') break;
        if (c == '\r') continue;
        if (k < n - 1) out[k++] = c;
    }
    out[k] = 0;
    return any;
}

int dmf_printf(dmfile *f, const char *fmt, ...)
{
    char b[200];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof b - 1) n = sizeof b - 1;
    return dmf_write(f, b, (uint32_t)n);
}

dmdir *dmd_open(const char *path)
{
    dmdir *d = pvPortMalloc(sizeof *d);
    if (!d) return 0;
    if (f_opendir(&d->d, path) != FR_OK) { vPortFree(d); return 0; }
    return d;
}

int dmd_read(dmdir *d, dm_dirent *e)
{
    FILINFO fi;
    for (;;) {
        if (f_readdir(&d->d, &fi) != FR_OK || !fi.fname[0])
            return 0;
        if (fi.fattrib & (AM_HID | AM_SYS))
            continue;
        if (fi.fname[0] == '.')
            continue;                      /* "." "..", ._ files of macOS */
        snprintf(e->name, sizeof e->name, "%s", fi.fname);
        e->size = (uint32_t)fi.fsize;
        e->dir = (fi.fattrib & AM_DIR) != 0;
        return 1;
    }
}

void dmd_close(dmdir *d) { f_closedir(&d->d); vPortFree(d); }

int dm_mkdir(const char *path)
{
    FRESULT r = f_mkdir(path);
    return r == FR_OK || r == FR_EXIST ? 0 : -1;
}

int dm_exists(const char *path)
{
    FILINFO fi;
    if (f_stat(path, &fi) != FR_OK) return 0;
    return (fi.fattrib & AM_DIR) ? 2 : 1;
}

int dm_stat(const char *path, uint32_t *size, uint32_t *stamp)
{
    FILINFO fi;
    FRESULT r = f_stat(path, &fi);
    if (r != FR_OK) return -(int)r;
    *size = (uint32_t)fi.fsize;
    *stamp = (uint32_t)fi.fdate << 16 | fi.ftime;
    return 0;
}

int dm_remove(const char *path) { return f_unlink(path) == FR_OK ? 0 : -1; }
int dm_rename(const char *a, const char *b) { return f_rename(a, b) == FR_OK ? 0 : -1; }

void dm_fatal(const char *what, int code) { panic("%s: %d", what, code); }
void *dm_alloc(uint32_t n)  { return pool_alloc(n); }
void dm_free(void *p)       { pool_free(p); }
uint32_t dm_mem_free(void)  { return pool_free_bytes(); }
void dm_sleep_ms(uint32_t ms) { vTaskDelay(ms ? ms : 1); }

void dm_progress(const char *what, uint32_t done, uint32_t total)
{
    static uint32_t last;
    if (done != total && uptime_ms() - last < 150)
        return;
    last = uptime_ms();
    ui_progress("Please wait", what, done, total);
}
