/*
 * 128x64 ST7565-type LCD on QSPI CS1 (A0 = GPIO30, /RES = GPIO31).
 * Init sequence and page/column addressing from the stock firmware
 * (FUN_000347fc, FUN_000340fc, FUN_00034124, FUN_0003421c).
 * The frame buffer is in the controller's native layout: 8 pages of 128
 * columns, bit 0 = top pixel of the page.
 *
 * 2.0: lcd_flush does not wait for the bus. The screen is 32 chunks (a page x 32 columns, 32 bytes); lcd_flush
 * compares the frame buffer with what was queued (`shadow`) chunk by chunk (movem: the SDRAM bursts, 9 cycles a
 * long against 24), copies the chunks that changed and marks them; the QSPI interrupt (qspi.c's engine) sends
 * them: the page / column command when the controller is not already there, then 16 data words, one queue run
 * each. The chip's figures before (usbprobe EMUCAL): a whole frame 1960 us of polling, a flush with nothing
 * changed 649 us (a byte memcmp in the SDRAM).
 * lcd_flush can be called at any rate: a chunk drawn again before it went out goes out once, with the latest
 * bytes. lcd_wait waits until everything queued is on the glass (a frame: ~1.2 ms on the bus).
 */
#include <string.h>
#include "kernel.h"

#define NCHUNK 32
#define CW 32                                        /* chunk width, columns */

uint8_t lcd_fb[LCD_H / 8][LCD_W] KBSS16;   /* movem bursts a 16-byte line */
static uint8_t shadow[LCD_H / 8][LCD_W] KBSS16;   /* what was queued */
static volatile uint32_t dirty;                      /* chunks to send: bit c = page c / 4, columns (c % 4) * 32 */
static int shadow_ok;                                /* 0 = shadow unknown: the next flush queues everything */
static int async_on;
static uint32_t st_us, st_chunks, st_flushes;

/* the engine's state (QSPI interrupt) */
static int e_data = -1;                              /* the command for this chunk went out: its data next */
static int e_col = -1;                               /* the controller's column pointer is at this chunk */

void lcd_stats(uint32_t *us, uint32_t *pages, uint32_t *flushes)
{
    *us = st_us;
    *pages = st_chunks / 4u;                         /* (page equivalents) */
    *flushes = st_flushes;
}

static inline uint32_t ipl4(void)
{
    uint32_t sr, n;
    __asm volatile ("move.w %%sr,%0" : "=d"(sr));
    if (((sr >> 8) & 7) >= 4)
        return sr;
    n = (sr & ~0x0700u) | 0x0400u;
    __asm volatile ("move.w %0,%%sr" : : "d"(n) : "memory");
    return sr;
}
static inline void ipl_back(uint32_t sr) { __asm volatile ("move.w %0,%%sr" : : "d"(sr) : "memory"); }

/* the async client (qspi.c), in the QSPI interrupt or with it masked: starts the next run, 0 = nothing to do */
static int lcd_start(void)
{
    uint16_t w[2];
    int c;
    if (e_data < 0) {
        uint32_t d = dirty;
        if (!d)
            return 0;
        for (c = 0; !(d & 1u); c++)
            d >>= 1;
        dirty &= ~(1u << c);
        if (e_col != c) {                            /* page, column (16 bits: two command bytes a word) */
            uint32_t col = LCD_COL_OFFSET + (uint32_t)(c & 3) * CW;
            gpio_out_modify(LCD_A0_BIT, 0);
            w[0] = (uint16_t)((0xb0u | (uint32_t)(c >> 2)) << 8 | 0x10u | (col >> 4));
            w[1] = (uint16_t)((col & 0x0fu) << 8 | 0xe3u);   /* low column, NOP */
            e_data = c;
            qspi_run(QSPI_LCD_DATA, w, 2);
            return 1;
        }
        e_data = c;
    }
    c = e_data;
    gpio_out_modify(0, LCD_A0_BIT);
    e_data = -1;
    e_col = (c & 3) == 3 ? -1 : c + 1;               /* the column pointer moves on (not past the page) */
    st_chunks++;
    qspi_run32(QSPI_LCD_DATA, (const uint32_t *)&shadow[c >> 2][(c & 3) * CW], 8);   /* 16 words */
    return 1;
}

