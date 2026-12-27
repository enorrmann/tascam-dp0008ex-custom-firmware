/*
 * System layer (see sys.h): boot checklist, application task, POWER hold,
 * and the system menu with the kernel's own screens.
 */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "sys.h"
#include "dsplib.h"
#include "uikit.h"
#include "mempool.h"
#include "audio.h"
#include "dsp.h"
#include "FreeRTOS.h"
#include "task.h"
#include "ff.h"

/* Test and diagnostic screens (audio test + capture, SD speed / write
 * tests, pots, panel keys, SD DMA probe, DSP probe) and the measurements
 * on the Status screen: only in a test build (make TEST=1 -> DM_TEST). */
#ifdef DM_TEST
#define SYS_TEST_MENU 1
#else
#define SYS_TEST_MENU 0
#endif
#if defined(DM_NOLOG) || defined(SYS_NO_AUDIO)     /* (the launcher keeps its log to itself: launcher/README.md) */
#define SYS_LOG_MENU 0
#else
#define SYS_LOG_MENU 1
#endif

static const char *appname = "app";
static app_main_fn app_entry;
static int storage_state;               /* 0 none, 1 card ok, 2 mounted */
static volatile uint32_t storage_gen;
static uint32_t power_down_at;
static int power_seen_up;
static int power_asking;

int sys_storage_ok(void)        { return storage_state == 2; }
uint32_t sys_storage_gen(void)  { return storage_gen; }

/* ------------------------------------------------------------------ */
static void (*shutdown_hook)(void);
void sys_set_shutdown_hook(void (*fn)(void)) { shutdown_hook = fn; }

void sys_shutdown(void)
{
    if (usb_active()) {
        usb_off();
        if (fs_mounted()) storage_state = 2;
    }
    if (shutdown_hook && storage_state == 2) {
        gfx_clear();
        gfx_text(30, 28, "Saving...");
        lcd_flush();
        shutdown_hook();                     /* the app saves its work */
    }
    led_set(LED_POWER, LED_FAST);
    gfx_clear();
    gfx_text(30, 28, "Shutting down...");
    lcd_flush();
    klog("apagando");
    audio_stop();
    fs_unmount();
    delay_ms(300);
    hw_power_off();
}

#if SYS_TEST_MENU
static int cap_pending;

static void capture_save(void)
{
    FIL f;
    UINT bw;
    if (f_open(&f, "/CAPTURE.BIN", FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) {
        f_write(&f, cap_out, CAP_N * 4, &bw);
        f_write(&f, cap_in1, CAP_N * 4, &bw);
        f_write(&f, cap_in3, CAP_N * 4, &bw);
        f_close(&f);
        klog("CAPTURE.BIN ok");
    } else {
        klog("CAPTURE.BIN error");
    }
}
#endif

int sys_get_event(struct panel_event *e, uint32_t timeout_ms)
{
#if SYS_TEST_MENU
    if (cap_pending && audio_capture_done() && storage_state == 2) {
        cap_pending = 0;
        capture_save();
        led_set(LED_RECKEY, LED_OFF);
    }
#endif
    uint32_t t0 = uptime_ms();
    for (;;) {
        uint32_t left, el = uptime_ms() - t0;
        audio_input_watch();                  /* (a flag to look at; it never waits) */
        if (el >= timeout_ms && timeout_ms != WAIT_FOREVER)
            return 0;
        left = timeout_ms == WAIT_FOREVER ? 100 : timeout_ms - el;
        if (left > 100) left = 100;           /* keep checking POWER hold */
        if (power_down_at && uptime_ms() - power_down_at > 1500 && !power_asking) {
            int ok;
            power_down_at = 0;
            power_asking = 1;                 /* POWER held: ask first */
            ok = ui_confirm("Power off", "Turn the unit off?", 0);
            power_asking = 0;
            if (ok) sys_shutdown();
            if (timeout_ms != WAIT_FOREVER) return 0;   /* caller redraws */
            continue;
        }
        if (!panel_get(e, pdMS_TO_TICKS(left ? left : 1)))
            continue;
        if (e->code == K_POWER && e->type != EV_JOG) {
            if (e->type == EV_RELEASE) { power_seen_up = 1; power_down_at = 0; }
            if (e->type == EV_PRESS && power_seen_up) power_down_at = uptime_ms() | 1;
            continue;
        }
        return 1;
    }
}

/* ------------------------------------------------------------------ */
static void boot_line(int row, const char *what, const char *res)
{
    gfx_fill(0, row * FONT_H, LCD_W, FONT_H, 0);
    gfx_printf(0, row, "%-9s %.11s", what, res);
    lcd_flush();
}

static void storage_mount(int show)
{
    int r;
    char b[24];
    if (show) boot_line(3, "SD", "...");
    r = sd_init();
    if (r) {
        snprintf(b, sizeof b, "%s %d", sdh.step ? sdh.step : "?", r);
        if (show) boot_line(3, "SD", b);
        storage_state = 0;
        storage_gen++;
        return;
    }
    storage_state = 1;
    snprintf(b, sizeof b, "%s %uMB", sd.name, (unsigned)(sd.sectors / 2048));
    if (show) { boot_line(3, "SD", b); boot_line(4, "FAT", "..."); }
    r = fs_mount();
    if (r) {
        if (show) boot_line(4, "FAT", fs_strerror(r));
        storage_gen++;
        return;
    }
    storage_state = 2;
    storage_gen++;
    snprintf(b, sizeof b, "ok @%u", (unsigned)fs_volbase());
    if (show) boot_line(4, "FAT", b);
}

int sys_storage_retry(void)
{
    fs_unmount();
    storage_mount(0);
    return sys_storage_ok();
}

/* ------------------------------------------------------------------ */
/* system screens (modal) */
static void scr_status(void)
{
    struct panel_event e;
    uint32_t free_mb = 0xffffffff;
    for (;;) {
        uint32_t t = uptime_ms() / 1000;
        gfx_clear();
        ui_title("Status");
        gfx_printf(0, 1, "Uptime %u:%02u:%02u", t / 3600, t / 60 % 60, t % 60);
        gfx_printf(0, 2, "Heap %uK Pool %u/%uK", (unsigned)(xPortGetFreeHeapSize() / 1024),
                   (unsigned)(pool_free_bytes() / 1024), (unsigned)(pool_size() / 1024));
        if (sd.present)
            gfx_printf(0, 3, "SD %s %uMB", sd.name, (unsigned)(sd.sectors / 2048));
        else
            gfx_printf(0, 3, "SD: not detected");
        if (storage_state == 2)
            gfx_printf(0, 4, free_mb != 0xffffffff ? "FAT ok, free %uMB" : "FAT ok (F3: free)",
                       (unsigned)free_mb);
        else
            gfx_printf(0, 4, "FAT: not mounted");
#if SYS_TEST_MENU                         /* measurements: test build only */
        gfx_printf(0, 5, "Audio %s %uHz %u%%", audio_backend(), (unsigned)audio_rate(),
                   (unsigned)audio_load_pct());
#else
        gfx_printf(0, 5, "Audio %s %uHz", audio_backend(), (unsigned)audio_rate());
#endif
        gfx_softkeys("BACK", "", "FREE", "");
        lcd_flush();
        if (!sys_get_event(&e, 300))
            continue;
        if (ui_pressed(&e, K_F1) || ui_pressed(&e, K_HOME) || ui_pressed(&e, K_MENU))
            return;
        if (ui_pressed(&e, K_F3) && storage_state == 2) {
            DWORD nclst;
            FATFS *fs;
            ui_title("Calculating...");
            lcd_flush();
            if (f_getfree("", &nclst, &fs) == FR_OK)
                free_mb = (uint32_t)nclst * fs->csize / 2048;
        }
    }
}

/* Read speed of the card through FatFs: biggest file found in the root of
 * the given folder list, up to 4 MB, in 8 KB reads (the stream chunk). */
#if SYS_TEST_MENU
/*
 * "Prueba velocidad SD": raw reads of the same 2 MB of the FAT volume in
 * several read set-ups, each compared (checksum) with set-up A:
 *   A  CMD17 per block, 11.65 MHz  (the 0.61 set-up, reference)
 *   B  CMD18,           11.65 MHz
 *   C  CMD18,           17.5 MHz   (normal read set-up since 0.63)
 *   D  CMD18 + high speed (CMD6), 35 MHz, sample on the falling edge
 *   E  same, sample on the rising edge
 * Speed with 64 KB requests and with 8 KB requests (what FatFs asks for a
 * long f_read).  Afterwards the card is re-initialised to the boot
 * set-up, whatever happened.  Every line goes to the log, including the
 * CMD6 query/switch status (high-speed support).
 */
static uint32_t sdt_sum(uint32_t c, const uint8_t *p, uint32_t n)
{
    const uint32_t *w = (const uint32_t *)p;
    uint32_t i;
    for (i = 0; i < n / 4; i++)
        c = ((c << 5) | (c >> 27)) ^ w[i];
    return c;
}

/* KB/s reading 'total' bytes from lba in requests of 'req' sectors */
static int sdt_run(uint32_t lba, uint32_t total, uint32_t req, uint8_t *buf, uint32_t *kbs, uint32_t *sum)
{
    uint32_t done = 0, t0 = cpu_us(), c = 0, us;
    while (done < total) {
        int r = sd_read(lba + done / 512, req, buf);
        if (r) return r;
        c = sdt_sum(c, buf, req * 512);
        done += req * 512;
    }
    us = cpu_us() - t0;
    /* KB/s = (total / 1024) / (us / 1e6), without 64-bit math (no libgcc) */
    *kbs = us >= 1000 ? (total / 1024) * 1000 / (us / 1000) : 0;
    *sum = c;
    return 0;
}

/*
 * WAV read comparison (F4 in the speed test): the same audio data of the
 * largest WAV under /DRUMS/SAMPLES (up to 2 MB) read four ways:
 *   1  f_read 8 KB from the data chunk start (unaligned, like the stream
 *      service does today: partial sectors go through FatFs's window)
 *   2  f_read 8 KB from the data start rounded down to a sector
 *   3  f_read 32 KB (one cluster) from the same aligned offset
 *   4  raw: extent map from FatFs fast seek (CLMT), then sd_read of the
 *      file's own sectors in 64 KB requests, across clusters
 * 2..4 read the same bytes and must have the same checksum.
 */
static uint32_t wav_best_size;
static char wav_best[128];

static void wav_find(char *path, size_t cap, int depth)
{
    DIR d;
    FILINFO fi;
    size_t l = strlen(path);
    if (depth > 3 || f_opendir(&d, path) != FR_OK) return;
    while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        size_t n = strlen(fi.fname);
        if (fi.fname[0] == '.' || l + 1 + n + 1 > cap) continue;
        path[l] = '/';
        memcpy(path + l + 1, fi.fname, n + 1);
        if (fi.fattrib & AM_DIR)
            wav_find(path, cap, depth + 1);
        else if (n > 4 && (!strcmp(fi.fname + n - 4, ".wav") || !strcmp(fi.fname + n - 4, ".WAV")) &&
                 fi.fsize > wav_best_size)
            { wav_best_size = (uint32_t)fi.fsize; strcpy(wav_best, path); }
        path[l] = 0;
    }
    f_closedir(&d);
}

