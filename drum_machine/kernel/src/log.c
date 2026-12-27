/* RAM log: the last LOG_LINES lines, each with a timestamp.  Every line is
 * also sent to UART0 (stock debug port) without waiting long for it. */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "FreeRTOS.h"
#include "task.h"

static char     lines[LOG_LINES][LOG_COLS];
static uint32_t stamps[LOG_LINES];
static uint32_t total;

/* 1 = no copy to the UART: it is the DSP link (MBAR + 0x1C0, the same port
 * dsp.c calls UART1), and the DSP probe sends a program over it */
#ifdef SYS_NO_AUDIO
volatile int klog_uart_off = 1;            /* (2.4) the launcher leaves the DSP as the stock did, for the program it starts */
#else
volatile int klog_uart_off;
#endif


#ifndef DM_NOLOG                           /* (2.0) without the log: kernel.h drops the calls */
static void uart_puts(const char *s)
{
    if (klog_uart_off)
        return;
    for (; *s; s++) {
        int spin = 2000;
        while (!(USR0 & USR_TXRDY) && --spin)
            ;
        if (!spin)
            return;              /* UART not running: give up quietly */
        UTB0 = (uint8_t)*s;
    }
}

void klog(const char *fmt, ...)
{
    char buf[LOG_COLS];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);

    uint32_t t = uptime_ms();
    uint32_t sr = irq_disable();
    uint32_t i = total % LOG_LINES;
    memcpy(lines[i], buf, LOG_COLS);
    stamps[i] = t;
    total++;
    irq_restore(sr);

    char u[LOG_COLS + 16];
    snprintf(u, sizeof u, "[%5u.%03u] %s\r\n", t / 1000, t % 1000, buf);
    uart_puts(u);
}
#endif

int klog_count(void)
{
    return total < LOG_LINES ? (int)total : LOG_LINES;
}

uint32_t klog_total(void)
{
    return total;
}

const char *klog_line(int i)
{
    uint32_t first = total < LOG_LINES ? 0 : total - LOG_LINES;
    return lines[(first + (uint32_t)i) % LOG_LINES];
}

uint32_t klog_stamp(int i)
{
    uint32_t first = total < LOG_LINES ? 0 : total - LOG_LINES;
    return stamps[(first + (uint32_t)i) % LOG_LINES];
}
