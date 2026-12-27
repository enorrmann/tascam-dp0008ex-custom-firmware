/* CPU / board level helpers. */
#include "kernel.h"
#include "audio.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>

uint32_t irq_disable(void)
{
    uint32_t sr;
    __asm volatile ("move.w %%sr,%0\n\t"
                    "move.w #0x2700,%%sr" : "=d"(sr) : : "memory");
    return sr;
}

void irq_restore(uint32_t sr)
{
    __asm volatile ("move.w %0,%%sr" : : "d"(sr) : "memory");
}

void gpio_out_modify(uint32_t clear, uint32_t set)
{
    uint32_t sr = irq_disable();
    GPIO_OUT = (GPIO_OUT & ~clear) | set;
    irq_restore(sr);
}

void gpio1_out_modify(uint32_t clear, uint32_t set)
{
    uint32_t sr = irq_disable();
    GPIO1_OUT = (GPIO1_OUT & ~clear) | set;
    irq_restore(sr);
}

void delay_loops(uint32_t n)
{
    while (n--)
        __asm volatile ("nop");
}

/* ~140 MHz core, a nop loop iteration is a few cycles: this over-waits. */
#define LOOPS_PER_MS 40000UL

void delay_ms(uint32_t ms)
{
    if (scheduler_running())
        vTaskDelay(ms ? pdMS_TO_TICKS(ms) : 1);
    else
        delay_loops(ms * LOOPS_PER_MS);
}

/*
 * Called first thing in main(): the stock firmware ran its own early init
 * before kboot jumped here (power latch, LCD, GPIO), so leave pins alone and
 * only silence every interrupt/DMA source and set up the ATA chip select.
 */
void hw_early_init(void)
{
    int n;

    IMR = 0xffffffffUL;                  /* mask every SIM interrupt */
    for (n = 0; n < 8; n++)
        INTPRI(n) = 0;                   /* MBAR2 interrupts: level 0 = off */
    for (n = 0; n < 4; n++) {
        DCR_DMA(n) = 0;                  /* no DMA (stops peripheral requests) */
        REG8(MBAR + 0x310 + 0x40 * n) = 0x01;   /* DSR: DONE = abort/clear */
    }
    /* TIMER0: the loader (FUN_ffe01100) leaves it counting TIN edges with
     * an interrupt on reference (TMR0 0x0017); the kernel has no use for
     * it (an unhandled interrupt -> spurious, v0.41), so it is stopped. */
    TMR0 = 0;
    TMR1 = 0;
    TER0 = TER_REF | TER_CAP;            /* drop events the loader left pending */
    TER1 = TER_REF | TER_CAP;
    TCN0 = 0;
    TMR0 = PROF_TMR;                     /* (1.56) the profiling clock (prof_t): no interrupt, no output */

    gpio1_out_modify(POWER_HOLD_BIT, 0); /* keep the power latch on */

    /* ATA: the stock firmware never configures CS2 (FUN_0000d150 is dead
     * code): 0x20000000 is decoded by the IDE logic with its reset timing.
     * v0.1 enabled CS2 there and the first ATA access hung the bus.
     *
     * Bus monitor: an access nobody answers now ends in a bus error (panic
     * screen with the PC) instead of freezing the CPU.  SYPCR is write-once,
     * so the watchdog reboot is no longer available (hw_reboot powers off). */
    SYPCR = 0x04;                        /* BME, BMT = 00 (longest) */
}

/*
 * Soft reset into the stock firmware: quiet the hardware like after a reset
 * and jump to the flash reset handler (0xFFE00040).  The flash loader keeps
 * the power latch on only if RAM 0x440000 holds 0x12345678 (FUN_ffe012c0;
 * the stock updater uses the same mark to restart itself).  The stock sets
 * its own VBR (0xA0000000, FUN_00052f6c) before enabling interrupts.
 * REBOOT_UPDATE: also leave the "UPDT" mark that kboot turns into UPDATE MODE.
 * (2.4) REBOOT_LAUNCHER: "LNCH", kboot starts the flash's kernel without looking at the keys.
 */
/* sys.c: redraws "Restarting..." (part of the 1.0.8 sequence that works) */
void reboot_mark(int n);

