/* DP-008EX kernel: internal API shared by the drivers and the UI. */
#ifndef KERNEL_H
#define KERNEL_H

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include "board.h"

#define KERNEL_NAME     "DP-008EX kernel"
#define KERNEL_VERSION  "2.4"

/* a zeroed buffer on a 16-byte SDRAM line (size a multiple of 16): movem.l bursts a line, a buffer across lines
 * does not burst at all: 91.9 cycles for 4 longs, not 36.3 (usbprobe movem_sdram_mis). kernel.ld puts .bss.a16 first in .bss. */
#define KBSS16 __attribute__((section(".bss.a16"), aligned(16)))

/* DMA copies, channel 2, asynchronous (dmacopy.c): SDRAM and SRAM1 only, lengths and ends multiples of 4 (of 16:
 * line bursts); anything else is copied by the CPU at once (ticket 0) */
void     dma_copy_init(void);
enum { DMA_SHARE, DMA_FAST, DMA_CPU };   /* BWC 001 (the core first) / BWC 000 (the DMA first) / memcpy: OPTIMIZATIONS.md 3 */
uint32_t dma_copy(void *dst, const void *src, uint32_t n);                  /* = dma_copy_ex(.., DMA_SHARE) */
uint32_t dma_copy_ex(void *dst, const void *src, uint32_t n, int mode);
int      dma_copy_done(uint32_t ticket);
int      dma_copy_wait(uint32_t ticket);
int      dma_copy_sync(void *dst, const void *src, uint32_t n);
uint32_t dma_copy_errors(void);
extern uint32_t dma_copy_jobs, dma_copy_cpu;

#define WAIT_FOREVER    0xffffffffUL

/* ---- cpu.c: interrupt mask, GPIO helpers, busy delays ---- */
uint32_t irq_disable(void);                 /* returns the old SR */
void     irq_restore(uint32_t sr);
void     gpio_out_modify(uint32_t clear, uint32_t set);    /* GPIO_OUT, atomic */
void     gpio1_out_modify(uint32_t clear, uint32_t set);   /* GPIO1_OUT, atomic */
void     delay_loops(uint32_t n);
void     delay_ms(uint32_t ms);             /* task delay when the scheduler runs */
/* (2.0) inline: the SD's polling loops read them all the time.  The tick count (1 kHz; 0 before the scheduler
 * starts, the tick not running yet), and whether the scheduler runs (started, not locked: rtos.h) */
extern volatile uint32_t rt_ticks, rt_lock;
extern volatile uint8_t rt_started;
static inline uint32_t uptime_ms(void) { return rt_ticks; }
static inline int scheduler_running(void) { return rt_started && !rt_lock; }
void     hw_early_init(void);
void     hw_reboot(void) __attribute__((noreturn));
enum { REBOOT_STOCK, REBOOT_UPDATE, REBOOT_LAUNCHER };       /* the TASCAM firmware, its UPDATE MODE, (2.4) our kernel in the
                                             * flash again whatever keys are down: the launcher, back from a program */
void     hw_reboot_stock(int what) __attribute__((noreturn));
/* (2.4) who started this kernel: a word and its complement at BOOT_BY, over the pool's top (mempool.h), read and
 * cleared by main().  kboot writes "BACK" (kboot/keyscan.c), the launcher "LDR1" (chain.c); power on: neither */
#define BOOT_BY         ((volatile uint32_t *)0x007ffff8UL)
#define BOOT_BACK       0x4241434bUL        /* "BACK": the launcher, asked for by a program's REBOOT_LAUNCHER */
#define BOOT_LAUNCHED   0x4c445231UL        /* "LDR1": a program, from the card, by the launcher (../launcher) */
extern uint32_t boot_by;                    /* one of them, or 0 */
/* chain.c (the launcher only): start a kernel image that lies in the pool, as kboot starts the flash's */
void     hw_start_image(const void *img, uint32_t bytes) __attribute__((noreturn));
void     hw_power_off(void) __attribute__((noreturn));
void     flash_probe(char *summary, size_t n);   /* read-only */
void     cpu_timer_init(void);              /* no-op: cpu_us() uses TIMER1 */
uint32_t cpu_us(void);                      /* microseconds, for short intervals */
/* Profiling clock (1.56): TIMER0 free running at bus / 8 (PROF_HZ), started at boot.  prof_t() is one bus read
 * (no call, no interrupt mask, no divide): an interval is (uint16_t)(prof_t() - t0), up to 7.4 ms.  For the time
 * of short, frequent things (an interrupt, one render call), summed over a second */
