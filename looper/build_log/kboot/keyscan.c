/*
 * kboot: boot-time key check (same scan as the stock FUN_0003314c).
 * Runs inside the stock firmware's early init: no RTOS, polled, short.
 */
#define GPIO1_READ (*(volatile unsigned long *)0x800000b0)
#define GPIO1_OUT  (*(volatile unsigned long *)0x800000b4)
#define ROW_MASK   0x00045000UL          /* bits 18, 12, 14 */
#define COL_MASK   0x00110030UL          /* bits 4, 5, 16, 20, active low */


void kboot_launch(void);

static unsigned long scan(void)
{
    static const unsigned long colmask[4] = { 0x10, 0x20, 0x10000, 0x100000 };
    unsigned long orig = GPIO1_OUT, down = 0;
    int r, c;
    volatile long i;

    for (r = 0; r < 8; r++) {
        unsigned long rb = ((r & 1) ? 0x40000UL : 0) | ((r & 2) ? 0x1000UL : 0) |
                           ((r & 4) ? 0x4000UL : 0);
        GPIO1_OUT = (orig & ~ROW_MASK) | rb;
        for (i = 0; i < 100000; i++)
            ;
        unsigned long cols = ~GPIO1_READ & COL_MASK;
        for (c = 0; c < 4; c++)
            if (cols & colmask[c])
                down |= 1UL << (r * 4 + c);
    }
    GPIO1_OUT = orig;
    return down;
}

/*
 * Boot: F1+F4 held -> start the kernel right here, before the stock RTOS.
 * (v0.4-0.13 started it later from the stock UI loop because the kernel
 * still used the stock SD driver; since v0.14 the SD driver is its own.)
 */
/*
 * Requests left by the kernel before a soft reset, at the top of the SDRAM
 * (not touched by the flash loader or the stock early init):
 *   "UPDT": boot the stock firmware and answer the UPDATE combo query (mode 2)
 *           with "held" once -> stock UPDATE MODE;
 *   "STCK": boot the stock firmware normally (menu "Reiniciar (TASCAM)");
 *   "LNCH": (kernel 2.4) start the flash's kernel, the launcher, whatever keys are down (menu "Programs (SD)").
 * And the answer, for the kernel (kernel.h BOOT_BY): "BACK" after "LNCH", cleared in any other case.
 */
#define KREQ        ((volatile unsigned long *)0x007ffff0)
#define KREQ_UPDATE 0x55504454UL          /* "UPDT" */
#define KREQ_STOCK  0x5354434bUL          /* "STCK" */
#define KREQ_LAUNCH 0x4c4e4348UL          /* "LNCH" */
#define KRES        ((volatile unsigned long *)0x007ffff8)
#define KRES_BACK   0x4241434bUL          /* "BACK" */

static int kreq_is(unsigned long v)
{
    return KREQ[0] == v && KREQ[1] == ~v;
}

int kboot_update_requested(void)
{
    if (kreq_is(KREQ_UPDATE)) {
        KREQ[0] = 0;
        KREQ[1] = 0;
        return 1;
    }
    return 0;
}

/*
 * Boot choice (mode 0 call, before the stock RTOS):
 *   no key held                -> the kernel (default since v0.21)
 *   any key held (e.g. F1+F4)  -> the stock firmware; its own combos keep
 *                                 working (REPEAT+UN/REDO = UPDATE MODE,
 *                                 INPUT+REPEAT = INIT, REC2+4+6 = factory)
 *   kernel request "UPDT"/"STCK" -> the stock firmware
 * The POWER key is not part of the matrix, so holding it to switch on is fine.
 */
void kboot_check(void)
{
    KRES[0] = 0;
    KRES[1] = 0;
    if (kreq_is(KREQ_LAUNCH)) {
        KREQ[0] = 0;                /* once: the next reset goes by the keys */
        KREQ[1] = 0;
        KRES[0] = KRES_BACK;
        KRES[1] = ~KRES_BACK;
        kboot_launch();             /* returns only if the payload checksum is bad */
        return;
    }
    if (kreq_is(KREQ_UPDATE))
        return;                     /* consumed later by the mode 2 query */
    if (kreq_is(KREQ_STOCK)) {
        KREQ[0] = 0;
        KREQ[1] = 0;
        return;
    }
    if (scan() != 0)
        return;
    if (scan() != 0)
        return;
    kboot_launch();                 /* returns only if the payload checksum is bad */
}
