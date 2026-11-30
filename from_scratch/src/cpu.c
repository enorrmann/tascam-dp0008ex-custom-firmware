/* CPU / board level helpers. */
#include "kernel.h"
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

int scheduler_running(void)
{
    return xTaskGetSchedulerState() == taskSCHEDULER_RUNNING;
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

uint32_t uptime_ms(void)
{
    return scheduler_running() ? (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS : 0;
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
    TMR0 = 0;
    TMR1 = 0;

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
 * update = 1: also leave the "UPDT" mark that kboot turns into UPDATE MODE.
 */
void hw_reboot_stock(int update)
{
    int n;
    irq_disable();
    TMR0 = 0;
    TMR1 = 0;
    IMR = 0xffffffffUL;
    for (n = 0; n < 8; n++)
        INTPRI(n) = 0;
    for (n = 0; n < 4; n++) {
        DCR_DMA(n) = 0;
        REG8(MBAR + 0x310 + 0x40 * n) = 0x01;
    }
    REG32(0x00440000) = 0x12345678UL;            /* keep power through the loader */
    /* tell kboot to boot the stock firmware ("UPDT" or "STCK") */
    REG32(0x007ffff0) = update ? 0x55504454UL : 0x5354434bUL;
    REG32(0x007ffff4) = update ? ~0x55504454UL : ~0x5354434bUL;
    __asm volatile ("move.l #0xa0018000,%%sp\n\t"
                    "jmp 0xffe00040" ::: "memory");
    for (;;) ;
}

void hw_reboot(void)
{
    hw_reboot_stock(0);
}

void hw_power_off(void)
{
    irq_disable();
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