#define PROF_HZ   8750000u                  /* 70 MHz bus / 8 */
#define PROF_TMR  0x0703                    /* prescaler 8, bus clock, free running, enabled */
static inline __attribute__((always_inline)) uint16_t prof_t(void) { return TCN0; }
/* time taken only for measurements: 0 (and the arithmetic gone) unless
 * this is a test build (make TEST=1) */
#ifdef DM_TEST
#define TEST_US() cpu_us()
#else
#define TEST_US() 0u
#endif

/* ---- main.c: registers as the stock firmware left them ---- */
struct stock_regs {
    uint32_t csar2, csmr2, cscr2, ide1, ide2, go, ge, gf, g1o, g1e, g1f, imr, pll;
};
extern struct stock_regs stock;

#define IMG_LOG     1u                      /* the image header's flags (start.S, the long at 0x40c): a LOG=1 build */

/* ---- log.c: RAM log (+ UART0 copy) ---- */
#define LOG_LINES   200
#define LOG_COLS    40
#ifdef DM_NOLOG
/* (2.0) a build without the log: no call at all (no code, no stack, its arguments not evaluated: none of them acts);
 * the format still checked and the arguments still "used", inside a branch the compiler drops */
static inline __attribute__((format(printf, 1, 2))) void klog_off(const char *fmt, ...) { (void)fmt; }
#define klog(...) ((void)(0 && (klog_off(__VA_ARGS__), 0)))
#else
void        klog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#endif
extern volatile int klog_uart_off;          /* 1 = log lines not copied to the UART (DSP link) */
int         klog_count(void);               /* lines stored (<= LOG_LINES) */
const char *klog_line(int i);               /* 0 = oldest */
uint32_t    klog_total(void);               /* lines ever written */
uint32_t    klog_stamp(int i);              /* ms of line i */

/* ---- panic.c ---- */
void panic(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));
/* The fast forms (EMAC loops, the DMA prefetch) are in use with no choice: they were checked on the chip (OPTIMIZATIONS.md
 * §2c). A CHECK=1 build (-DDM_BOOTCHECK) runs the boot checks again, after a change to a loop or to the compiler flags:
 * a mismatch stops the app (panic), there is no fallback. */
#ifdef DM_BOOTCHECK
#define BOOTCHECK(what, bad) do { uint32_t bc_ = (uint32_t)(bad); klog("check %s: %u", what, (unsigned)bc_); \
                                  if (bc_) panic("check %s: %u bad", what, (unsigned)bc_); } while (0)
#else
#define BOOTCHECK(what, bad) ((void)0)
#endif

/* ---- qspi.c ---- */
enum qspi_dev { QSPI_LCD_CMD, QSPI_LCD_DATA, QSPI_LED, QSPI_CODEC };
void qspi_init(void);
int  qspi_lock(uint32_t timeout_ticks);     /* 1 = got it */
void qspi_unlock(void);
int  qspi_xfer(enum qspi_dev dev, const uint16_t *w, int n);   /* n <= 16, 0 = ok (polled) */
int  qspi_led(uint16_t w);                  /* (2.1) the LED word through the engine (the tick); 0: the bus held */
/* the interrupt-driven engine (2.0, one client: lcd.c): start() runs in the QSPI interrupt (or with it masked)
 * and starts the next queue run with qspi_run / qspi_run32 (1) or has nothing to send (0) */
void qspi_async_client(int (*start)(void));  /* 0 = stop (the run in flight ends first) */
void qspi_async_kick(void);                  /* the client has something: start it if the engine is idle */
int  qspi_async_busy(void);
void qspi_run(enum qspi_dev dev, const uint16_t *w, int n);      /* n <= 16, no wait */
void qspi_run32(enum qspi_dev dev, const uint32_t *l, int n);    /* n <= 8 longs = 2n words */
extern volatile uint32_t qspi_irqs;

/* ---- lcd.c / gfx.c ---- */
extern uint8_t lcd_fb[LCD_H / 8][LCD_W];
void lcd_init(void);
void lcd_flush(void);                       /* queues what changed, returns at once (the QSPI interrupt sends it) */
int  lcd_busy(void);                        /* something queued not yet on the glass */
void lcd_wait(void);                        /* until it is (a whole frame ~1.2 ms) */
void lcd_set_overlay(void (*fn)(void));   /* drawn into the frame buffer before each lcd_flush (notices over any screen) */
void lcd_raw_init(void);                    /* no locks: panic screen */
void lcd_raw_flush(void);
void lcd_stats(uint32_t *us, uint32_t *pages, uint32_t *flushes);   /* totals: time in lcd_flush, pages sent */
void lcd_contrast(uint8_t v);
void lcd_off(void);

