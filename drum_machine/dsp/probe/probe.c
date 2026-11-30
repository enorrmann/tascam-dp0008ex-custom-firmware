/*
 * DSP probe (kernel 1.07).  Runs on the effects DSP (MCF5253-family) and
 * measures what ARCHITECTURE.md §5.3 only assumed.  Results go back to the
 * main CPU as framed words on the audio link (DSP IIS2 TX <- PDOR3 ->
 * main IIS3 RX -> PDIR2 -> DMA1, verified in 1.05), see msg().
 *
 * Order: harmless first, the external-address probes (which may hang the
 * bus) last, each one announced before the access.
 */
#include <stdint.h>

#define REG8(a)  (*(volatile uint8_t  *)(a))
#define REG16(a) (*(volatile uint16_t *)(a))
#define REG32(a) (*(volatile uint32_t *)(a))
#define MBAR  0x40000000UL
#define MBAR2 0x80000000UL

#define RSR     REG8 (MBAR + 0x000)
#define SYPCR   REG8 (MBAR + 0x001)
#define SWSR    REG8 (MBAR + 0x003)
#define MPARK   REG8 (MBAR + 0x00c)
#define IPR     REG32(MBAR + 0x040)
#define IMR     REG32(MBAR + 0x044)
#define TMR0    REG16(MBAR + 0x140)
#define TCN0    REG16(MBAR + 0x14c)
#define ISTAT   REG32(MBAR2 + 0x098)          /* read: status, write: clear */
#define PDOR3   REG32(MBAR2 + 0x074)
#define PDIR2   REG32(MBAR2 + 0x074)
#define IIS2CFG REG32(MBAR2 + 0x014)
#define DINCTL  REG32(MBAR2 + 0x030)
#define PLLCR   REG32(MBAR2 + 0x180)
#define ST_IIS2TXEMPTY (1UL << 3)
#define ST_PDIR2FULL   (1UL << 1)
#define ST_IIS2TXUNOV  (1UL << 29)
#define ST_PDIR2UNOV   (1UL << 10)

#define SYNC   0xA55A5AA5UL
enum { M_HELLO = 1, M_REGS, M_CLOCK, M_EMAC, M_SRAM, M_T7BEG, M_T7, M_T5BEG, M_T5END,
       M_ANN, M_PRB, M_UART, M_T5PROG, M_DONE = 15 };

extern volatile uint32_t probe_cfg[8];
extern volatile uint32_t exc_count, exc_fmt, exc_pc;
uint32_t probe_rd(uint32_t addr);
int32_t emac_mul(int32_t a, int32_t b);
void emac_loop(uint32_t n), muls_loop(uint32_t n), reg_loop(uint32_t n);
void ram_loop(uint32_t n, uint32_t addr);

#define LDR_UART (*(volatile uint32_t *)0x70af0c)   /* left by dsp_own's loader */

static inline void wd(void) { SWSR = 0x55; SWSR = 0xaa; }

/* ---- 32-bit tick counter on TIMER0: bus clock / 256, TCN0 is 16 bits ---- */
static uint32_t t_hi;
static uint16_t t_last;
static uint32_t ticks(void)
{
    uint16_t c = TCN0;
    if (c < t_last) t_hi += 0x10000;
    t_last = c;
    return t_hi + c;
}
static void timer_init(void)
{
    TMR0 = 0;
    TMR0 = 0xff03;                     /* PS 255, CLK = bus, free run, enabled */
    t_hi = 0;
    t_last = TCN0;
}

/* ---- results channel: one word per TX-FIFO-empty ---- */
static uint32_t tx_timeouts;
static void tx(uint32_t w)
{
    uint32_t spin = 0;
    while (!(ISTAT & ST_IIS2TXEMPTY)) {
        wd();
        if (++spin > 3000000) { tx_timeouts++; break; }
    }
    PDOR3 = w;
}
static void msg(uint32_t id, const uint32_t *p, uint32_t n)
{
    uint32_t h = 0x5D000000UL | (id << 16) | n, s = h, i;
    tx(0); tx(0);
    tx(SYNC);
    tx(h);
    for (i = 0; i < n; i++) { tx(p[i]); s += p[i]; }
    tx(s);
    tx(0); tx(0);
}

/* wait about n ms of bus ticks (no divide instruction: the 5253's is not
 * verified; >> 10 makes it 2.4 % long) */
static uint32_t tps = 231000;          /* ticks per second, replaced by the measurement */
static void wait_ms(uint32_t ms)
{
    uint32_t t0 = ticks(), n = (tps * ms) >> 10;
    while (ticks() - t0 < n) wd();
}

