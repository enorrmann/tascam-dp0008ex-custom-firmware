/* LAUNCHER: the one firmware in the flash; the programs (a port's kernel + application, tools/mkapp.py's .dpa) are files
 * in the card's /APPS.  It lists them, reads the picked one into the pool, checks it and starts it as kboot would
 * (kernel/src/chain.c).  A program comes back here by its system menu's "Programs (SD)".  README.md.
 *
 *   jog, |<< >>|   move        F4 / PLAY  open       F1 / MENU  system menu
 *   F2             USB mode    F3         AUTO: at power on, open the last one by itself (AUTO* = on)
 */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "sys.h"
#include "uikit.h"
#include "mempool.h"
#include "FreeRTOS.h"
#include "ff.h"

const char app_name[] = "LAUNCHER 1.0";

#define DIRP      "/APPS"
#define CFGF      "/APPS/LAUNCHER.CFG"         /* text: auto=0|1, log=1 (kept if it is there), last=NAME */
#define LOGF      "/LAUNCHER.LOG"              /* the RAM log, when a LOG=1 program is opened (or log=1 above) */
#define EXT       ".dpa"
#define NMAX      64
#define NAMEN     48                           /* longer file names are not listed */
#define HDRN      512
#define IMG_MAX   0x001f0000UL                 /* chain.c copies it under the 8 MB top */
#define CHUNK     32768u

struct dpa { char magic[4]; uint32_t base, size, crc; char kver[8], date[16]; };    /* big endian, as this CPU */

static struct prog { char file[NAMEN]; uint32_t size; char kver[8], date[16]; const char *bad; } prog[NMAX];
static int nprog;
static struct ui_list list;
static char last[NAMEN];
static int autorun, logall;
static uint32_t seen_gen;

/* ------------------------------------------------------------------ the settings */
static const char *after(const char *b, const char *key)       /* the text after "key=", or 0 */
{
    size_t k = strlen(key);
    for (; *b; b++)
        if (!strncmp(b, key, k)) return b + k;
    return 0;
}

static void cfg_load(void)
{
    char b[128];
    const char *p;
    FIL f;
    UINT n = 0;
    last[0] = 0;
    autorun = logall = 0;
    if (f_open(&f, CFGF, FA_READ) != FR_OK) return;
    if (f_read(&f, b, sizeof b - 1, &n) != FR_OK) n = 0;
    f_close(&f);
    b[n] = 0;
    if ((p = after(b, "auto="))) autorun = *p == '1';
    if ((p = after(b, "log="))) logall = *p == '1';
    if ((p = after(b, "last="))) {
        size_t i;
        for (i = 0; i < NAMEN - 1 && *p && *p != '\r' && *p != '\n'; i++) last[i] = *p++;
        last[i] = 0;
    }
}