/* byte offset of the "data" chunk payload, 0 if not a RIFF/WAVE */
static uint32_t wav_data_off(FIL *f, uint8_t *b)
{
    UINT br;
    uint32_t off = 12;
    if (f_lseek(f, 0) || f_read(f, b, 12, &br) || br != 12 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4))
        return 0;
    while (off < (1UL << 20)) {
        uint32_t len;
        if (f_lseek(f, off) || f_read(f, b, 8, &br) || br != 8) return 0;
        len = b[4] | b[5] << 8 | b[6] << 16 | (uint32_t)b[7] << 24;
        if (!memcmp(b, "data", 4)) return off + 8;
        off += 8 + len + (len & 1);
    }
    return 0;
}

static int wav_fatfs(FIL *f, uint32_t off, uint32_t total, uint32_t req, uint8_t *buf, uint32_t *kbs, uint32_t *sum)
{
    uint32_t done = 0, t0, us, c = 0;
    UINT br;
    if (f_lseek(f, off)) return -1;
    t0 = cpu_us();
    while (done < total) {
        if (f_read(f, buf, req, &br) || br != req) return -2;
        c = sdt_sum(c, buf, req);
        done += req;
    }
    us = cpu_us() - t0;
    *kbs = us >= 1000 ? (total / 1024) * 1000 / (us / 1000) : 0;
    *sum = c;
    return 0;
}

/* raw: walk the CLMT (pairs: clusters in the run, first cluster) */
static int wav_raw(FATFS *fs, const DWORD *tbl, uint32_t off, uint32_t total, uint8_t *buf,
                   uint32_t *kbs, uint32_t *sum)
{
    const uint32_t req = 128;                  /* sectors per request: 64 KB */
    uint32_t skip = off / 512, left = total / 512, t0 = cpu_us(), us, c = 0;
    const DWORD *t = tbl + 1;
    while (left && t[0]) {
        uint32_t ns = t[0] * fs->csize, lba = fs->database + (t[1] - 2) * fs->csize;
        t += 2;
        if (skip >= ns) { skip -= ns; continue; }
        lba += skip; ns -= skip; skip = 0;
        while (ns && left) {
            uint32_t n = ns < req ? ns : req;
            if (n > left) n = left;
            if (sd_read(lba, n, buf)) return -3;
            c = sdt_sum(c, buf, n * 512);
            lba += n; ns -= n; left -= n;
        }
    }
    us = cpu_us() - t0;
    if (left) return -4;
    *kbs = us >= 1000 ? (total / 1024) * 1000 / (us / 1000) : 0;
    *sum = c;
    return 0;
}