/* ---- T6: UART DSP -> main CPU ---- */
static void uart_test(uint32_t *res)
{
    uint32_t base = LDR_UART == 0 ? MBAR + 0x1c0 : LDR_UART == 1 ? MBAR + 0x200 : 0, i, sent = 0, to = 0;
    res[0] = LDR_UART;
    if (base) {
        REG8(base + 0x08) = 0x04;      /* UCR: transmitter on (receiver untouched) */
        for (i = 0; i < 32; i++) {
            uint32_t spin = 0;
            while (!(REG8(base + 0x04) & 0x04)) { wd(); if (++spin > 200000) break; }
            if (spin > 200000) { to++; continue; }
            REG8(base + 0x0c) = (uint8_t)(0xc0 + i);
            sent++;
            wait_ms(2);                /* paced: the main CPU polls its RX */
        }
    }
    res[1] = sent;
    res[2] = to;
}

/* ---- T3: clock, against the audio frame clock of the main CPU ---- */
static void clock_test(uint32_t *res)
{
    uint32_t n = 0, t0 = 0, t1, maxw = 0;
    ISTAT = ST_PDIR2UNOV;
    (void)PDIR2;
    while (n < 44100 + 1) {
        uint32_t w = 0;
        while (!(ISTAT & ST_PDIR2FULL)) { if (++w > 1000000) break; }
        if (w > 1000000) break;
        if (w > maxw) maxw = w;
        (void)PDIR2;
        if (n == 0) t0 = ticks();
        if ((n & 63) == 0) wd();
        n++;
        (void)ticks();                 /* keep the wrap detection fed */
    }
    t1 = ticks();
    res[0] = n - 1;                    /* frames timed */
    res[1] = t1 - t0;                  /* bus/256 ticks over them */
    res[2] = maxw;
    res[3] = PLLCR;
    if (n == 44101 && t1 - t0 > 1000) tps = t1 - t0;
    t0 = ticks(); reg_loop(1000000); res[4] = ticks() - t0;
}

/* ---- T4: EMAC present / right, and timings (4 x 100000 operations) ---- */
static void emac_test(uint32_t *res)
{
    uint32_t t0;
    int32_t r;
    exc_count = 0;
    r = emac_mul(1234, -567);
    res[0] = exc_count;
    res[1] = (uint32_t)r;              /* expected -699678 = 0xfff55322 */
    res[2] = exc_fmt;
    exc_count = 0;
    t0 = ticks(); emac_loop(100000); res[3] = ticks() - t0;
    res[4] = exc_count;
    t0 = ticks(); muls_loop(100000); res[5] = ticks() - t0;
    t0 = ticks(); reg_loop(400000);  res[6] = ticks() - t0;
    t0 = ticks(); ram_loop(100000, 0x710100); res[7] = ticks() - t0;   /* SRAM1 */
    t0 = ticks(); ram_loop(100000, 0x700500); res[8] = ticks() - t0;   /* SRAM0 */
}

/* ---- T2: SRAM pattern test (two passes), ranges free of code/stack ---- */
static const uint32_t ranges[][2] = {
    { 0x700400, 0x708000 },            /* SRAM0 below the loaders */
    { 0x710000, 0x720000 },            /* SRAM1 */
};
static void sram_test(void)
{
    uint32_t r, pass;
    for (r = 0; r < 2; r++) {
        uint32_t res[6] = { ranges[r][0], ranges[r][1], 0, 0, 0, 0 };
        for (pass = 0; pass < 2; pass++) {
            volatile uint32_t *p;
            uint32_t bad = 0;
            for (p = (volatile uint32_t *)ranges[r][0]; p < (volatile uint32_t *)ranges[r][1]; p++) {
                uint32_t a = (uint32_t)p;
                *p = pass ? ~(a * 2654435761UL) : a * 2654435761UL;
                if ((a & 0xfff) == 0) wd();
            }
            /* alias check is implicit: a mirror would overwrite earlier words */
            for (p = (volatile uint32_t *)ranges[r][0]; p < (volatile uint32_t *)ranges[r][1]; p++) {
                uint32_t a = (uint32_t)p, v = pass ? ~(a * 2654435761UL) : a * 2654435761UL;
                if (*p != v) { if (!bad && !res[4]) res[4] = a; bad++; }
                if ((a & 0xfff) == 0) wd();
            }
            res[2 + pass] = bad;
        }
        res[5] = exc_count;
        msg(M_SRAM, res, 6);
    }
}

/* ---- T7: are any DSP inputs wired to the SD card bus?  2.2 s window;
 * the main CPU leaves the card idle for the first second and reads it
 * continuously in the second.  Per register: changes and toggled bits in
 * each half (2.25 s window: second half 1.25 s). ---- */
