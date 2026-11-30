/*
 * SD card: own driver only (src/sdhost.c), since v0.14.
 *
 * The DP-008EX talks native SD through the MCF5249 flash media interface
 * (0x80000460-0x8000047c).  v0.6-0.8 borrowed the stock SRAM driver;
 * v0.9 verified the own reader against it (64 sectors identical), v0.13
 * the own writer (KTEST.BIN selftest).  Nothing of the stock firmware is
 * used any more.
 *
 * Writes are only accepted inside the mounted FAT volume (sd_write_window):
 * the raw TASCAM song area and the MBR can never be written.
 */
#include <string.h>
#include "kernel.h"
#include "FreeRTOS.h"
#include "semphr.h"

struct sd_info sd;
static SemaphoreHandle_t mtx;
static uint32_t n_reads, n_writes;
static uint32_t wr_lo, wr_hi;

uint32_t sd_stat_reads(void)  { return n_reads; }
uint32_t sd_stat_writes(void) { return n_writes; }

void sd_write_window(uint32_t lo, uint32_t hi)
{
    wr_lo = lo;
    wr_hi = hi;
    klog("SD: escritura solo en %u..%u", lo, hi);
}

static void lock(void)   { if (mtx) xSemaphoreTake(mtx, portMAX_DELAY); }
static void unlock(void) { if (mtx) xSemaphoreGive(mtx); }

int sd_init(void)
{
    int r;
    if (!mtx)
        mtx = xSemaphoreCreateMutex();
    lock();
    klog("SD: FMCFG %08x INT %08x", (unsigned)REG32(MBAR2 + 0x460),
         (unsigned)REG32(MBAR2 + 0x47c));
    r = sdh_init();
    if (r == 0) {
        sd.sdhc = sdh.sdhc;
        sd.sectors = sdh.sectors;
        memcpy(sd.name, sdh.cid + 3, 5);
        sd.name[5] = 0;
        sd.mid = sdh.cid[0];
        sd.present = 1;
        sd.own = sd.own_write = 1;
        klog("SD: %s %u sect", sd.name, (unsigned)sd.sectors);
        sdh_enable_hs();
    }
    unlock();
    return r;
}

void sd_release(void)
{
    lock();
    sd.present = 0;
    sdh_release();
    unlock();
}

/* leaving the kernel: never blocks for good (1 s at most for a card user
 * that still holds the lock), card back to idle (sdh_to_idle) */
void sd_leave(void)
{
    int got = mtx && xSemaphoreTake(mtx, pdMS_TO_TICKS(1000)) == pdTRUE;
    sd.present = 0;
    sdh_to_idle();
    if (got) unlock();
}

int sd_read(uint32_t lba, uint32_t n, uint8_t *buf)
{
    int r;
    if (!sd.present)
        return -1;
    if (lba >= sd.sectors || n > sd.sectors - lba)
        return -2;
    lock();
    r = sdh_read(lba, n, buf);
    unlock();
    if (r == 0)
        n_reads += n;
    return r;
}

/* like sd_read, the 16-bit halves of every word byte-swapped by the
 * receive loop (little-endian int16 samples straight into CPU order) */
int sd_read_le16(uint32_t lba, uint32_t n, uint8_t *buf)
{
    int r;
    if (!sd.present)
        return -1;
    if (lba >= sd.sectors || n > sd.sectors - lba || ((uintptr_t)buf & 3))
        return -2;
    lock();
    sdh_set_swap(1);
    r = sdh_read(lba, n, buf);
    sdh_set_swap(0);
    unlock();
    if (r == 0)
        n_reads += n;
    return r;
}

int sd_write(uint32_t lba, uint32_t n, const uint8_t *buf)
{
    int r;
    if (!sd.present)
        return -1;
    if (lba < wr_lo || lba >= wr_hi || n > wr_hi - lba || lba == 0) {
        klog("SD: escritura %u+%u fuera de FAT: NO", lba, n);
        return -2;
    }
    lock();
    r = sdh_write(lba, n, buf);
    unlock();
    if (r == 0)
        n_writes += n;
    return r;
}

/* ---- speed test helpers (sys.c "Prueba velocidad SD") ---- */
void sd_set_mode(int multi, int div, int rxfall)
{
    lock();
    sdh_set_mode(multi, div, rxfall);
    unlock();
}

int sd_high_speed(void)
{
    int r;
    lock();
    r = sdh_high_speed();
    unlock();
    return r;
}

/* full re-initialisation (CMD0 ...): default speed, boot clock and mode */
int sd_reinit(void)
{
    int r;
    lock();
    r = sdh_init();
    if (r == 0) sdh_enable_hs();
    unlock();
    return r;
}

/* diagnostics, with the card lock */
int sd_probe_nodata(uint32_t lba, uint32_t ms, uint32_t *drained)
{
    int r;
    lock();
    r = sdh_probe_nodata(lba, ms, drained);
    unlock();
    return r;
}