static void wav_test(char line[5][24])
{
    static DWORD clmt[64];
    char path[128] = "/DRUMS/SAMPLES";
    uint32_t doff, aoff, total, k[4] = { 0 }, sm[4] = { 0 }, i;
    int r[4];
    FIL f;
    uint8_t *buf;

    for (i = 0; i < 5; i++) line[i][0] = 0;
    wav_best_size = 0;
    wav_best[0] = 0;
    wav_find(path, sizeof path, 0);
    if (wav_best_size < (1UL << 20)) { snprintf(line[0], 24, "No WAV > 1 MB"); return; }
    buf = pvPortMalloc(65536);
    if (!buf) { snprintf(line[0], 24, "Out of memory"); return; }
    if (f_open(&f, wav_best, FA_READ)) { vPortFree(buf); snprintf(line[0], 24, "Cannot open WAV"); return; }
    doff = wav_data_off(&f, buf);
    aoff = doff & ~511UL;
    total = wav_best_size - doff;
    if (total > (2UL << 20)) total = 2UL << 20;
    total &= ~65535UL;                         /* whole 64 KB requests */
    {
        const char *nm = strrchr(wav_best, '/');
        klog("WAV %.24s", nm ? nm + 1 : wav_best);
        klog("WAV datos @%u, %uK", (unsigned)doff, (unsigned)(total / 1024));
    }
    gfx_clear(); ui_title("SD WAV test"); gfx_printf(0, 2, "reading 4 ways..."); lcd_flush();
    r[0] = doff ? wav_fatfs(&f, doff, total, 8192, buf, &k[0], &sm[0]) : -5;
    r[1] = doff ? wav_fatfs(&f, aoff, total, 8192, buf, &k[1], &sm[1]) : -5;
    r[2] = doff ? wav_fatfs(&f, aoff, total, 32768, buf, &k[2], &sm[2]) : -5;
    f.cltbl = clmt;
    clmt[0] = sizeof clmt / sizeof clmt[0];
    r[3] = !doff ? -5 : f_lseek(&f, CREATE_LINKMAP) ? -6 :
           wav_raw(f.obj.fs, clmt, aoff, total, buf, &k[3], &sm[3]);
    klog("WAV tramos %u", (unsigned)((clmt[0] - 1) / 2));
    f_close(&f);
    vPortFree(buf);
    {
        static const char *const nm[4] = { "FAT desal 8K", "FAT alin 8K", "FAT alin 32K", "raw tramos" };
        for (i = 0; i < 4; i++) {
            const char *v = i == 0 ? "" : (r[i] || r[1] || sm[i] != sm[1]) ? " MAL" : " ok";
            if (r[i]) snprintf(line[i], 24, "%u error %d", (unsigned)(i + 1), r[i]);
            else snprintf(line[i], 24, "%u %4u%s", (unsigned)(i + 1), (unsigned)k[i], v);
            klog("WAV %u %s: %u KB/s%s err %d", (unsigned)(i + 1), nm[i], (unsigned)k[i], v, r[i]);
        }
        snprintf(line[4], 24, "1desal 2alin 3:32K 4raw");
    }
}

static int wt_pass(uint32_t *buf, uint32_t chunk, uint32_t total, uint32_t *wk, uint32_t *rk,
                   uint32_t *bad, int *step);
static void cpu_mark(void);
static void cpu_log(const char *what);

static void scr_sdtest(void)
{
    static const struct { char id; uint8_t multi, div, fall, hs; const char *name; } m[] = {
        { 'A', 0, 2, 1, 0, "17 11.6M" },
        { 'B', 1, 2, 1, 0, "18 11.6M" },
        { 'C', 1, 1, 1, 0, "18 17.5M" },
        { 'D', 1, 0, 1, 1, "HS 35M f" },
        { 'E', 1, 0, 0, 1, "HS 35M r" },
    };
    const uint32_t total = 2UL << 20;
    char line[6][24];
    uint8_t mode_ok[5] = { 0, 0, 0, 0, 0 };
    uint32_t lba, ref64 = 0, ref8 = 0;
    struct panel_event e;
    uint8_t *buf;
    unsigned i;
    int hs = 0, r;

    if (storage_state != 2) { ui_message("SD test", "Card not mounted", 0); return; }
    lba = fs_volbase() + 8192;
    if (lba + total / 512 > sd.sectors) { ui_message("SD test", "Card too small", 0); return; }
    buf = pvPortMalloc(65536);
    if (!buf) { ui_message("SD test", "Out of memory", 0); return; }
    for (i = 0; i < 6; i++) line[i][0] = 0;

    for (i = 0; i < sizeof m / sizeof m[0]; i++) {
        uint32_t k64 = 0, k8 = 0, s64 = 0, s8 = 0;
        int ok;
        gfx_clear();
        ui_title("SD test");
        gfx_printf(0, 2, "Testing %c %s", m[i].id, m[i].name);
        lcd_flush();
        if (m[i].hs && !hs) {
            r = sd_high_speed();
            if (r) {
                snprintf(line[i], sizeof line[i], "%c no HS (%d)", m[i].id, r);
                klog("SD %c %s: sin HS %d", m[i].id, m[i].name, r);
                break;                          /* D and E need high speed */
            }
            hs = 1;
        }
        sd_set_mode(m[i].multi, m[i].div, m[i].fall);
        cpu_mark();
        memset(&sdh_rs, 0, sizeof sdh_rs);
        r = sdt_run(lba, total, 128, buf, &k64, &s64);
        {
            char w[4] = { m[i].id, 0 };
            cpu_log(w);
            klog("rd %c pk%u %u us/pk", m[i].id, (unsigned)sdh_rs.slow,
                 (unsigned)(sdh_rs.slow ? sdh_rs.us_slow / sdh_rs.slow : 0));
        }
        if (!r) r = sdt_run(lba, total / 2, 16, buf, &k8, &s8);
        if (r) {
            snprintf(line[i], sizeof line[i], "%c error %d", m[i].id, r);
            klog("SD %c %s: error %d", m[i].id, m[i].name, r);
            sd_reinit();                        /* clean state for the next one */
            hs = 0;
            continue;
        }
        if (i == 0) { ref64 = s64; ref8 = s8; }
        ok = s64 == ref64 && s8 == ref8;
        mode_ok[i] = (uint8_t)ok;
        snprintf(line[i], sizeof line[i], "%c %4u %4u %s", m[i].id, (unsigned)k64, (unsigned)k8,
                 ok ? "ok" : "BAD");
        klog("SD %c %s: %u/%u KB/s %s", m[i].id, m[i].name, (unsigned)k64, (unsigned)k8,
             ok ? "ok" : "MAL");
    }
    /* Read loop variants (1.00: the simple loop in SRAM capped reads at
     * ~121 us per packet whatever the clock, the generic loop scaled):
     * generic / simple in SRAM / simple in SDRAM, at 35 (HS card),
     * 17.5 and 11.6 MHz; first as the unit runs, then with the audio and
     * the panel paused.  Logged: KB/s and us per packet. */
    {
        static const char *const ln[4] = { "gen", "sram", "sdram", "sramO2" };
        static const uint8_t dv[3] = { 0, 1, 2 };
        uint32_t q, lp, d;
        for (q = 0; q < 2; q++) {
            if (q) { audio_pause(1); panel_suspend(1); }
            for (d = 0; d < 3; d++) {
                if (dv[d] == 0 && !hs) continue;
                for (lp = 0; lp < 4; lp++) {
                    uint32_t k = 0, sm = 0;
                    sdh_set_fast_rx((int)lp);
                    sd_set_mode(1, dv[d], dv[d] == 0 ? m[4].fall : 1);
                    memset(&sdh_rs, 0, sizeof sdh_rs);
                    r = sdt_run(lba, total / 2, 128, buf, &k, &sm);
                    klog("rx %s clk%u %-5s %4u KB/s %u us/pk %s", q ? "quiet" : "busy", (unsigned)dv[d], ln[lp],
                         (unsigned)k, (unsigned)(sdh_rs.slow ? sdh_rs.us_slow / sdh_rs.slow : 0), r ? "ERR" : "ok");
                }
            }
            if (q) { panel_suspend(0); audio_pause(0); }
        }
        sdh_set_fast_rx(3);                     /* back to the default (SRAM -O2) */
        sd_set_mode(1, 1, 1);
    }

    /* High Speed worked for reads: 2 MB through FatFs written at 35 MHz
     * (CMD25), read back with the best HS read mode, compared */
    if (hs) {
        int best = -1;
        for (i = 3; i < 5; i++)
            if (mode_ok[i]) best = (int)i;
        if (best >= 0) {
            uint32_t wk = 0, rk = 0, bad = 0xffffffffUL;
            int step = 0;
            sd_set_mode(1, 0, m[best].fall);
            sdh_set_wdiv(0);
            r = wt_pass((uint32_t *)buf, 32768, total, &wk, &rk, &bad, &step);
            snprintf(line[5], sizeof line[5], "HSw %4u r%4u %s", (unsigned)wk, (unsigned)rk,
                     r ? "ERR" : bad == 0xffffffffUL ? "ok" : "BAD");
            klog("SD HS wr 35M %c: W%u R%u", m[best].id, (unsigned)wk, (unsigned)rk);
            klog(" HS wr r%d step%d %s", r, step, bad == 0xffffffffUL ? "ok" : "BAD");
        } else {
            klog("SD HS: no read mode ok, write not tried");
        }
    }
    vPortFree(buf);
    r = sd_reinit();
    sdh_write_defaults();                       /* an HS write error must not leave CMD25 off */
    klog("SD: back to boot mode %d", r);
    fs_log_append("/KERNEL.LOG");

    {
        int wav = 0;
        for (;;) {
            gfx_clear();
            ui_title(wav ? "WAV KB/s" : "SD KB/s 64K 8K");
            for (i = 0; i < (wav ? 5u : 6u); i++)
                gfx_printf(0, 1 + i, "%.21s", line[i]);
            gfx_softkeys("BACK", "", "", wav ? "" : "WAV");
            lcd_flush();
            if (!sys_get_event(&e, 500))
                continue;
            if (ui_pressed(&e, K_F1) || ui_pressed(&e, K_HOME) || ui_pressed(&e, K_MENU))
                return;
            if (!wav && ui_pressed(&e, K_F4)) {
                wav_test(line);
                fs_log_append("/KERNEL.LOG");          /* results to the card too */
                wav = 1;
            }
        }
    }
}