static void sd_watch(void)
{
    static const uint32_t regs[] = { MBAR2 + 0x000, MBAR2 + 0x0b0, MBAR2 + 0x460, MBAR2 + 0x474,
                                     MBAR2 + 0x47c };
    uint32_t prev[5], tog[2][5], chg[2][5], i, t0, half = tps, end = (tps * 9) >> 2, res[21];
    for (i = 0; i < 5; i++) { prev[i] = REG32(regs[i]); tog[0][i] = tog[1][i] = chg[0][i] = chg[1][i] = 0; }
    msg(M_T7BEG, 0, 0);
    t0 = ticks();
    for (;;) {
        uint32_t el = ticks() - t0, h;
        if (el >= end) break;
        h = el >= half;
        for (i = 0; i < 5; i++) {
            uint32_t v = REG32(regs[i]);
            if (v != prev[i]) { tog[h][i] |= v ^ prev[i]; chg[h][i]++; prev[i] = v; }
        }
        wd();
    }
    for (i = 0; i < 5; i++) {
        res[4 * i] = tog[0][i]; res[4 * i + 1] = chg[0][i];
        res[4 * i + 2] = tog[1][i]; res[4 * i + 3] = chg[1][i];
    }
    res[20] = REG32(MBAR2 + 0x00c);   /* GPIO_FUNCTION (pin mux) */
    msg(M_T7, res, 21);
}

/* ---- T5: software audio processing, 6 s: out L = in R / 2, out R = in L / 2 ---- */
static void process_test(void)
{
    uint32_t n = 0, sec = 44100, frames = 6 * 44100, polls_min = 0xffffffffUL, polls_max = 0, polls_sum = 0, res[8], st;
    msg(M_T5BEG, 0, 0);
    ISTAT = ST_IIS2TXUNOV | ST_PDIR2UNOV;
    PDOR3 = 0; PDOR3 = 0;              /* two frames of slack in the TX FIFO */
    while (n < frames) {
        uint32_t w = 0, x;
        int32_t l, r;
        while (!(ISTAT & ST_PDIR2FULL)) { if (++w > 1000000) break; }
        if (w > 1000000) break;
        x = PDIR2;
        l = (int16_t)(x >> 16);
        r = (int16_t)x;
        PDOR3 = ((uint32_t)(r >> 1) << 16) | ((uint32_t)(l >> 1) & 0xffff);
        if (w < polls_min) polls_min = w;
        if (w > polls_max) polls_max = w;
        polls_sum += w;
        if ((n & 63) == 0) wd();
        n++;
        if (--sec == 0) {
            sec = 44100;          /* 1.08: progress once a second (keeps the main CPU's timer fed) */
            uint32_t pr[4];
            pr[0] = n; pr[1] = ISTAT; pr[2] = polls_max; pr[3] = tx_timeouts;
            msg(M_T5PROG, pr, 4);
            ISTAT = ST_IIS2TXUNOV | ST_PDIR2UNOV;
        }
    }
    st = ISTAT;
    res[0] = n;
    res[1] = polls_min;
    res[2] = polls_max;
    res[3] = polls_sum;
    res[4] = st;
    res[5] = (st & ST_IIS2TXUNOV) ? 1 : 0;
    res[6] = (st & ST_PDIR2UNOV) ? 1 : 0;
    t_last = TCN0;                     /* the loop did not feed ticks(): resync, lose < 1 wrap */
    res[7] = tx_timeouts;
    msg(M_T5END, res, 8);
}

/* ---- T1b: external addresses, each announced first ---- */
static void probe_addr(uint32_t a)
{
    uint32_t res[8], k;
    msg(M_ANN, &a, 1);
    wait_ms(30);                       /* let the announcement reach the main CPU */
    exc_count = 0;
    exc_fmt = 0;
    res[0] = a;
    for (k = 0; k < 4; k++) {
        res[3 + k] = probe_rd(a + 4 * k);
        wd();
    }
    res[1] = exc_count;
    res[2] = exc_fmt;
    res[7] = exc_pc;
    msg(M_PRB, res, 8);
}

