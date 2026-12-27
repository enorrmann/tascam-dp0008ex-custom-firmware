/* (2.4) Start another kernel image from RAM (the launcher's programs, ../../../launcher): what kboot does with the
 * flash's, from a running kernel.  Only the launcher links it.
 *
 * The program must find the chip as kboot leaves it: the interrupts and DMA the launcher used go off here (the
 * program's hw_early_init does it again), the audio links, the codec and the DSP were never touched (SYS_NO_AUDIO). */
#include "kernel.h"

/* The copy lies over the launcher: this runs from SRAM0 with no stack.  16 bytes a turn, both ends on a line. */
static void SRAM_CODE __attribute__((noreturn)) chain_go(const void *img, uint32_t lines)
{
    register const void *src __asm("a0") = img;
    register uint32_t n __asm("d7") = lines;
    __asm volatile ("move.w #0x2700,%%sr\n\t"
                    "lea 0x600000,%%a1\n\t"
                    "1: movem.l (%%a0),%%d0-%%d3\n\t"
                    "movem.l %%d0-%%d3,(%%a1)\n\t"
                    "lea 16(%%a0),%%a0\n\t"
                    "lea 16(%%a1),%%a1\n\t"
                    "subq.l #1,%%d7\n\t"
                    "bne.s 1b\n\t"
                    "moveq #0,%%d0\n\t"
                    "move.l %%d0,%%macsr\n\t"
                    "move.l #0x81000500,%%d0\n\t"     /* as kboot: the cache on, and empty */
                    "movec %%d0,%%cacr\n\t"
                    "nop\n\t"
                    "lea 0x600000,%%a0\n\t"           /* like a reset: SP = word 0, PC = word 1 */
                    "move.l (%%a0),%%sp\n\t"
                    "move.l 4(%%a0),%%a0\n\t"
                    "jmp (%%a0)" : : "a"(src), "d"(n) : "d0", "d1", "d2", "d3", "a1", "memory");
    for (;;) ;
}

/* img: 16-aligned, readable up to the next multiple of 16 */
void hw_start_image(const void *img, uint32_t bytes)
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
    QDLYR = 0x0404;                      /* QSPI: stopped, reset values (hw_reboot_stock) */
    QIR = 0x000d;
    QWR = 0;
    QMR = 0x0104;
    BOOT_BY[0] = BOOT_LAUNCHED;
    BOOT_BY[1] = ~BOOT_LAUNCHED;
    chain_go(img, (bytes + 15u) / 16u);
}