void hw_reboot_stock(int what)
{
    uint32_t req = what == REBOOT_UPDATE ? 0x55504454UL : what == REBOOT_LAUNCHER ? 0x4c4e4348UL : 0x5354434bUL;
    int n;
    irq_disable();
    reboot_mark(5);
    TMR0 = 0;
    TMR1 = 0;
    IMR = 0xffffffffUL;
    for (n = 0; n < 8; n++)
        INTPRI(n) = 0;
    for (n = 0; n < 4; n++) {
        DCR_DMA(n) = 0;
        REG8(MBAR + 0x310 + 0x40 * n) = 0x01;
    }
    /* Audio (kernel >= 0.31 broke update mode): a soft jump does not reset
     * MBAR2, so the stock firmware found the IIS links running with
     * INTERRUPTEN bit 4 (TX empty) still set, and the DSP running our
     * program instead of sitting in reset.  Put all of it back to the
     * power-on state (MCF5249 UM ch. 17 reset values) before jumping. */
    GPIO_OUT |= AUDIO_MUTE_BIT;          /* output muted, as the loader leaves it */
    GPIO_OUT &= ~DSP_RUN_BIT;            /* hold the DSP in reset (FUN_0000d2dc(1)) */
    DMAROUTE = 0;                        /* audio DMA requests (1.04): reset values */
    DMACONFIG = 0;
    ICR(6) = 0;
    ICR(7) = 0;
    INTERRUPTEN = 0;
    INTERRUPTEN3 = 0;
    GPIO_INT_EN = 0;
    IIS1CONFIG = 0x0fc8;                 /* reset value: FIFOs in reset, TX off */
    IIS2CONFIG = 0x0fc8;
    IIS3CONFIG = 0x0fc8;
    IIS4CONFIG = 0x0fc8;
    REG32(MBAR2 + 0x098) = 0xffffffffUL; /* clear the sticky audio flags */
    GPIO_INT_STAT = 0xffffffffUL;        /* and the DSP edges */
    UIMR1 = 0;
    UCR1 = 0x20;                         /* UART1 (DSP link): reset RX, TX, mode ptr */
    UCR1 = 0x30;
    UCR1 = 0x10;
    UCR1 = 0x0a;                         /* RX + TX disabled */
    for (n = 0; n < 200000; n++)         /* DSP reset pulse, ~ms (stock waits 1.5M loops) */
        __asm volatile ("nop");
    REG32(0x00440000) = 0x12345678UL;            /* keep power through the loader */
    /* tell kboot what to boot ("UPDT", "LNCH" or "STCK") */
    REG32(0x007ffff0) = req;
    REG32(0x007ffff4) = ~req;
    reboot_mark(6);
    /* the flash loader's first two steps, done here first (1.0.8) */
    PLLCR = 0x12dbcc71UL;                /* FUN_ffe01454: same PLL, wait lock */
    for (n = 0; n < 10000000 && !(PLLCR & 0x80000000UL); n++)
        ;
    reboot_mark(PLLCR & 0x80000000UL ? 7 : 70);
    REG16(MBAR + 0x080) = 0xffe0;        /* FUN_ffe01428: CS0 = flash */
    REG16(MBAR + 0x08a) = 0x2980;
    REG32(MBAR + 0x084) = 0x001f0021UL;
    reboot_mark(8);
    QDLYR = 0x0404;                      /* QSPI: stopped, reset values */
    QIR = 0x000d;                        /* clear WCEF, ABRT, SPIF; no interrupts */
    QWR = 0;
    QMR = 0x0104;
    /* Leave the CPU as a real reset does (UM: CACR = 0, VBR = 0, MACSR = 0)
     * and start through the flash reset vector (SP, PC at 0xFFE00000).  The
     * flash loader never writes CACR (FUN_ffe01220 only returns a value), so
     * without this it ran with the instruction cache kboot enabled, still
     * holding lines of this kernel; whether it got through then depended on
     * tiny code differences (1.0-1.0.6: restart worked with logs only).
     * VBR = the flash vector table, as at reset (address 0 = flash then). */
    __asm volatile ("move.l #0x01000000,%%d0\n\t"   /* CINV, cache off */
                    "movec %%d0,%%cacr\n\t"
                    "nop\n\t"
                    "moveq #0,%%d0\n\t"
                    "move.l %%d0,%%macsr\n\t"
                    "move.l #0xffe00000,%%d0\n\t"
                    "movec %%d0,%%vbr\n\t"
                    "move.w #0x2700,%%sr\n\t"
                    "move.l 0xffe00000,%%sp\n\t"
                    "move.l 0xffe00004,%%a0\n\t"
                    "jmp (%%a0)" ::: "d0", "a0", "memory");
    for (;;) ;
}