#define FONT_W 6
#define FONT_H 8
#define TEXT_COLS (LCD_W / FONT_W)          /* 21 */
#define TEXT_ROWS (LCD_H / FONT_H)          /* 8 */
#define GFX_UP   "\x01"                  /* arrow glyphs for gfx_text */
#define GFX_DOWN "\x02"
void gfx_clear(void);
void gfx_pixel(int x, int y, int on);
void gfx_fill(int x, int y, int w, int h, int on);
void gfx_invert(int x, int y, int w, int h);
void gfx_hline(int x, int y, int w);
void gfx_rect(int x, int y, int w, int h);
void gfx_vline(int x, int y, int h);
enum { GFX_COPY, GFX_OR, GFX_XOR };
/* a bitmap in the LCD's layout (column bytes, bit 0 = top, ceil(h/8) rows of w bytes) at any x, y, clipped */
void gfx_blit(int x, int y, int w, int h, const uint8_t *src, int mode);
int  gfx_text(int x, int y, const char *s);  /* pixel coords, returns end x */
void gfx_printf(int col, int row, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
void gfx_line_inv(int row);                   /* invert a text row */
void gfx_softkeys(const char *f1, const char *f2, const char *f3, const char *f4);

/* ---- panel.c: keys, jog, faders, LEDs, power key ---- */
enum ev_type { EV_PRESS = 1, EV_RELEASE, EV_REPEAT, EV_JOG };
struct panel_event { uint8_t type, code; int16_t value; };
void panel_init(void);
void panel_start(void);                     /* the tick's scan on (2.1: no task, rt_cf.S calls panel_tick) */
int  panel_tick(void);                      /* (rt_cf.S, the tick) one scan pass; 1 = it woke the app's task */
int  panel_get(struct panel_event *ev, uint32_t timeout_ticks);  /* 1 = got one */
const char *key_name(uint8_t code);
int32_t  panel_jog_total(void);
uint8_t  panel_fader(int id);               /* 0..127, id 0..27 */
uint16_t panel_fader_raw(int id);
uint32_t panel_keys_down(void);             /* bit = row*4+col */
uint32_t panel_misc_inputs(void);           /* raw: GPIO_READ / GPIO1 bits of interest */
void     panel_leds(uint16_t mask);         /* raw shift register test, 1 = on */
enum { LED_REC1, LED_REC2, LED_REC3, LED_REC4, LED_REC5, LED_REC6, LED_REC7, LED_REC8,
       LED_POWER, LED_PHANTOM, LED_INPUT, LED_ASSIGN, LED_UNREDO, LED_RECKEY, LED_COUNT };
enum { LED_OFF, LED_ON, LED_BLINK, LED_FAST };
void        led_set(int id, int mode);
extern volatile uint32_t panel_led_gen;   /* (k2.1) +1 at each LED change, anyone's: an app's cache of its LEDs is stale */
int         led_get(int id);
const char *led_name(int id);
int         key_led(uint8_t code);          /* LED of a key or -1 */
void     panel_fader_log(int on);           /* log fader movements */
/* (2.1) the bytes each kernel stack used at most: [0] rt_kstack (the tick's with the panel's scan, the idle loop's,
 * the level-6 handlers', rtos.h), [1] the audio task's, [2] the app task's.  Only in the LOG builds (DM_TEST,
 * DM_RTSTATS: the scheduler fills new stacks with 0xa5 there, RT_STATS); 0 otherwise. */
void kernel_stacks(uint32_t used[3]);
uint32_t stack_used(const uint32_t *bottom, uint32_t words);   /* from the bottom: the words still 0xa5a5a5a5 */
struct rt_task *sys_app_task(void);          /* (2.0) the app task's control block (sys.c) */
uint32_t panel_adc_late(void);              /* (1.56) row reads put off until the row settled (the task ran late) */
enum { POT_VOL, POT_PAN, POT_REV };
uint8_t  panel_pot(int track, int kind);    /* track 0..7, 0..127 */
uint8_t  panel_master(void);
extern volatile uint32_t panel_fader_gen;   /* (k2.1) +1 at each change of a pot's 0..127 (ctl_poll's no-change test) */
int      panel_fader_last(uint32_t max_age_ticks);   /* id or -1 */
void     panel_led_gpio(int on);
uint32_t panel_scans(void);
int      key_scan_boot(uint32_t *down);     /* polled scan, no scheduler */

/* ---- sd.c: SD card (own driver, sdhost.c) ---- */
struct sd_info {
    int      present;
    int      sdhc;
    int      own, own_write;  /* always 1 since v0.14 */
    uint32_t sectors;         /* 512-byte sectors */
    uint8_t  mid;             /* CID manufacturer */
    char     name[6];         /* CID product name */
};
extern struct sd_info sd;
int  sd_init(void);                                    /* 0 = ok */
void sd_leave(void);                                   /* soft reset: card to idle, bounded */
void sd_release(void);                                 /* stop using the card */
int  sd_read(uint32_t lba, uint32_t n, uint8_t *buf);   /* 0 = ok */
int  sd_read_le16(uint32_t lba, uint32_t n, uint8_t *buf);   /* same, int16 bytes swapped; buf 4-aligned */
int  sd_write(uint32_t lba, uint32_t n, const uint8_t *buf);
void sd_write_window(uint32_t lo, uint32_t hi);        /* only FAT volume writable */
uint32_t sd_stat_reads(void);
uint32_t sd_stat_writes(void);
/* read mode (speed test): multi = CMD18 for n > 1, div = clock count
 * (SD clock = bus / (2 * (div + 1))), rxfall = sample on the falling edge */
void sd_set_mode(int multi, int div, int rxfall);
int  sd_high_speed(void);                              /* CMD6 switch, 0 = ok */
int  sd_reinit(void);                                  /* back to the boot set-up */

/* ---- sdhost.c: own SD host driver (flash media interface) ---- */
struct sdh_info {
    int         ok, err, sdhc;
    const char *step;
    uint32_t    ocr, sectors;
    uint16_t    rca;
    uint8_t     cid[16] __attribute__((aligned(4)));
    uint8_t     csd[16] __attribute__((aligned(4)));
};
extern struct sdh_info sdh;
int sdh_init(void);
int sdh_read(uint32_t lba, uint32_t n, uint8_t *buf);
void sdh_set_swap(int on);
int sdh_write(uint32_t lba, uint32_t n, const uint8_t *buf);
int sdh_set_preerase(int on);              /* ACMD23 on / off, returns the old state */
void sdh_set_wdiv(int div);                 /* CMD25 clock divider (speed test); sdh_init resets it */
void sdh_write_defaults(void);              /* CMD25 + ACMD23 on, normal write clock */
int  sdh_probe_nodata(uint32_t lba, uint32_t ms, uint32_t *drained);   /* diag: CPU leaves DATA1 alone */
void sdh_bench(void);                       /* diag: ns per register / memory access, logged */
int  sd_probe_nodata(uint32_t lba, uint32_t ms, uint32_t *drained);
void panel_suspend(int on);                 /* diag: the panel's scan off (1) / on (0) */
void sdh_set_fast_rx(int mode);             /* read loop: 0 generic (default), 1 SRAM, 2 SDRAM, 3 SRAM -O2 */
void sdh_set_tx_loop(int mode);             /* write loop: 1 SRAM (default), 2 SDRAM, 3 SRAM -O2 */
/* multi-block write timing (us), reset by the write test */
struct sdh_wstat {
    uint32_t cmds, blocks, us_pre, us_cmd, us_data, us_crc, us_busy, busy_max, us_stop, t;
};
extern struct sdh_wstat sdh_ws;
/* read timing: packets and their total time (us) after the response */
struct sdh_rstat { uint32_t slow, us_slow; };
extern struct sdh_rstat sdh_rs;
int sdh_write_multi_on(void);              /* 0 CMD24, 1 CMD25, 2 CMD25 + ACMD23 pre-erase */
int sdh_recover(void);
void sdh_release(void);
int  sdh_to_idle(void);
void sdh_set_mode(int multi, int div, int rxfall);
int  sdh_high_speed(void);
int  sdh_enable_hs(void);                   /* CMD6 + 35 MHz reads / writes; 0 = on */
int  sdh_hs_on(void);

/* ---- fs.c ---- */
int  fs_mount(void);                       /* FatFs result */
int  fs_mounted(void);
void fs_unmount(void);
uint32_t fs_volbase(void);                  /* first sector of the FAT volume */
const char *fs_strerror(int fr);
#ifdef DM_NOLOG
static inline int fs_log_append(const char *path) { (void)path; return 0; }   /* a release: no log files, not even their names */
#else
int  fs_log_append(const char *path);      /* writes the RAM log, FatFs result */
#endif

/* ---- usb.c: hand the SD card to the USB card-reader bridge ---- */
int  usb_cable(void);
int  usb_active(void);
void usb_on(void);
int  usb_off(void);                        /* 0 = card re-initialised and mounted */

/* ---- application contract: the app provides these two symbols ---- */
extern const char app_name[];
void app_main(void);                       /* runs in the "app" task, never returns */

#endif