/*
 * "SD write test": what a real save / copy does, checked end to end.
 * Writes /WTEST.BIN (2 MB in 8 KB, then in 32 KB f_write calls), closes it,
 * reads it back in 8 KB pieces and compares every byte with the pattern
 * (an LCG seeded by the word offset, so nothing has to be kept), deletes
 * it and checks that the free space is back where it was (no lost
 * clusters).  Only through FatFs, so only inside the FAT volume.
 */
static uint32_t wt_word(uint32_t i) { return i * 2654435761u + 0x9e3779b9u; }

static void wt_fill(uint32_t *w, uint32_t first, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) w[i] = wt_word(first + i);
}

/* Per-task CPU time between cpu_mark() and cpu_log() (the scheduler's run-time
 * stats on cpu_us): logs "cpu <what>: name% ..." so a test can show who
 * else used the processor while it ran (ISR time counts for the task it
 * interrupted). */
#define CPU_TASKS 12
static TaskStatus_t cpu_a[CPU_TASKS];
static uint32_t cpu_t0;

static void cpu_mark(void)
{
    uxTaskGetSystemState(cpu_a, CPU_TASKS, NULL);
    cpu_t0 = cpu_us();
}

static void cpu_log(const char *what)
{
    static TaskStatus_t b[CPU_TASKS];
    uint32_t el = cpu_us() - cpu_t0, n, i, j;
    char line[64];
    int p = 0;
    n = uxTaskGetSystemState(b, CPU_TASKS, NULL);
    if (el < 100) el = 100;
    p = snprintf(line, sizeof line, "cpu %s:", what);
    for (i = 0; i < n; i++) {
        uint32_t before = 0, d;
        for (j = 0; j < CPU_TASKS; j++)
            if (cpu_a[j].xHandle == b[i].xHandle) before = cpu_a[j].ulRunTimeCounter;
        d = b[i].ulRunTimeCounter - before;
        if (d * 100 / el == 0) continue;
        if (p > 28) { klog("%s", line); p = snprintf(line, sizeof line, " "); }
        p += snprintf(line + p, sizeof line - (size_t)p, " %.5s%u", b[i].pcTaskName,
                      (unsigned)(d / (el / 100)));
    }
    klog("%s", line);
}

/* one pass: write /WTEST.BIN in `chunk` pieces, read it back and compare,
 * delete it.  KB/s in *wk / *rk, first bad byte in *bad, failing step in
 * *step; returns the FatFs result */
static int wt_pass(uint32_t *buf, uint32_t chunk, uint32_t total, uint32_t *wk, uint32_t *rk,
                   uint32_t *bad, int *step)
{
    FIL f;
    UINT n;
    uint32_t done, t0, us, i;
    int fr;
    char what[24];

    *step = 1;
    snprintf(what, sizeof what, "writing %uK...", (unsigned)(chunk / 1024));
    ui_progress("SD write", what, 0, total);
    fr = f_open(&f, "/WTEST.BIN", FA_WRITE | FA_CREATE_ALWAYS);
    t0 = cpu_us();
    for (done = 0; fr == FR_OK && done < total; done += chunk) {
        wt_fill(buf, done / 4, chunk / 4);
        fr = f_write(&f, buf, chunk, &n);
        if (fr == FR_OK && n != chunk) fr = FR_DENIED;            /* disk full */
        if ((done & 0x3ffff) == 0) ui_progress("SD write", what, done, total);
    }
    if (fr == FR_OK) fr = f_close(&f); else f_close(&f);
    us = cpu_us() - t0;
    if (fr == FR_OK) *wk = us >= 1000 ? (total / 1024) * 1000 / (us / 1000) : 0;

    if (fr == FR_OK) {
        *step = 2;
        snprintf(what, sizeof what, "verifying %uK...", (unsigned)(chunk / 1024));
        ui_progress("SD write", what, 0, total);
        fr = f_open(&f, "/WTEST.BIN", FA_READ);
        t0 = cpu_us();
        for (done = 0; fr == FR_OK && done < total; done += chunk) {
            fr = f_read(&f, buf, chunk, &n);
            if (fr == FR_OK && n != chunk) fr = FR_INT_ERR;       /* short file */
            for (i = 0; fr == FR_OK && i < chunk / 4 && *bad == 0xffffffffUL; i++)
                if (buf[i] != wt_word(done / 4 + i))
                    *bad = done + 4 * i;
            if ((done & 0x3ffff) == 0) ui_progress("SD write", what, done, total);
        }
        us = cpu_us() - t0;
        f_close(&f);
        if (fr == FR_OK) *rk = us >= 1000 ? (total / 1024) * 1000 / (us / 1000) : 0;
    }
    {
        int fu = f_unlink("/WTEST.BIN");
        if (fr == FR_OK && fu != FR_OK) { fr = fu; *step = 3; }
    }
    return fr;
}