/* 32 bytes equal: two movem.l bursts of 4 longs each side */
static inline int chunk_same(const uint8_t *a, const uint8_t *b)
{
    uint32_t r;
    __asm volatile (
        "movem.l (%1),%%d0-%%d3\n\t"
        "movem.l (%2),%%d4-%%d7\n\t"
        "eor.l %%d4,%%d0\n\t"
        "eor.l %%d5,%%d1\n\t"
        "eor.l %%d6,%%d2\n\t"
        "eor.l %%d7,%%d3\n\t"
        "or.l %%d1,%%d0\n\t"
        "or.l %%d3,%%d2\n\t"
        "or.l %%d2,%%d0\n\t"
        "movem.l 16(%1),%%d1-%%d4\n\t"
        "movem.l 16(%2),%%d5-%%d7/%%a1\n\t"
        "eor.l %%d5,%%d1\n\t"
        "eor.l %%d6,%%d2\n\t"
        "eor.l %%d7,%%d3\n\t"
        "move.l %%a1,%%d5\n\t"
        "eor.l %%d5,%%d4\n\t"
        "or.l %%d1,%%d0\n\t"
        "or.l %%d2,%%d0\n\t"
        "or.l %%d3,%%d0\n\t"
        "or.l %%d4,%%d0\n\t"
        "move.l %%d0,%0"
        : "=a"(r) : "a"(a), "a"(b) : "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "a1", "cc", "memory");
    return r == 0;
}
static inline void chunk_copy(uint8_t *d, const uint8_t *s)
{
    __asm volatile (
        "movem.l (%1),%%d0-%%d7\n\t"
        "movem.l %%d0-%%d7,(%0)"
        : : "a"(d), "a"(s) : "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "memory");
}

static void (*overlay)(void);

void lcd_set_overlay(void (*fn)(void)) { overlay = fn; }

void lcd_flush(void)
{
    int c;
    uint32_t t0 = TEST_US(), add = 0;
    if (overlay) overlay();
    if (!async_on) {                                 /* before lcd_init / after lcd_off: the polled path */
        lcd_raw_flush();
        return;
    }
    if ((st_flushes & 63) == 0)                      /* now and then everything, in case the LCD lost it */
        shadow_ok = 0;
    for (c = 0; c < NCHUNK; c++) {
        uint8_t *f = &lcd_fb[c >> 2][(c & 3) * CW], *s = &shadow[c >> 2][(c & 3) * CW];
        if (shadow_ok && chunk_same(f, s))
            continue;
        {
            uint32_t sr = ipl4();                    /* the interrupt reads the shadow: a chunk changes whole */
            chunk_copy(s, f);
            dirty |= 1u << c;
            ipl_back(sr);
        }
        add++;
    }
    shadow_ok = 1;
    if (add)
        qspi_async_kick();
    st_flushes++;
    st_us += TEST_US() - t0;
}

int lcd_busy(void)
{
    return dirty != 0 || qspi_async_busy();
}

void lcd_wait(void)
{
    uint32_t t0 = uptime_ms();
    while (lcd_busy() && uptime_ms() - t0 < 100) {
        if (scheduler_running())
            delay_ms(1);
    }
}

/* ---- the polled paths: set-up, panic, power off, the jump to the stock firmware ---- */
static void async_stop(void)
{
    if (!async_on)
        return;
    qspi_async_client(0);                            /* the run in flight ends; nothing more */
    async_on = 0;
    dirty = 0;
    e_data = e_col = -1;
    shadow_ok = 0;
}

static void cmd(const uint8_t *c, int n)
{
    uint16_t w[16];
    int i;
    gpio_out_modify(LCD_A0_BIT, 0);
    for (i = 0; i < n; i++)
        w[i] = c[i];
    qspi_xfer(QSPI_LCD_CMD, w, n);
}

static void page_out(int p)
{
    uint8_t c[3] = { (uint8_t)(0xb0 | p),
                     (uint8_t)(0x10 | (LCD_COL_OFFSET >> 4)),
                     (uint8_t)(LCD_COL_OFFSET & 0x0f) };
    uint16_t w[16];
    int x, i;

    cmd(c, 3);
    gpio_out_modify(0, LCD_A0_BIT);
    for (x = 0; x < LCD_W; ) {
        for (i = 0; i < 16; i++, x += 2)
            w[i] = (uint16_t)(lcd_fb[p][x] << 8 | lcd_fb[p][x + 1]);
        qspi_xfer(QSPI_LCD_DATA, w, 16);
    }
}

static const uint8_t init_seq[] = {
    0xa2,             /* bias 1/9 */
    0xa1,             /* ADC reverse (hence the +4 column offset) */
    0xc0,             /* COM normal */
    0x24,             /* regulator resistor ratio */
    0x81, LCD_CONTRAST,
    0x2f,             /* booster + regulator + follower on */
    0xf8, 0x00,       /* booster ratio */
    0xaf,             /* display on */
    0x40,             /* start line 0 */
};

void lcd_raw_init(void)
{
    async_stop();
    gpio_out_modify(0, LCD_RST_BIT);
    delay_loops(2000);
    gpio_out_modify(LCD_RST_BIT, 0);      /* reset pulse */
    delay_loops(2000);
    gpio_out_modify(0, LCD_RST_BIT);
    delay_loops(20000);
    cmd(init_seq, sizeof init_seq);
}

/* the whole frame, polled (no locks: panic, the jump to the stock firmware; and the async engine stopped for good) */
void lcd_raw_flush(void)
{
    int p;
    async_stop();
    for (p = 0; p < LCD_H / 8; p++)
        page_out(p);
}

void lcd_init(void)
{
    qspi_lock(WAIT_FOREVER);
    lcd_raw_init();
    qspi_unlock();
    gfx_clear();
    shadow_ok = 0;
    e_data = e_col = -1;
    dirty = 0;
    async_on = 1;
    qspi_async_client(lcd_start);
    lcd_flush();
}

void lcd_contrast(uint8_t v)
{
    uint8_t c[2] = { 0x81, (uint8_t)(v & 0x3f) };
    qspi_lock(WAIT_FOREVER);
    cmd(c, 2);                            /* (qspi_xfer lets the engine's run end, the engine goes on after;
                                             a command does not move the column pointer) */
    qspi_unlock();
}

/* Like the stock shutdown (FUN_00034ca0): blank, contrast 0, display off.
 * No locks: used with interrupts disabled. */
void lcd_off(void)
{
    static const uint8_t off[] = { 0x81, 0x00, 0xae };
    gfx_clear();
    lcd_raw_flush();
    cmd(off, sizeof off);
}
