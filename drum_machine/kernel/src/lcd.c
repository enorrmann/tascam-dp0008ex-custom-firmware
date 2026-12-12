/*
 * 128x64 ST7565-type LCD on QSPI CS1 (A0 = GPIO30, /RES = GPIO31).
 * Init sequence and page/column addressing from the stock firmware
 * (FUN_000347fc, FUN_000340fc, FUN_00034124, FUN_0003421c).
 * The frame buffer is in the controller's native layout: 8 pages of 128
 * columns, bit 0 = top pixel of the page.
 */
#include <string.h>
#include "kernel.h"

uint8_t lcd_fb[LCD_H / 8][LCD_W];
/* what the controller shows now: lcd_flush sends only the pages that
 * differ (1.20: a redraw cost ~25 ms of CPU, most screens change a line) */
static uint8_t sent[LCD_H / 8][LCD_W];
static int sent_ok;
static uint32_t st_us, st_pages, st_flushes;

void lcd_stats(uint32_t *us, uint32_t *pages, uint32_t *flushes)
{
    *us = st_us;
    *pages = st_pages;
    *flushes = st_flushes;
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
    gpio_out_modify(0, LCD_RST_BIT);
    delay_loops(2000);
    gpio_out_modify(LCD_RST_BIT, 0);      /* reset pulse */
    delay_loops(2000);
    gpio_out_modify(0, LCD_RST_BIT);
    delay_loops(20000);
    cmd(init_seq, sizeof init_seq);
}

void lcd_raw_flush(void)
{
    int p;
    for (p = 0; p < LCD_H / 8; p++)
        page_out(p);
    sent_ok = 0;                          /* next lcd_flush sends everything */
}

void lcd_init(void)
{
    qspi_lock(WAIT_FOREVER);
    lcd_raw_init();
    qspi_unlock();
    sent_ok = 0;
    gfx_clear();
    lcd_flush();
}

static void (*overlay)(void);

void lcd_set_overlay(void (*fn)(void)) { overlay = fn; }

void lcd_flush(void)
{
    int p;
    uint32_t t0 = TEST_US();
    if (overlay) overlay();
    if ((st_flushes & 31) == 0)            /* now and then everything, in case the LCD lost it */
        sent_ok = 0;
    for (p = 0; p < LCD_H / 8; p++) {
        if (sent_ok && !memcmp(sent[p], lcd_fb[p], LCD_W))
            continue;
        qspi_lock(WAIT_FOREVER);
        page_out(p);
        qspi_unlock();
        memcpy(sent[p], lcd_fb[p], LCD_W);
        st_pages++;
    }
    sent_ok = 1;
    st_flushes++;
    st_us += TEST_US() - t0;
}

void lcd_contrast(uint8_t v)
{
    uint8_t c[2] = { 0x81, (uint8_t)(v & 0x3f) };
    qspi_lock(WAIT_FOREVER);
    cmd(c, 2);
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