/* Three passes: 8 KB pieces (like saving a kit / pattern), 32 KB pieces
 * (like copying a sample into a project), and 32 KB again without the
 * ACMD23 pre-erase, to see what it gives.  Each pass logs where the write
 * time goes (sdh_ws): pre = ACMD23, cmd = CMD25, dat = data out, crc = CRC
 * status, bsy = card busy after each block, stp = CMD12 + busy. */
static void scr_wrtest(void)
{
    const uint32_t total = 2UL << 20;
    static const uint32_t chunks[5] = { 8192, 32768, 32768, 32768, 32768 };
    static const char *const name[5] = { "8K", "32K", "32K", "32K", "32K" };
    char l[6][24];
    FATFS *fs;
    DWORD free0 = 0, free1 = 0;
    uint32_t *buf, bad = 0xffffffffUL, wk[5] = { 0 }, rk[5] = { 0 }, i;
    int fr = FR_OK, step = 0, k, mode[5] = { 0 }, pre;
    struct sdh_wstat ws[5];
    struct panel_event e;

    if (storage_state != 2) { ui_message("SD write", "Card not mounted", 0); return; }
    for (i = 0; i < 6; i++) l[i][0] = 0;
    memset(ws, 0, sizeof ws);
    /* room for 4x the test file, in clusters (no 64-bit math) */
    if (f_getfree("", &free0, &fs) != FR_OK || free0 < 4 * total / ((uint32_t)fs->csize * 512)) {
        ui_message("SD write", "Not enough free space", 0);
        return;
    }
    buf = pvPortMalloc(chunks[1]);
    if (!buf) { ui_message("SD write", "Out of memory", 0); return; }
    pre = sdh_set_preerase(1);
    for (k = 0; k < 5 && fr == FR_OK; k++) {
        if (k == 2) sdh_set_preerase(0);
        if (k == 3) { sdh_set_preerase(1); sdh_set_tx_loop(2); }   /* send loop in SDRAM */
        if (k == 4) sdh_set_tx_loop(3);                            /* SRAM built -O2 */
        memset(&sdh_ws, 0, sizeof sdh_ws);
        cpu_mark();
        fr = wt_pass(buf, chunks[k], total, &wk[k], &rk[k], &bad, &step);
        cpu_log(name[k]);
        ws[k] = sdh_ws;
        mode[k] = sdh_write_multi_on();
    }
    sdh_set_tx_loop(3);                         /* back to the default (SRAM -O2) */
    sdh_set_preerase(pre && mode[1] == 2);     /* keep ACMD23 only if it worked */
    vPortFree(buf);
    f_getfree("", &free1, &fs);

    if (fr != FR_OK) {
        snprintf(l[0], sizeof l[0], "ERROR %s step %d", name[k - 1], step);
        snprintf(l[1], sizeof l[1], "%.20s", fs_strerror(fr));
        klog("SD write: error %s step %d %s", name[k - 1], step, fs_strerror(fr));
    } else {
        for (k = 0; k < 5; k++) {
            char m = mode[k] == 2 ? 'P' : mode[k] ? 'M' : 'S';
            if (k == 3) m = 'D';                        /* P with the send loop in SDRAM */
            if (k == 4) m = 'O';                        /* P with the SRAM loop built -O2 */
            snprintf(l[k], sizeof l[k], "%-3s W%4u R%4u %c", name[k], (unsigned)wk[k], (unsigned)rk[k], m);
            klog("SDw %s%c W%u R%u n%u b%u", name[k], m, (unsigned)wk[k], (unsigned)rk[k],
                 (unsigned)ws[k].cmds, (unsigned)ws[k].blocks);
            klog(" ms pre%u cmd%u dat%u crc%u", (unsigned)(ws[k].us_pre / 1000), (unsigned)(ws[k].us_cmd / 1000),
                 (unsigned)(ws[k].us_data / 1000), (unsigned)(ws[k].us_crc / 1000));
            klog(" ms bsy%u max%u stp%u", (unsigned)(ws[k].us_busy / 1000), (unsigned)(ws[k].busy_max / 1000),
                 (unsigned)(ws[k].us_stop / 1000));
        }
        snprintf(l[5], sizeof l[5], "Data %s Free %s", bad == 0xffffffffUL ? "ok" : "BAD",
                 free1 == free0 ? "ok" : "BAD");
        klog("SD verify %s %u, free %s", bad == 0xffffffffUL ? "ok" : "BAD", (unsigned)bad,
             free1 == free0 ? "ok" : "DIFFERENT");
    }
    fs_log_append("/KERNEL.LOG");
    for (;;) {
        gfx_clear();
        ui_title("SD write test");
        for (i = 0; i < 6; i++)
            gfx_printf(0, 1 + i, "%s", l[i]);
        gfx_softkeys("BACK", "", "", "");
        lcd_flush();
        if (sys_get_event(&e, 500) &&
            (ui_pressed(&e, K_F1) || ui_pressed(&e, K_HOME) || ui_pressed(&e, K_MENU)))
            return;
    }
}

/*
 * "SD DMA probe" (diagnostic).  The MCF5249 manual lists no DMA request
 * for the flash media interface (Tables 14-9..14-12: audio, UART only;
 * the 5253 manual's chapter 13 says "use a DMA channel on
 * FLASHMEDIADATA1" but its routing table has none either).  Try every
 * undocumented DMAROUTE value on channel 2: one block read where the CPU
 * leaves DATA1 alone and DMA2 (peripheral request, one long per request,
 * source = DATA1, destination = memory) has to take the 130 words.
 * Logged per value: probe result (0 = the packet ended by itself), BCR
 * left, DSR, words the CPU had to drain, data equal to a normal read.
 * Then the access-time bench (sdh_bench).  All to /KERNEL.LOG.
 */
#define D2_SAR  REG32(MBAR + 0x380)
#define D2_DAR  REG32(MBAR + 0x384)
#define D2_DCR  REG32(MBAR + 0x388)
#define D2_BCR16 REG16(MBAR + 0x38c)
#define D2_BCR32 REG32(MBAR + 0x38c)
#define D2_DSR  REG8 (MBAR + 0x390)
#define DMAROUTE REG32(MBAR2 + 0x188)