static void cfg_save(void)
{
    char b[128];
    FIL f;
    UINT w;
    int n = snprintf(b, sizeof b, "auto=%d\r\n%slast=%s\r\n", autorun, logall ? "log=1\r\n" : "", last);
    if (f_open(&f, CFGF, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return;
    f_write(&f, b, (UINT)n, &w);
    f_close(&f);
}

/* ------------------------------------------------------------------ the list */
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int icmp(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) a++, b++;
    return lower((uint8_t)*a) - lower((uint8_t)*b);
}

static void path_of(int i, char *p, size_t n) { snprintf(p, n, "%s/%s", DIRP, prog[i].file); }

/* the header; 0 = good, or what is wrong with it */
static const char *header(FIL *f, struct dpa *h)
{
    UINT n;
    if (f_read(f, h, sizeof *h, &n) != FR_OK) return "card error";
    if (n != sizeof *h || memcmp(h->magic, "DPA1", 4)) return "not a program";
    if (h->base != KERNEL_BASE || h->size > IMG_MAX || h->size < 0x1000 || (h->size & 15)) return "bad header";
    if (f_size(f) != HDRN + (FSIZE_t)h->size) return "file cut short";
    return 0;
}

static void scan(void)
{
    DIR d;
    static FILINFO fi;
    char p[NAMEN + 8];
    int i, j;
    nprog = 0;
    seen_gen = sys_storage_gen();
    if (sys_storage_ok()) {
        if (f_opendir(&d, DIRP) != FR_OK) {
            f_mkdir(DIRP);                          /* there to be seen from the PC */
        } else {
            while (nprog < NMAX && f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
                size_t l = strlen(fi.fname);
                if ((fi.fattrib & AM_DIR) || fi.fname[0] == '.' || l < 5 || l >= NAMEN || icmp(fi.fname + l - 4, EXT))
                    continue;
                for (i = 0; i < nprog && icmp(prog[i].file, fi.fname) < 0; i++) ;
                for (j = nprog++; j > i; j--) prog[j] = prog[j - 1];
                memset(&prog[i], 0, sizeof prog[i]);
                memcpy(prog[i].file, fi.fname, l + 1);
            }
            f_closedir(&d);
        }
        for (i = 0; i < nprog; i++) {
            struct dpa h;
            FIL f;
            path_of(i, p, sizeof p);
            if (f_open(&f, p, FA_READ) != FR_OK) { prog[i].bad = "cannot open"; continue; }
            prog[i].bad = header(&f, &h);
            f_close(&f);
            if (prog[i].bad) continue;
            prog[i].size = h.size;
            memcpy(prog[i].kver, h.kver, sizeof h.kver - 1);
            memcpy(prog[i].date, h.date, sizeof h.date - 1);
        }
        cfg_load();
    }
    klog("launcher: %d programs in %s", nprog, DIRP);
    ui_list_init(&list, nprog, 5);
    for (i = 0; i < nprog; i++)
        if (!icmp(prog[i].file, last)) ui_list_set(&list, i);
}

static void item(int i, char *b, void *ctx)
{
    (void)ctx;
    snprintf(b, TEXT_COLS + 1, " %.*s", (int)strlen(prog[i].file) - 4, prog[i].file);
}

static void draw(void)
{
    gfx_clear();
    ui_title("Programs        k" KERNEL_VERSION);
    if (!sys_storage_ok()) {
        gfx_printf(0, 2, "No SD card");
        gfx_softkeys("MENU", "", "", "RETRY");
    } else if (!nprog) {
        gfx_printf(0, 2, "Nothing in " DIRP);
        gfx_printf(0, 3, "Copy .dpa files there");
        gfx_softkeys("MENU", "USB", "", "");
    } else {
        const struct prog *p = &prog[list.sel];
        ui_list_draw(&list, 1, item, NULL);
        if (p->bad) gfx_printf(0, 6, "%s", p->bad);
        else gfx_printf(0, 6, "k%s %.5s %s", p->kver, p->date, p->date + 9);   /* dd/mm hh:mm */
        gfx_softkeys("MENU", "USB", autorun ? "AUTO*" : "AUTO", "OPEN");
    }
    lcd_flush();
}

/* ------------------------------------------------------------------ the start */
static uint32_t crct[256] SRAM_DATA = { 0 };
static uint32_t SRAM_CODE crc_run(uint32_t c, const uint32_t *p, uint32_t longs)
{
    while (longs--) {
        c ^= *p++;
        c = c << 8 ^ crct[c >> 24];
        c = c << 8 ^ crct[c >> 24];
        c = c << 8 ^ crct[c >> 24];
        c = c << 8 ^ crct[c >> 24];
    }
    return c;
}

/* reads it into the pool and checks it; the image, or 0 with *bad */
static uint32_t *load(int i, uint32_t *size, const char **bad)
{
    char p[NAMEN + 8];
    struct dpa h;
    FIL f;
    UINT n;
    uint32_t *img, at, c = ~0u, k, t0 = uptime_ms();
    path_of(i, p, sizeof p);
    if (f_open(&f, p, FA_READ) != FR_OK) { *bad = "cannot open"; return 0; }
    *bad = header(&f, &h);
    if (*bad) { f_close(&f); return 0; }
    img = pool_alloc(h.size);
    if (!img) { f_close(&f); *bad = "no memory"; return 0; }
    if (!crct[1])
        for (k = 0; k < 256; k++) {
            uint32_t x = k << 24, b;
            for (b = 0; b < 8; b++) x = x & 0x80000000u ? x << 1 ^ 0x04c11db7u : x << 1;
            crct[k] = x;
        }
    if (f_lseek(&f, HDRN) != FR_OK) *bad = "card error";
    for (at = 0; !*bad && at < h.size; at += n) {
        uint32_t want = h.size - at < CHUNK ? h.size - at : CHUNK;
        if (f_read(&f, (uint8_t *)img + at, want, &n) != FR_OK || n != want) { *bad = "card error"; break; }
        c = crc_run(c, img + at / 4, want / 4);
        ui_bar(4, 40, LCD_W - 8, 8, at + want, h.size);
        lcd_flush();
    }
    f_close(&f);
    if (!*bad && c != h.crc) *bad = "damaged (CRC)";
    /* the image itself: a kernel's header, its reset SP and PC */
    if (!*bad && (img[0x100] != 0x44504b31u || img[0] <= KERNEL_BASE + h.size || img[0] > SDRAM_SIZE ||
                  img[1] < KERNEL_BASE || img[1] >= KERNEL_BASE + h.size)) *bad = "not a kernel";
    klog("launcher: %s", prog[i].file);                  /* (a log line holds 47 characters) */
    klog("  %u B in %u ms: %s", (unsigned)h.size, (unsigned)(uptime_ms() - t0), *bad ? *bad : "ok");
    if (*bad) { pool_free(img); return 0; }
    *size = h.size;
    return img;
}

/* until no key is down (ms at most), and their events gone */
static void keys_up(uint32_t ms)
{
    struct panel_event e;
    uint32_t t0 = uptime_ms();
    while (panel_keys_down() && uptime_ms() - t0 < ms) (void)sys_get_event(&e, 10);
    while (sys_get_event(&e, 0)) ;
}

static void start(int i)
{
    const char *bad = 0;
    char name[TEXT_COLS + 1];
    uint32_t *img, size = 0;
    snprintf(name, sizeof name, "%.*s", (int)strlen(prog[i].file) - 4, prog[i].file);
    gfx_clear();
    ui_title("Opening");
    gfx_printf(0, 3, "%s", name);
    lcd_flush();
    img = load(i, &size, &bad);
    if (!img) {
        if (logall) fs_log_append(LOGF);
        ui_message("Cannot open", name, bad);
        return;
    }
    if (icmp(last, prog[i].file)) {
        strcpy(last, prog[i].file);
        cfg_save();
    }
    keys_up(3000);                                  /* a key still down would be the program's first press */
    klog("launcher: start sp %08x pc %08x", (unsigned)img[0], (unsigned)img[1]);
    if (logall || (img[0x103] & IMG_LOG)) fs_log_append(LOGF);      /* the program's header: a build with its log */
    fs_unmount();
    sd_leave();                                     /* the card to idle: the program starts it from there */
    lcd_wait();
    qspi_lock(pdMS_TO_TICKS(500));                  /* no LCD / LED word in flight */
    hw_start_image(img, size);
}

/* AUTO: the last program by itself at power on (not when a program came back); any key or the jog stays here */
static void autostart(void)
{
    struct panel_event e;
    uint32_t t0 = uptime_ms();
    if (!autorun || !nprog || icmp(prog[list.sel].file, last) || prog[list.sel].bad || boot_by == BOOT_BACK) return;
    gfx_clear();
    ui_title("Programs        k" KERNEL_VERSION);
    gfx_printf(0, 2, "Opening %.*s", (int)strlen(last) - 4, last);
    gfx_printf(0, 4, "Any key: the list");
    lcd_flush();
    while (uptime_ms() - t0 < 1500u)
        if (sys_get_event(&e, 50) && (e.type == EV_PRESS || e.type == EV_JOG)) return;
    start(list.sel);
}

void app_main(void)
{
    struct panel_event e;
    int d;
    klog("launcher: boot_by %08x", (unsigned)boot_by);
    keys_up(5000);                                  /* the "YES" that brought us back, still down: not a press here */
    scan();
    autostart();
    for (;;) {
        if (seen_gen != sys_storage_gen()) scan();
        draw();
        while (!sys_get_event(&e, WAIT_FOREVER)) ;
        if ((d = ui_nav_delta(&e))) ui_list_move(&list, d);
        else if (ui_pressed(&e, K_F1) || ui_pressed(&e, K_MENU)) sys_menu();
        else if (!sys_storage_ok()) { if (ui_pressed(&e, K_F4)) sys_storage_retry(); }
        else if (ui_pressed(&e, K_F2)) sys_usb_mode();
        else if (!nprog) continue;
        else if (ui_pressed(&e, K_F3)) { autorun ^= 1; cfg_save(); }
        else if (ui_pressed(&e, K_F4) || ui_pressed(&e, K_PLAY)) start(list.sel);
    }
}
