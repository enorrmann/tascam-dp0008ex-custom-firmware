/* Fatal errors: draw the reason on the LCD (no locks, interrupts off) and
 * wait for the POWER key to switch the unit off. */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "FreeRTOS.h"
#include "task.h"

static void wait_power_off(void)
{
    int seen_up = 0, held = 0;
    for (;;) {
        int down = (GPIO1_READ & POWER_KEY_BIT) != 0;
        if (!down) {
            seen_up = 1;
            held = 0;
        } else if (seen_up && ++held > 100) {
            hw_power_off();
        }
        delay_loops(10000);
    }
}

static void screen(const char *title, const char *const *lines, int n)
{
    int i;
    gfx_clear();
    gfx_text(0, 0, title);
    gfx_line_inv(0);
    for (i = 0; i < n && i < 6; i++)
        gfx_text(0, (i + 1) * FONT_H, lines[i]);
    gfx_text(0, 7 * FONT_H, "POWER: off");
    lcd_raw_flush();
}

void panic(const char *fmt, ...)
{
    char buf[3][TEXT_COLS + 1] = { "", "", "" };
    char msg[64];
    const char *l[3] = { buf[0], buf[1], buf[2] };
    va_list ap;
    int i;

    irq_disable();
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    int len = (int)strlen(msg);
    for (i = 0; i < 3; i++) {
        int k = i * TEXT_COLS, j = 0;
        for (; k + j < len && j < TEXT_COLS; j++)
            buf[i][j] = msg[k + j];
        buf[i][j] = 0;
    }
    screen(" KERNEL PANIC", l, 3);
    wait_power_off();
    for (;;) ;
}

static const char *vector_name(unsigned v)
{
    switch (v) {
    case 2:  return "bus error";
    case 3:  return "address error";
    case 4:  return "illegal instr";
    case 5:  return "div by zero";
    case 8:  return "privilege";
    case 9:  return "trace";
    case 10: return "line A";
    case 11: return "line F";
    case 14: return "format error";
    case 24: return "spurious irq";
    case 47: return "assert";            /* (1.61) configASSERT: TRAP #15, the PC after it */
    }
    if (v >= 25 && v <= 31) return "autovector irq";
    if (v >= 32 && v <= 47) return "trap";
    if (v >= 64) return "user irq";
    return "?";
}

/* regs: d0-d7 a0-a6 (15 words), then the exception frame (format/SR, PC) */
void panic_exception(uint32_t *regs)
{
    char b[6][TEXT_COLS + 1];
    const char *l[6] = { b[0], b[1], b[2], b[3], b[4], b[5] };
    unsigned vec = (regs[15] >> 18) & 0xff;
    unsigned fs = ((regs[15] >> 24) & 0x0c) | ((regs[15] >> 16) & 3);
    const char *task = "-";

    irq_disable();
    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING)
        task = pcTaskGetName(NULL);
    snprintf(b[0], sizeof b[0], "vec %u %s", vec, vector_name(vec));
    snprintf(b[1], sizeof b[1], "PC %08x SR %04x", (unsigned)regs[16], (unsigned)(regs[15] & 0xffff));
    snprintf(b[2], sizeof b[2], "FS %x task %s", fs, task);
    snprintf(b[3], sizeof b[3], "D0 %08x A0 %08x", (unsigned)regs[0], (unsigned)regs[8]);
    snprintf(b[4], sizeof b[4], "D1 %08x A1 %08x", (unsigned)regs[1], (unsigned)regs[9]);
    snprintf(b[5], sizeof b[5], "SP %08x", (unsigned)(uintptr_t)(regs + 17));
    screen(" EXCEPCION", l, 6);
    wait_power_off();
}

void vAssertCalled(const char *file, int line)
{
    const char *f = file;
    const char *p;
    for (p = file; *p; p++)
        if (*p == '/') f = p + 1;
    panic("assert %s:%d", f, line);
}

void vApplicationStackOverflowHook(TaskHandle_t t, char *name)
{
    (void)t;
    panic("stack overflow: %s", name);
}

void vApplicationMallocFailedHook(void)
{
    panic("out of memory (heap)");
}