static void scr_dmaprobe(void)
{
    static const uint8_t vals[] = {
        0xff,                                   /* control: DMA off */
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
        0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x8b, 0x8c, 0x8d, 0x8e, 0x8f,
    };
    uint8_t *ref, *buf;
    uint32_t lba, route, i, hits = 0;
    int b24 = MPARK & 1;
    struct panel_event e;
    char l[3][24];

    if (storage_state != 2) { ui_message("SD DMA probe", "Card not mounted", 0); return; }
    ref = pvPortMalloc(1024);
    buf = pvPortMalloc(1024);
    if (!ref || !buf) { vPortFree(ref); vPortFree(buf); ui_message("SD DMA probe", "Out of memory", 0); return; }
    lba = fs_volbase() + 8192;
    klog("dmaprobe: MPARK %02x DMAROUTE %08x", (unsigned)MPARK, (unsigned)DMAROUTE);
    if (sd_read(lba, 1, ref)) { klog("dmaprobe: ref read failed"); goto out; }
    route = DMAROUTE;
    for (i = 0; i < sizeof vals; i++) {
        uint32_t drained = 0, left, eq = 0, k;
        uint8_t dsr;
        int r;
        ui_progress("SD DMA probe", "trying...", i, sizeof vals);
        memset(buf, 0xa5, 1024);
        D2_DCR = 0;
        D2_DSR = 1;                             /* DONE: clear status */
        D2_SAR = MBAR2 + 0x46c;                 /* FLASHMEDIADATA1, no increment */
        D2_DAR = (uint32_t)buf;
        if (b24) D2_BCR32 = 520; else D2_BCR16 = 520;   /* 128 data + 2 CRC words */
        if (vals[i] != 0xff) {
            DMAROUTE = (route & ~0x00ff0000UL) | (uint32_t)vals[i] << 16;
            D2_DCR = 0x60080000UL;              /* EEXT, CS, long, DINC */
        }
        r = sd_probe_nodata(lba, 30, &drained);
        left = b24 ? (D2_BCR32 & 0xffffff) : D2_BCR16;
        dsr = D2_DSR;
        D2_DCR = 0;
        D2_DSR = 1;
        DMAROUTE = route;
        for (k = 0; k < 128; k++)
            eq += ((uint32_t *)buf)[k] == ((uint32_t *)ref)[k];
        if (vals[i] != 0xff && eq == 128) hits++;
        klog("dma %02x: r%d left%u dsr%02x dr%u eq%u", vals[i], r, (unsigned)left, dsr,
             (unsigned)drained, (unsigned)eq);
        sd_reinit();
    }
    sdh_write_defaults();
    klog("dmaprobe: %u value(s) with equal data", (unsigned)hits);
    ui_progress("SD DMA probe", "access bench...", 1, 1);
    sdh_bench();
    sd_reinit();                                /* the bench read DATA1 by hand */
    sdh_write_defaults();
out:
    vPortFree(ref);
    vPortFree(buf);
    fs_log_append("/KERNEL.LOG");
    snprintf(l[0], sizeof l[0], "DMA hits: %u", (unsigned)hits);
    snprintf(l[1], sizeof l[1], "Details in");
    snprintf(l[2], sizeof l[2], "/KERNEL.LOG");
    for (;;) {
        gfx_clear();
        ui_title("SD DMA probe");
        for (i = 0; i < 3; i++) gfx_printf(0, 2 + i, "%s", l[i]);
        gfx_softkeys("BACK", "", "", "");
        lcd_flush();
        if (sys_get_event(&e, 500) &&
            (ui_pressed(&e, K_F1) || ui_pressed(&e, K_HOME) || ui_pressed(&e, K_MENU)))
            return;
    }
}

#endif /* SYS_TEST_MENU */

/* Modo USB: the card goes to the PC on entry and comes back on exit
 * (F1 / F4 / HOME / MENU), with no confirmation steps. */
static void scr_usb(void)
{
    struct panel_event e;
    int result;
    audio_stop();
    usb_on();
    storage_state = 0;
    storage_gen++;
    klog("USB: tarjeta a la PC");
    for (;;) {
        gfx_clear();
        ui_title("USB mode");
        gfx_printf(0, 1, "The card is on");
        gfx_printf(0, 2, "the PC (FAT part).");
        gfx_printf(0, 4, "Eject it on the PC");
        gfx_printf(0, 5, "before leaving.");
        gfx_printf(0, 6, "Cable: %s", usb_cable() ? "connected" : "NO");
        gfx_softkeys("EXIT", "", "", "EXIT");
        lcd_flush();
        if (!sys_get_event(&e, 300))
            continue;
        if (ui_pressed(&e, K_F1) || ui_pressed(&e, K_F4) || ui_pressed(&e, K_HOME) ||
            ui_pressed(&e, K_MENU))
            break;
    }
    ui_title("Returning...");
    lcd_flush();
    result = usb_off();
    storage_state = result ? (sd.present ? 1 : 0) : 2;
    storage_gen++;
    klog("USB: vuelta %d", result);
}

void sys_usb_mode(void) { scr_usb(); }

#if SYS_LOG_MENU
static void scr_log(void)
{
    struct panel_event e;
    int top = -1, d;
    char msg[TEXT_COLS + 1] = "";
    for (;;) {
        int n = klog_count(), i, t = top;
        if (t < 0 || t > n - 3) t = n - 3;
        if (t < 0) t = 0;
        gfx_clear();
        ui_title(msg[0] ? msg : "Log");
        for (i = 0; i < 3 && t + i < n; i++) {
            const char *l = klog_line(t + i);
            gfx_printf(0, 1 + 2 * i, "%.21s", l);
            if (strlen(l) > TEXT_COLS)
                gfx_printf(1, 2 + 2 * i, "%.20s", l + TEXT_COLS);
        }
        gfx_softkeys("BACK", "", "", "SAVE");
        lcd_flush();
        if (!sys_get_event(&e, 500))
            continue;
        if ((d = ui_nav_delta(&e))) {
            if (top < 0) top = n - 3;
            top += d;
            if (top < 0) top = 0;
            if (top >= n - 3) top = -1;
        }
        if (ui_pressed(&e, K_F1) || ui_pressed(&e, K_HOME) || ui_pressed(&e, K_MENU))
            return;
        if (ui_pressed(&e, K_F4)) {
            int fr = fs_log_append("/KERNEL.LOG");
            klog("guardar KERNEL.LOG: %s", fs_strerror(fr));
            snprintf(msg, sizeof msg, "KERNEL.LOG: %s", fs_strerror(fr));
        }
    }
}
#endif

#if SYS_TEST_MENU
static void scr_pots(void)
{
    struct panel_event e;
    int r;
    for (;;) {
        gfx_clear();
        gfx_printf(0, 0, "P VOL PAN REV");
        for (r = 0; r < 7; r++)
            gfx_printf(0, r + 1, "%d %3d %3d %3d", r + 1, panel_pot(r, POT_VOL),
                       panel_pot(r, POT_PAN), panel_pot(r, POT_REV));
        gfx_printf(15, 0, "MASTER");
        gfx_printf(16, 1, "%3d", panel_master());
        gfx_printf(15, 3, "track8");
        gfx_printf(14, 4, "V %3d", panel_pot(7, POT_VOL));
        gfx_printf(14, 5, "P %3d", panel_pot(7, POT_PAN));
        gfx_printf(14, 6, "R %3d", panel_pot(7, POT_REV));
        gfx_softkeys("BACK", "", "", "");
        lcd_flush();
        if (sys_get_event(&e, 100) &&
            (ui_pressed(&e, K_F1) || ui_pressed(&e, K_HOME) || ui_pressed(&e, K_MENU)))
            return;
    }
}

/* Key test: every key shows its code and stock name (and is logged), its
 * LED (if any) lights while held.  HOME twice in a row leaves. */