void probe_main(void)
{
    uint32_t res[24], i, syp0, syp1;
    /* most telling first: main SDRAM signature (0x5F0000) and 0x0 */
    static const uint32_t ext[] = {
        0x005f0000, 0x00000000, 0x00800000, 0x01000000, 0x00010000, 0x00400000,
        0x10018400, 0x10000000, 0x20000000, 0x30000000, 0x50000000, 0x60000000,
        0x00720000, 0xc0000000, 0xe0000000, 0xffe00000, 0xfff00000,
    };
    uint32_t win_base[5], win_mask[5], nwin = 0, pass, done_mask = 0;

    exc_count = 0;
    timer_init();
    /* results channel: DSP IIS2 TX <- PDOR3 (TX FIFO reset, then running;
     * the first write takes it out of reset, UM 17-7 note 13) */
    IIS2CFG = 0x8b90;
    IIS2CFG = 0x8390;
    /* PDIR2 <- iis3RcvData (the main CPU's PDOR3 mix), full at 1 sample */
    DINCTL = (DINCTL & ~0x0000e238UL) | (5 << 3) | 0x200;
    DINCTL = DINCTL & ~0x200UL;

    syp0 = SYPCR;
    SYPCR = syp0 | 0x04;               /* bus monitor on if still writable (write-once) */
    syp1 = SYPCR;
    res[0] = 0x00011000;               /* probe version 1.10 */
    res[1] = LDR_UART;
    res[2] = syp0; res[3] = syp1;
    res[4] = RSR; res[5] = MPARK; res[6] = PLLCR; res[7] = IMR; res[8] = IPR;
    msg(M_HELLO, res, 9);

    /* T1a: chip selects, SDRAM controller, GPIO, as the loader left them */
    for (i = 0; i < 4; i++) {
        res[3 * i] = REG32(MBAR + 0x80 + 12 * i);     /* CSARn (upper 16 bits) */
        res[3 * i + 1] = REG32(MBAR + 0x84 + 12 * i); /* CSMRn */
        res[3 * i + 2] = REG32(MBAR + 0x88 + 12 * i); /* CSCRn (lower 16 bits) */
    }
    res[12] = REG32(MBAR + 0x100);     /* DCR */
    res[13] = REG32(MBAR + 0x108);     /* DACR0 */
    res[14] = REG32(MBAR + 0x10c);     /* DMR0 */
    res[15] = REG32(MBAR2 + 0x000);    /* GPIO_READ */
    res[16] = REG32(MBAR2 + 0x004);
    res[17] = REG32(MBAR2 + 0x008);
    res[18] = REG32(MBAR2 + 0x00c);
    res[19] = REG32(MBAR2 + 0x0b0);    /* GPIO1_READ */
    res[20] = REG32(MBAR2 + 0x0b4);
    res[21] = REG32(MBAR2 + 0x0b8);
    res[22] = REG32(MBAR2 + 0x0bc);
    res[23] = exc_count;
    msg(M_REGS, res, 24);
    /* windows the DSP decodes itself (5253RM ch. 10 / 7): chip selects
     * CSAR = base[31:16] in 15:0, CSMR = mask[31:16] in 31:16, V = bit 0;
     * SDRAM DACR0 base[31:18], DMR0 mask[31:18], V = bit 0 */
    for (i = 0; i < 4; i++)
        if (res[3 * i + 1] & 1) {
            win_base[nwin] = res[3 * i] << 16;
            win_mask[nwin] = (res[3 * i + 1] & 0xffff0000UL) | 0xffff;
            nwin++;
        }
    if (res[14] & 1) {
        win_base[nwin] = res[13] & 0xfffc0000UL;
        win_mask[nwin] = (res[14] & 0xfffc0000UL) | 0x3ffff;
        nwin++;
    }

    clock_test(res);   msg(M_CLOCK, res, 5);
    emac_test(res);    msg(M_EMAC, res, 9);
    sram_test();
    msg(M_UART, 0, 0); uart_test(res); msg(M_UART, res, 3);
    sd_watch();

    /* control: our own SRAM must read fine through probe_rd */
    probe_addr(0x700000);
    probe_addr(0x710000);
    /* pass 0: addresses inside a decoded window (safe); pass 1: the rest.
     * Without the bus monitor an access nobody answers never ends, so the
     * first such address is the last one of the run (it is announced). */
    /* 1.10: pass 1 dropped: 1.09 showed nobody answers outside CS0 (0x5F0000
     * hung the bus), so only addresses inside a decoded window are read */
    for (pass = 0; pass < 1; pass++)
        for (i = 0; i < sizeof ext / sizeof ext[0]; i++) {
            uint32_t k, in = 0;
            if (done_mask & (1UL << i)) continue;
            for (k = 0; k < nwin; k++)
                if ((ext[i] & ~win_mask[k]) == (win_base[k] & ~win_mask[k])) in = 1;
            if (pass == 0 && !in) continue;
            done_mask |= 1UL << i;
            probe_addr(ext[i]);
        }

    /* 1.08: T5 after T1, so a T5 stall cannot hide the address probes */
    process_test();

    res[0] = tx_timeouts;
    res[1] = exc_count;
    msg(M_DONE, res, 2);

    /* back to the hardware pass-through of dsp_own (IIS2 TX = IIS3 RcvData) */
    IIS2CFG = 0x8d90;
    IIS2CFG = 0x8590;
    for (i = 0;; i++) {
        wd();
        if ((i & 0x3ffff) == 0)
            REG32(MBAR2 + 0x004) ^= 2;  /* heartbeat */
    }
}
