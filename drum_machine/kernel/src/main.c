/* DP-008EX kernel: entry point. */
#include "kernel.h"
#include "FreeRTOS.h"
#include "task.h"
#include "sys.h"
#include "audio.h"

struct stock_regs stock;
uint32_t boot_by;                            /* (2.4) kernel.h BOOT_BY */

int main(void)
{
    /* what the stock firmware had configured (we start from its UI loop) */
    struct stock_regs *r = &stock;
    if (BOOT_BY[0] == ~BOOT_BY[1])
        boot_by = BOOT_BY[0];
    BOOT_BY[0] = BOOT_BY[1] = 0;
    r->csar2 = CSAR2; r->csmr2 = CSMR2; r->cscr2 = CSCR2;
    r->ide1 = IDECONFIG1; r->ide2 = IDECONFIG2;
    r->go = GPIO_OUT; r->ge = GPIO_ENABLE; r->gf = GPIO_FUNCTION;
    r->g1o = GPIO1_OUT; r->g1e = GPIO1_ENABLE; r->g1f = GPIO1_FUNCTION;
    r->imr = IMR; r->pll = PLLCR;

    {
        uint16_t tmr0 = TMR0, trr0 = TRR0;
        hw_early_init();
        klog("stock: TMR0 %04x TRR0 %04x -> %04x %04x", tmr0, trr0, (unsigned)TMR0, (unsigned)TRR0);
    }
    cpu_timer_init();
    klog("%s %s", KERNEL_NAME, KERNEL_VERSION);
    klog("rt scheduler (kernel %s), FatFs R0.16", KERNEL_VERSION);
    klog("stock: CS2 %04x %08x %04x", r->csar2, r->csmr2, r->cscr2);
    klog("stock: IDE %08x %08x", r->ide1, r->ide2);
    klog("stock: GO %08x GE %08x", r->go, r->ge);
    klog("stock: GF %08x", r->gf);
    klog("stock: G1O %08x G1E %08x", r->g1o, r->g1e);
    klog("stock: G1F %08x", r->g1f);
    klog("stock: IMR %08x PLL %08x", r->imr, r->pll);

    qspi_init();
    dma_copy_init();
    lcd_init();
    gfx_text(0, 0, KERNEL_NAME " " KERNEL_VERSION);
    gfx_line_inv(0);
    gfx_text(0, 16, "starting...");
    lcd_flush();

    panel_init();
    led_set(LED_POWER, LED_ON);           /* as stock app_entry: FUN_00033d64(8,0) */
    panel_start();
    sys_start(app_name, app_main);

    klog("scheduler start");
    vTaskStartScheduler();
    panic("vTaskStartScheduler returned");
}