static void scr_keys(void)
{
    static char hist[6][TEXT_COLS + 1];
    struct panel_event e;
    int n = 0, i, home = 0;
    for (i = 0; i < 6; i++) hist[i][0] = 0;
    klog("teclas: prueba de panel");
    for (;;) {
        gfx_clear();
        ui_title("Panel: keys");
        for (i = 0; i < 6; i++) gfx_printf(0, i + 1, "%s", hist[(n + i) % 6]);
        gfx_printf(0, 7, "HOME x2: exit+log");
        lcd_flush();
        if (!sys_get_event(&e, 200))
            continue;
        if (e.type == EV_JOG) {
            snprintf(hist[n % 6], TEXT_COLS + 1, "JOG %+d  total %ld", e.value, (long)panel_jog_total());
        } else {
            const char *ty = e.type == EV_PRESS ? "on" : e.type == EV_RELEASE ? "off" : "rep";
            int led = key_led(e.code);
            snprintf(hist[n % 6], TEXT_COLS + 1, "0x%02x %-8s %s", e.code, key_name(e.code), ty);
            if (e.type == EV_PRESS)
                klog("tecla 0x%02x %s", e.code, key_name(e.code));
            if (led >= 0 && led != LED_POWER && e.type != EV_REPEAT)
                led_set(led, e.type == EV_RELEASE ? LED_OFF : LED_ON);
            if (e.type == EV_PRESS) {
                if (e.code == K_HOME && home) {
                    if (storage_state == 2) fs_log_append("/KERNEL.LOG");
                    return;
                }
                home = e.code == K_HOME;
            }
        }
        if (e.type != EV_REPEAT) n++;
    }
}

#endif

static void (*pad_handler)(const struct panel_event *e);
void sys_set_pad_handler(void (*fn)(const struct panel_event *e)) { pad_handler = fn; }

#if SYS_TEST_MENU
static void scr_audio(void)
{
    struct panel_event e;
    for (;;) {
        gfx_clear();
        ui_title("Audio test");
        gfx_printf(0, 1, "Output: %s", audio_backend());
        gfx_printf(0, 2, "DSP: %s lat %u", dsp.started ? "ok" : "NO", (unsigned)dsp_heartbeats());
        gfx_printf(0, 3, " %u%u %u%u %u%u e%d c%d%d%d b%d%d", dsp.ack[0], dsp.ok[0], dsp.ack[1], dsp.ok[1],
                   dsp.ack[2], dsp.ok[2], dsp.err, dsp.cmd[0], dsp.cmd[1], dsp.cmd[2], dsp.byp[0], dsp.byp[1]);
        {
            static uint32_t last_err, last_t, rate;
            if (uptime_ms() - last_t >= 1000) {
                rate = audio_txerr - last_err;
                last_err = audio_txerr;
                last_t = uptime_ms();
            }
            gfx_printf(0, 4, "DMA %u/%u err %u/s", (unsigned)audio_irqs, (unsigned)audio_in_irqs, (unsigned)rate);
        }
        /* peaks of what comes back, top 16 bits of the 32-bit word */
        gfx_printf(0, 5, "Und %u DMAerr %u", (unsigned)audio_underruns, (unsigned)audio_dmaerr);
        gfx_printf(0, 6, "DSP %04x %04x", (unsigned)(audio_in_peak[2] >> 16), (unsigned)(audio_in_peak[3] >> 16));
        {
            static uint32_t last_log;
            if (uptime_ms() - last_log > 1000) {
                last_log = uptime_ms();
                klog("dsp ret %x %x", (unsigned)audio_in_peak[2], (unsigned)audio_in_peak[3]);
                {
                    extern volatile uint32_t spurious_count;
                    klog("espurias %u", (unsigned)spurious_count);
                }
                klog("dsp lat %u fifo %u und %u", (unsigned)dsp_heartbeats(),
                     (unsigned)audio_txerr, (unsigned)audio_underruns);
                klog("dma %u/%u e%u k%u ovl%u", (unsigned)audio_irqs, (unsigned)audio_in_irqs,
                     (unsigned)audio_dmaerr, (unsigned)audio_kicks, (unsigned)audio_overloads);
                klog("r64 max %u avg %u n%u ld%u%%",
                     (unsigned)audio_render_max_us,
                     (unsigned)(audio_render_n ? audio_render_sum_us / audio_render_n : 0),
                     (unsigned)audio_render_n, (unsigned)audio_load_pct());
                audio_render_max_us = audio_render_sum_us = audio_render_n = 0;
                klog("ISTAT %08x G %08x S %04x", (unsigned)REG32(MBAR2 + 0x098), (unsigned)GPIO_READ,
                     (unsigned)(GPIO_INT_STAT & 0xffff));
                dsp_poll_rx();
            }
        }
        audio_in_peak[0] = audio_in_peak[1] = audio_in_peak[2] = audio_in_peak[3] = 0;
        gfx_softkeys("BACK", "CAPT", "TRIG", "TONE");
        lcd_flush();
        if (!sys_get_event(&e, 200))
            continue;
        if (e.type != EV_JOG && e.code >= K_REC1 && e.code <= K_REC8) {
            if (pad_handler)
                pad_handler(&e);           /* pads play here too (F3 capture) */
            continue;
        }
        if (ui_pressed(&e, K_F1) || ui_pressed(&e, K_HOME) || ui_pressed(&e, K_MENU)) {
            dsp_log_rx("dsp rx total");
            audio_log_regs("salida");
            fs_log_append("/AUDIO.LOG");
            return;
        }
        if (ui_pressed(&e, K_F2)) {
            /* tone + capture of 8192 frames: written / In1 / In3, saved as
             * \CAPTURE.BIN (3 x 8192 big-endian int32, raw FIFO words) */
            uint32_t t0;
            audio_test_tone(1500);
            delay_ms(300);
            audio_capture_start();
            t0 = uptime_ms();
            while (!audio_capture_done() && uptime_ms() - t0 < 2000)
                delay_ms(10);
            capture_save();
        }
        if (ui_pressed(&e, K_F3)) {
            /* capture whatever sounds next (e.g. a pad), saved when done;
             * the REC key LED blinks while it is armed */
            audio_capture_arm();
            cap_pending = 1;
            led_set(LED_RECKEY, LED_FAST);
            klog("captura armada");
        }
        if (ui_pressed(&e, K_F4) || ui_pressed(&e, K_PLAY)) {
            int32_t mx[4] = { 0, 0, 0, 0 };
            int k;
            uint32_t t0 = uptime_ms();
            audio_test_tone(2000);
            while (uptime_ms() - t0 < 1500) {          /* peaks while the tone plays */
                for (k = 0; k < 4; k++) {
                    if (audio_in_peak[k] > mx[k]) mx[k] = audio_in_peak[k];
                    audio_in_peak[k] = 0;
                }
                delay_ms(20);
            }
            klog("tono: dsp ret %x %x", (unsigned)mx[2], (unsigned)mx[3]);
        }
    }
}

#endif /* SYS_TEST_MENU */

/* Called by hw_reboot_stock at each step of the jump: redraws the
 * "Restarting..." screen without locks.  1.0.8 drew a step digit here and
 * was the first build without logs that restarted; 1.0.0-1.0.7 hung after
 * the jump.  What made the difference was not isolated (timing, QSPI
 * traffic before the jump, the loader's PLL/CS0 steps done first), so the
 * whole 1.0.8 sequence is kept as it was, only without the digits. */
void reboot_mark(int n)
{
    (void)n;
    gfx_clear();
    gfx_text(18, 28, "Restarting...");
    lcd_raw_flush();
}

static void leave_step(int n)
{
    (void)n;
    gfx_clear();
    gfx_text(18, 28, "Restarting...");
    lcd_flush();
}

