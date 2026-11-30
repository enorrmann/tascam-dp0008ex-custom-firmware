/* FatFs glue: disk I/O on the ATA driver, OS hooks, mount helpers. */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "ff.h"
#include "diskio.h"

static FATFS fatfs;
static int mounted;
static DSTATUS dstat = STA_NOINIT;

/* ---- diskio ---- */
DSTATUS disk_initialize(BYTE pdrv)
{
    if (pdrv)
        return STA_NOINIT;
    if (!sd.present && sd_init() != 0)
        return dstat = STA_NOINIT | STA_NODISK;
    dstat = 0;
    return dstat;
}

DSTATUS disk_status(BYTE pdrv)
{
    return pdrv ? STA_NOINIT : dstat;
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count)
{
    if (pdrv || (dstat & STA_NOINIT))
        return RES_NOTRDY;
    return sd_read(sector, count, buff) ? RES_ERROR : RES_OK;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count)
{
    if (pdrv || (dstat & STA_NOINIT))
        return RES_NOTRDY;
    return sd_write(sector, count, buff) ? RES_ERROR : RES_OK;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
    if (pdrv || (dstat & STA_NOINIT))
        return RES_NOTRDY;
    switch (cmd) {
    case CTRL_SYNC:
        return RES_OK;                /* writes are synchronous */
    case GET_SECTOR_COUNT:
        *(LBA_t *)buff = sd.sectors;
        return RES_OK;
    case GET_SECTOR_SIZE:
        *(WORD *)buff = 512;
        return RES_OK;
    case GET_BLOCK_SIZE:
        *(DWORD *)buff = 1;
        return RES_OK;
    }
    return RES_PARERR;
}

DWORD get_fattime(void)
{
    /* no RTC: 2026-01-01 00:00 */
    return ((DWORD)(2026 - 1980) << 25) | (1UL << 21) | (1UL << 16);
}

/* ---- OS hooks (FF_USE_LFN == 3, FF_FS_REENTRANT == 1) ---- */
void *ff_memalloc(UINT n)  { return pvPortMalloc(n); }
void  ff_memfree(void *p)  { vPortFree(p); }

static SemaphoreHandle_t ffmtx[FF_VOLUMES + 1];
int  ff_mutex_create(int v) { ffmtx[v] = xSemaphoreCreateMutex(); return ffmtx[v] != NULL; }
void ff_mutex_delete(int v) { vSemaphoreDelete(ffmtx[v]); ffmtx[v] = NULL; }
int  ff_mutex_take(int v)   { return xSemaphoreTake(ffmtx[v], FF_FS_TIMEOUT) == pdTRUE; }
void ff_mutex_give(int v)   { xSemaphoreGive(ffmtx[v]); }

/* ---- helpers ---- */
static const char *const fr_names[] = {
    "OK", "DISK_ERR", "INT_ERR", "NOT_READY", "NO_FILE", "NO_PATH",
    "INVALID_NAME", "DENIED", "EXIST", "INVALID_OBJECT", "WRITE_PROTECTED",
    "INVALID_DRIVE", "NOT_ENABLED", "NO_FILESYSTEM", "MKFS_ABORTED", "TIMEOUT",
    "LOCKED", "NOT_ENOUGH_CORE", "TOO_MANY_OPEN", "INVALID_PARAM",
};

const char *fs_strerror(int fr)
{
    if (fr >= 0 && fr < (int)(sizeof fr_names / sizeof fr_names[0]))
        return fr_names[fr];
    return "?";
}

int fs_mounted(void)
{
    return mounted;
}

/* Log the MBR: TASCAM keeps its raw song area next to the FAT32 partition
 * that USB shows to the PC; FatFs mounts the first partition that holds a
 * real FAT boot sector and ignores the rest. */
static void log_partitions(void)
{
    static uint8_t s0[512] __attribute__((aligned(4)));
    int i;
    if (sd_read(0, 1, s0) != 0)
        return;
    if (s0[0x1fe] != 0x55 || s0[0x1ff] != 0xaa) {
        klog("MBR: sin firma (%02x %02x)", s0[0x1fe], s0[0x1ff]);
        return;
    }
    if (!memcmp(s0 + 0x36, "FAT", 3) || !memcmp(s0 + 0x52, "FAT", 3)) {
        klog("MBR: sector 0 es FAT (sin particiones)");
        return;
    }
    for (i = 0; i < 4; i++) {
        const uint8_t *e = s0 + 0x1be + 16 * i;
        uint32_t st = e[8] | e[9] << 8 | e[10] << 16 | (uint32_t)e[11] << 24;
        uint32_t n = e[12] | e[13] << 8 | e[14] << 16 | (uint32_t)e[15] << 24;
        if (e[4] || st || n)
            klog("P%d tipo %02x %u+%u", i + 1, e[4], st, n);
    }
}

int fs_mount(void)
{
    FRESULT fr = f_mount(&fatfs, "", 1);
    mounted = (fr == FR_OK);
    if (dstat == 0)
        log_partitions();
    if (mounted) {
        static const char *const t[] = { "?", "FAT12", "FAT16", "FAT32", "exFAT" };
        uint32_t end = (uint32_t)fatfs.database + (uint32_t)(fatfs.n_fatent - 2) * fatfs.csize;
        klog("FS: %s @%u, %u KB/clu", t[fatfs.fs_type < 5 ? fatfs.fs_type : 0],
             (unsigned)fatfs.volbase, (unsigned)fatfs.csize / 2);
        sd_write_window((uint32_t)fatfs.volbase, end);
    } else {
        sd_write_window(0, 0);
        klog("FS: mount failed: %s", fs_strerror(fr));
    }
    return fr;
}

uint32_t fs_volbase(void)
{
    return mounted ? (uint32_t)fatfs.volbase : 0;
}

void fs_unmount(void)
{
    if (mounted) {
        klog("FS: desmontada");
        f_mount(NULL, "", 0);
        mounted = 0;
    }
    sd_write_window(0, 0);
}

static FRESULT fput(FIL *f, const char *fmt, ...)
{
    char b[LOG_COLS + 64];
    UINT bw;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof b - 1)
        n = sizeof b - 1;
    return f_write(f, b, (UINT)n, &bw);
}

/* Append the RAM log to a text file (created if missing). */
int fs_log_append(const char *path)
{
    FIL f;
    FRESULT fr, fr2;
    int i, n = klog_count();

#ifdef DM_NOLOG
    (void)path; (void)i; (void)n; (void)fr; (void)fr2; (void)f;
    return FR_OK;                           /* release build: no log files */
#endif
    if (!mounted)
        return FR_NOT_READY;
    fr = f_open(&f, path, FA_WRITE | FA_OPEN_APPEND);
    if (fr != FR_OK)
        return fr;
    fr = fput(&f, "---- %s %s, %u lines logged ----\r\n", KERNEL_NAME, KERNEL_VERSION,
              (unsigned)klog_total());
    for (i = 0; i < n && fr == FR_OK; i++) {
        uint32_t t = klog_stamp(i);
        fr = fput(&f, "[%5u.%03u] %s\r\n", (unsigned)(t / 1000), (unsigned)(t % 1000), klog_line(i));
    }
    fr2 = f_close(&f);
    return fr != FR_OK ? fr : fr2;
}