void hw_reboot(void)
{
    hw_reboot_stock(REBOOT_STOCK);
}

void hw_power_off(void)
{
    irq_disable();
    audio_codec_off();                   /* (2.2) as the stock always does first (FUN_0000dfe8): cut while up, the
                                          * codec could come up dead at the next power-on */
    lcd_off();
    GPIO1_OUT |= POWER_HOLD_BIT;         /* release the latch (FUN_0000d77c(0)) */
    for (;;)
        __asm volatile ("nop");
}

/*
 * Read-only look at the flash above the stock image (0x60000-0xFFFFF): is
 * it blank?  And is the chip 1 MB (0xFFF00000 mirrors 0xFFE00000)?  Decides
 * whether firmware images may grow past 0x60000 (fwkit safety max_image).
 */
void flash_probe(char *summary, size_t n)
{
    const volatile uint32_t *p = (const volatile uint32_t *)0xffe60000UL;
    const volatile uint32_t *end = (const volatile uint32_t *)0xfff00000UL;
    uint32_t nonblank = 0, first = 0, sum = 0;
    for (; p < end; p++) {
        uint32_t v = *p;
        sum += v;
        if (v != 0xffffffffUL) {
            if (!nonblank) first = (uint32_t)(uintptr_t)p;
            nonblank++;
        }
    }
    const volatile uint32_t *a = (const volatile uint32_t *)0xffe00000UL;
    const volatile uint32_t *b = (const volatile uint32_t *)0xfff00000UL;
    int mirror = 1, i;
    for (i = 0; i < 0x4000; i++)
        if (a[i] != b[i]) { mirror = 0; break; }
    const volatile uint32_t *q = (const volatile uint32_t *)0xfff00000UL;
    while (q > (const volatile uint32_t *)0xffe00000UL && q[-1] == 0xffffffffUL)
        q--;
    uint32_t used = (uint32_t)(uintptr_t)q - 0xffe00000UL;
    klog("flash usada hasta %05x", (unsigned)used);
    klog("flash 60000-FFFFF: %u words != FF", nonblank);
    if (nonblank)
        klog("  first %08x sum %08x", first, sum);
    klog("flash FFF00000 %s", mirror ? "= espejo (1MB)" : "distinto (2MB?)");
    snprintf(summary, n, "hasta %05x%s", (unsigned)used, mirror ? "" : " 2MB?");
}

/*
 * Microsecond counter from the tick timer (TIMER1: restarts every
 * 0x117 counts of bus/250, one count ~3.58 us, 1 ms period): good enough
 * for render-time and SD-read measurements.
 */
void cpu_timer_init(void)
{
}

#define CPU_US_K  ((1000u << 20) / (TICK_TRR + 1) + 1)
_Static_assert(TICK_TRR == 0x116, "cpu_us: CPU_US_K checked for a period of 279 counts");
uint32_t cpu_us(void)
{
    static uint32_t last;
    uint32_t sr, t1, c, us;
    /* mask up to level 5 only (tick = 3): the level 6/7 audio interrupts
     * never read it and must not wait (1.45) */
    __asm volatile ("move.w %%sr,%0\n\t"
                    "move.w #0x2500,%%sr" : "=d"(sr) : : "memory");
    t1 = xTaskGetTickCount();
    c = TCN1;
    if ((IPR & IMR_TIMER1) && c < 0x80)  /* wrapped, tick not counted yet */
        t1++;
    /* c * 1000 / (TICK_TRR + 1) as a multiply and a shift (1.56, the CPU log calls this 20 times a block):
     * exact for every c of the period (c < 279, checked at build) */
    us = t1 * 1000 + ((c * CPU_US_K) >> 20);
    /* a tick pending for longer than the 0x80 window made it jump back by
     * 1 ms (0.92/0.93 write stats): never go backwards */
    if ((int32_t)(us - last) < 0) us = last;
    last = us;
    irq_restore(sr);
    return us;
}