static void leave_kernel(void)
{
    if (usb_active()) {
        usb_off();
        if (fs_mounted()) storage_state = 2;
    }
    /* the app saves and stops its card users (copies, streams) before the
     * file system goes away under them */
    if (shutdown_hook && storage_state == 2) {
        gfx_clear();
        gfx_text(30, 28, "Saving...");
        lcd_flush();
        shutdown_hook();
    }
    /* same order as sys_shutdown; the screen is redrawn after each step
     * (kept from the 1.0.8 sequence, see reboot_mark) */
    led_set(LED_POWER, LED_FAST);
    leave_step(0);
    klog("reinicio");
    audio_stop();
    leave_step(1);
    fs_unmount();
    leave_step(2);
    sd_leave();
    leave_step(3);
    delay_ms(300);
    leave_step(4);
    qspi_lock(pdMS_TO_TICKS(500));       /* no LED/LCD transfer in flight at the jump */
}


#define APP_ITEMS 4
static void (*app_item_label[APP_ITEMS])(char *, int);
static void (*app_item_fn[APP_ITEMS])(void);
static int app_items;
void sys_add_app_item(void (*label)(char *buf, int n), void (*fn)(void))
{
    if (app_items < APP_ITEMS) {
        app_item_label[app_items] = label;
        app_item_fn[app_items++] = fn;
    }
}

enum { M_APP, M_STATUS, M_AUDIO, M_USB, M_SDTEST, M_WRTEST, M_POTS, M_KEYS, M_LOG, M_DMAPROBE,
       M_DSPPROBE, M_PROGRAMS, M_UPDATE, M_RESTART, M_POWEROFF };

static const struct { const char *name; uint8_t id; } menu_items[] = {
    { "Status", M_STATUS },
#if SYS_TEST_MENU
    { "Audio test", M_AUDIO },
#endif
    { "USB mode", M_USB },
    { "Programs (SD)", M_PROGRAMS },         /* only in a program the launcher started */
#if SYS_TEST_MENU
    { "SD speed test", M_SDTEST },
    { "SD write test", M_WRTEST },
    { "Pots", M_POTS },
    { "Panel (keys)", M_KEYS },
#endif
#if SYS_LOG_MENU
    { "Log", M_LOG },
#endif
#if SYS_TEST_MENU
    { "SD DMA probe", M_DMAPROBE },
    { "DSP probe", M_DSPPROBE },
#endif
    { "Update mode (TASCAM)", M_UPDATE },
    { "Restart (TASCAM)", M_RESTART },
    { "Power off", M_POWEROFF },
};
#define MENU_N ((int)(sizeof menu_items / sizeof menu_items[0]))

void sys_menu(void)
{
    static const char *items[MENU_N + APP_ITEMS];
    static uint8_t ids[MENU_N + APP_ITEMS], app_of[MENU_N + APP_ITEMS];
    static char app_lab[APP_ITEMS][TEXT_COLS + 1];
    int sel = 0, i, n, a;
    char t[24];
    snprintf(t, sizeof t, "System %s", KERNEL_VERSION);
    for (;;) {
        n = 0;
        for (i = 0; i < MENU_N; i++) {
            if (menu_items[i].id == M_PROGRAMS && boot_by != BOOT_LAUNCHED) continue;
            items[n] = menu_items[i].name;
            ids[n++] = menu_items[i].id;
            if (menu_items[i].id == M_STATUS)          /* the app's entries after Status */
                for (a = 0; a < app_items; a++) {
                    app_item_label[a](app_lab[a], sizeof app_lab[a]);
                    items[n] = app_lab[a];
                    app_of[n] = (uint8_t)a;
                    ids[n++] = M_APP;
                }
        }
        sel = ui_menu(t, items, n, sel);
        if (sel < 0) return;
        switch (ids[sel]) {
        case M_APP: app_item_fn[app_of[sel]](); break;
        case M_STATUS: scr_status(); break;
        case M_USB: scr_usb(); break;
#if SYS_TEST_MENU                         /* test build only (make TEST=1) */
        case M_AUDIO: audio_in_meter = 1; scr_audio(); audio_in_meter = 0; break;
        case M_SDTEST: scr_sdtest(); break;
        case M_WRTEST: scr_wrtest(); break;
        case M_POTS: scr_pots(); break;
        case M_KEYS: scr_keys(); break;
        case M_DMAPROBE: scr_dmaprobe(); break;
        case M_DSPPROBE: scr_dspprobe(); break;
#endif
#if SYS_LOG_MENU
        case M_LOG: scr_log(); break;
#endif
        case M_PROGRAMS:
            if (ui_confirm("Programs", "Closes this one, back", "to the card's list")) {
                leave_kernel();
                hw_reboot_stock(REBOOT_LAUNCHER);
            }
            break;
        case M_UPDATE:
            if (ui_confirm("Update mode", "Restarts in UPDATE", "MODE (.101 in UTILITY)")) {
                leave_kernel();
                hw_reboot_stock(REBOOT_UPDATE);
            }
            break;
        case M_RESTART:
            if (ui_confirm("Restart", "Boots the normal", "TASCAM firmware")) {
                leave_kernel();
                hw_reboot_stock(REBOOT_STOCK);
            }
            break;
        case M_POWEROFF:
            if (ui_confirm("Power off", "Turn the unit off?", 0))
                sys_shutdown();
            break;
        }
    }
}

/* ------------------------------------------------------------------ */
static void sys_task(void *arg)
{
    char b[24];
    (void)arg;
    gfx_clear();
    snprintf(b, sizeof b, "%s / k%s", appname, KERNEL_VERSION);
    ui_title(b);
    boot_line(1, "Scheduler", "rt " KERNEL_VERSION);
    delay_ms(30);
    boot_line(2, "Panel", panel_scans() > 10 ? "ok" : "no scan");
#ifndef SYS_NO_AUDIO                         /* (2.4) the launcher: the codec and the DSP as kboot found them */
    boot_line(5, "Audio", "DSP...");
    audio_init();
    snprintf(b, sizeof b, "%s dsp %s", audio_backend(), dsp.started ? "ok" : "NO");
    boot_line(5, "Audio", b);
#endif
    storage_mount(1);
#ifndef SYS_NO_AUDIO
    if (sys_storage_ok()) {
        int fr = fs_log_append("/AUDIO.LOG");      /* boot log for the audio bring-up */
        klog("AUDIO.LOG: %s", fs_strerror(fr));
    }
#endif
    power_seen_up = (GPIO1_READ & POWER_KEY_BIT) == 0;
    dsplib_init();                        /* kernel DSP library: EMAC filter loops checked */
    klog("app start");                    /* (was after a 600 ms pause of no known use, 1.5) */
    app_entry();
    panic("app returned");
}

static rt_task app_tcb;                      /* (1.61) SRAM when the port has room (tools/rtsram.py); its stack the heap's */

void sys_start(const char *name, app_main_fn app)
{
    appname = name;
    app_entry = app;
    pool_init();
    /* (2.1) the old byte stream service (stream.c) is gone: the app streams with app/core/sstream.c */
    rt_create(&app_tcb, sys_task, "app", NULL, NULL, 4096, 2);
}

struct rt_task *sys_app_task(void) { return app_tcb.sp ? &app_tcb : NULL; }
