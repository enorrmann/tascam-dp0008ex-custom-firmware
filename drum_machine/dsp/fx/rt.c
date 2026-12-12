/*
 * DSP effects runtime (kernel 1.44): runs on the effects DSP (MCF5253
 * family, 118.5 MHz, 128 KB SRAM), loaded at 0x70B000 by dsp_own's
 * second-stage loader.  It replaces the hardware pass-through of dsp_own:
 *
 *   main IIS2 TX (PDOR1 = effect send) -> DSP IIS3 RX -> PDIR2 -> here
 *   here -> PDOR3 -> DSP IIS2 TX -> main IIS3 RX (PDIR2, DMA1 = return)
 *
 * One frame per loop pass, polled on "PDIR2 full" (the I/O of the 1.07
 * probe, T5): read the send, write the frame computed on the previous pass
 * (one frame of latency), run the effect.  The effect is a module (fxapi.h)
 * in FX_SLOT, called at 44100 / div Hz: the input is averaged over div
 * frames, the output linearly interpolated back to 44.1 kHz.
 *
 * Commands arrive on the UART link (fxapi.h, FXC_*), polled every frame
 * (36 KB/s at most, less than one byte per frame).  A module image is
 * written straight into FX_SLOT while nothing runs (the return is silent).
 * Status goes back on the same UART, one byte every 128 frames, a 67-byte
 * report about once a second (FXS_*); GPIO_OUT bit 1 toggles every 16384
 * frames (heartbeat, GPIO_INT_STAT bit 1 on the main CPU).
 *
 * Memory: VBR 0x700000, module FX_SLOT..FX_SLOT_END, pool B FX_SLOT_END..
 * 0x708000, loaders 0x708400..0x70AB98 (+ scratch 0x70AF00), this program
 * 0x70B000..0x70D000, stack ..0x70E000, pool A 0x70E000..0x720000 (72 KB,
 * across the SRAM0/SRAM1 boundary, which are contiguous).
 */
#include <stdint.h>
#include "fxapi.h"

#define REG8(a)  (*(volatile uint8_t  *)(a))
#define REG16(a) (*(volatile uint16_t *)(a))
#define REG32(a) (*(volatile uint32_t *)(a))
#define MBAR  0x40000000UL
#define MBAR2 0x80000000UL
#define SWSR     REG8 (MBAR + 0x003)
#define TMR0     REG16(MBAR + 0x140)
#define TCN0     REG16(MBAR + 0x14c)
#define ISTAT    REG32(MBAR2 + 0x098)          /* read: status, write: clear */
#define PDOR3    REG32(MBAR2 + 0x074)
#define PDIR2    REG32(MBAR2 + 0x074)
#define IIS2CFG  REG32(MBAR2 + 0x014)
#define DINCTL   REG32(MBAR2 + 0x030)
#define GPIO_OUT REG32(MBAR2 + 0x004)
#define ST_PDIR2FULL  (1UL << 1)
#define ST_PDIR2UNOV  (1UL << 10)
#define ST_IIS2TXUNOV (1UL << 29)
#define LDR_UART (*(volatile uint32_t *)0x70af0c)   /* left by dsp_own's loader */
#define UART0    (MBAR + 0x1c0)
#define UART1    (MBAR + 0x200)
#define USR(u)   REG8((u) + 0x04)                   /* bit 0 RXRDY, bit 2 TXRDY */
#define UCR(u)   REG8((u) + 0x08)
#define UBUF(u)  REG8((u) + 0x0c)

#define RT_VER     1
#define POOL_A     0x70E000UL
#define POOL_A_END 0x720000UL
#define POOL_B     FX_SLOT_END
#define POOL_B_END 0x708000UL

extern volatile uint32_t exc_fmt, exc_pc;
void rt_main(void);
void rt_recover(void);

static const struct fx_module *mod;    /* 0 = none: the return is silent */
static uint32_t mode;                  /* FXM_* */
static uint32_t div = 1, ph;
static int32_t acc_l, acc_r, y0l, y0r, y1l, y1r;
static int32_t par[FX_NPARAM];
static uint32_t pset;                  /* parameters the main CPU set since the load */
static uint32_t pa, pb;                /* pool cursors */
static uint32_t out_w, resync;
static uint32_t uart_tx;

/* statistics: totals and this second's */
static uint32_t frames, ovr, und, stalls, cmd_ok, cmd_bad, faults, loads, fails, pool_used;
#ifdef FX_STATS                        /* load / peaks / reports: test build only */
static uint32_t sec, busy, ticks, maxbusy;
static int32_t pk_il, pk_ir, pk_ol, pk_or;
static uint32_t rep[FXS_WORDS];
static int32_t rep_pos = -1;           /* byte being sent, -1 = idle */
static uint32_t rep_sum;
#endif

static inline void wd(void) { SWSR = 0x55; SWSR = 0xaa; }

static inline int32_t sat16(int32_t x) { return x > 32767 ? 32767 : x < -32768 ? -32768 : x; }

/* the smaller pool (B) first: small lines fill it and the big pool keeps
 * one large block for the module that asks avail() last (a delay line) */
static void *rt_alloc(uint32_t n)
{
    uint32_t p, *w, *e;
    n = (n + 3) & ~3UL;
    if (pb + n <= POOL_B_END) { p = pb; pb += n; }
    else if (pa + n <= POOL_A_END) { p = pa; pa += n; }
    else return 0;
    for (w = (uint32_t *)p, e = (uint32_t *)(p + n); w < e; w++) {
        *w = 0;
        if (((uint32_t)w & 0x3fff) == 0) wd();
    }
    return (void *)p;
}

static uint32_t rt_avail(void)
{
    uint32_t a = POOL_A_END - pa, b = POOL_B_END - pb;
    return a > b ? a : b;
}

static const uint32_t rate_of[FX_DIV_MAX + 1] = { 0, 44100, 22050, 14700, 11025 };

/* the image in FX_SLOT: check, clear its bss, init, replay the parameters */
static int start_module(void)
{
    const struct fx_module *m = (const struct fx_module *)FX_SLOT;
    struct fx_host h;
    uint32_t *p, i;
    mod = 0;
    if (m->magic != FX_MAGIC || m->api != FX_API || m->bss_end > FX_SLOT_END || div < m->min_div ||
        m->image_end > m->bss_end || m->image_end < FX_SLOT + sizeof *m || (m->bss_end & 3) ||
        (m->image_end & 3) || m->nparams > FX_NPARAM)
        return -1;
    for (p = (uint32_t *)m->image_end; p < (uint32_t *)m->bss_end; p++)
        *p = 0;
    pa = POOL_A;
    pb = POOL_B;
    h.fs = rate_of[div];
    h.div = div;
    h.alloc = rt_alloc;
    h.avail = rt_avail;
    h.pool_a = POOL_A_END - POOL_A;
    h.pool_b = POOL_B_END - POOL_B;
    if (m->init(&h)) return -2;
    for (i = 0; i < m->nparams; i++)
        if (pset & (1UL << i)) m->set_param(i, par[i]);
    pool_used = (pa - POOL_A) + (pb - POOL_B);
    acc_l = acc_r = y0l = y0r = y1l = y1r = 0;
    ph = 0;
    mod = m;
    return 0;
}

static void exec(uint32_t cmd, const uint8_t *d, uint32_t n)
{
    switch (cmd) {
    case FXC_LOAD:
        pset = 0;
        if (start_module()) fails++; else loads++;
        resync = 1;
        break;
    case FXC_PARAM:
        if (n >= 3 && d[0] < FX_NPARAM) {
            int32_t v = (int16_t)((d[1] << 8) | d[2]);
            par[d[0]] = v;
            pset |= 1UL << d[0];
            if (mod && d[0] < mod->nparams) mod->set_param(d[0], v);
        }
        break;
    case FXC_RATE:
        if (n >= 1 && d[0] >= 1 && d[0] <= FX_DIV_MAX && d[0] != div) {
            div = d[0];
            if (mod && start_module()) fails++;
            resync = 1;
        }
        break;
    case FXC_MODE:
        if (n >= 1 && d[0] <= FXM_THRU) mode = d[0];
        break;
    }
}

/* ---- command receiver ---- */
static uint32_t rs, rcmd, rlen, rk, rsum, rgot;
static uint8_t rbuf[16];

static void rx(uint32_t b)
{
    switch (rs) {
    case 0: rs = b == 0xa5; return;
    case 1: rs = b == 0x5a ? 2 : b == 0xa5; return;
    case 2: rs = b == 0x46 ? 3 : b == 0xa5; return;
    case 3: rcmd = b; rsum = b; rs = 4; return;
    case 4: rlen = b << 8; rsum += b; rs = 5; return;
    case 5:
        rlen |= b;
        rsum += b;
        rk = 0;
        if (rcmd == FXC_LOAD) {
            if (rlen < sizeof(struct fx_module) || rlen > FX_SLOT_END - FX_SLOT) { rs = 0; cmd_bad++; return; }
            mod = 0;                   /* the slot is being overwritten */
        } else if (rlen > sizeof rbuf) {
            rs = 0; cmd_bad++; return;
        }
        rs = rlen ? 6 : 7;
        return;
    case 6:
        if (rcmd == FXC_LOAD) ((volatile uint8_t *)FX_SLOT)[rk] = (uint8_t)b;
        else rbuf[rk] = (uint8_t)b;
        rsum += b;
        if (++rk == rlen) rs = 7;
        return;
    case 7: rgot = b << 8; rs = 8; return;
    default:
        rs = 0;
        if (((rgot | b) & 0xffff) == (rsum & 0xffff)) { cmd_ok++; exec(rcmd, rbuf, rlen); }
        else { cmd_bad++; if (rcmd == FXC_LOAD) fails++; }
        return;
    }
}

#ifdef FX_STATS
/* ---- status report ---- */
static void snapshot(void)
{
    if (rep_pos < 0) {
        const struct fx_module *m = mod;
        rep[FXS_VER] = 0x52540000UL | RT_VER;
        rep[FXS_STATE] = (m ? 1 : 0) | (mode << 1) | (div << 8) | ((faults & 0xff) << 16) | (loads << 24);
        rep[FXS_FRAMES] = frames;
        rep[FXS_BUSY] = busy;
        rep[FXS_TICKS] = ticks;
        rep[FXS_MAXBUSY] = maxbusy;
        rep[FXS_OVR] = ovr;
        rep[FXS_UND] = und;
        rep[FXS_INPK] = ((uint32_t)pk_il << 16) | (uint32_t)pk_ir;
        rep[FXS_OUTPK] = ((uint32_t)pk_ol << 16) | (uint32_t)pk_or;
        rep[FXS_CMDS] = (cmd_ok << 16) | (cmd_bad & 0xffff);
        rep[FXS_EXCFMT] = exc_fmt;
        rep[FXS_EXCPC] = exc_pc;
        rep[FXS_NAME] = m ? ((uint32_t)(uint8_t)m->name[0] << 24) | ((uint32_t)(uint8_t)m->name[1] << 16) |
                            ((uint32_t)(uint8_t)m->name[2] << 8) | (uint8_t)m->name[3] : 0;
        rep[FXS_POOL] = pool_used;
        rep[FXS_STALL] = (stalls & 0xffff) | (fails << 16);
        rep_pos = 0;
        rep_sum = 0;
    }
    busy = ticks = maxbusy = 0;
    pk_il = pk_ir = pk_ol = pk_or = 0;
}

static void report_byte(void)
{
    uint32_t b;
    if (rep_pos < 0 || !(USR(uart_tx) & 0x04)) return;
    if (rep_pos == 0) b = 'D';
    else if (rep_pos == 1) b = 'S';
    else if (rep_pos < 2 + 4 * FXS_WORDS) {
        uint32_t k = (uint32_t)rep_pos - 2;
        b = (rep[k >> 2] >> (24 - 8 * (k & 3))) & 0xff;
        rep_sum += b;
    } else {
        b = rep_sum & 0xff;
        rep_pos = -2;                  /* -> -1 below */
    }
    UBUF(uart_tx) = (uint8_t)b;
    rep_pos++;
}

#endif

/* Q14 interpolation weights, [div][phase after the frame] */
static const int16_t fq[FX_DIV_MAX + 1][FX_DIV_MAX] = {
    { 0 }, { 16384 }, { 8192, 16384 }, { 5461, 10923, 16384 }, { 4096, 8192, 12288, 16384 },
};

static inline int32_t absv(int32_t x) { return x < 0 ? -x : x; }

static void loop(void) __attribute__((noreturn));
static void loop(void)
{
#ifdef FX_STATS
    uint16_t tprev;
#endif
    ISTAT = ST_PDIR2UNOV | ST_IIS2TXUNOV;
    PDOR3 = 0; PDOR3 = 0; PDOR3 = 0;   /* three frames of slack in the TX FIFO */
#ifdef FX_STATS
    tprev = TCN0;
#endif
    for (;;) {
        uint32_t spin = 0, x, st;
#ifdef FX_STATS
        uint32_t bt;
        uint16_t t0, t1;
#endif
        int32_t l, r, ol, orr;
        while (!(ISTAT & ST_PDIR2FULL))
            if (++spin > 300000) { spin = 0; stalls++; wd(); }
        x = PDIR2;
        PDOR3 = out_w;
        l = (int16_t)(x >> 16);
        r = (int16_t)x;
#ifdef FX_STATS
        t0 = TCN0;
        if (absv(l) > pk_il) pk_il = absv(l);
        if (absv(r) > pk_ir) pk_ir = absv(r);
#endif
        if (mode == FXM_THRU) {
            ol = l; orr = r;
        } else if (!mod || mode == FXM_MUTE) {
            ol = orr = 0;
            ph = 0; acc_l = acc_r = 0;
        } else {
            acc_l += l;
            acc_r += r;
            if (++ph >= div) {
                int32_t io[2];
                ph = 0;
                if (div == 1)      { io[0] = acc_l;      io[1] = acc_r; }
                else if (div == 2) { io[0] = acc_l >> 1; io[1] = acc_r >> 1; }
                else if (div == 4) { io[0] = acc_l >> 2; io[1] = acc_r >> 2; }
                else               { io[0] = (acc_l * 10923) >> 15; io[1] = (acc_r * 10923) >> 15; }
                acc_l = acc_r = 0;
                mod->process(io, io, 1);
                y0l = y1l; y0r = y1r;
                y1l = sat16(io[0]); y1r = sat16(io[1]);
            }
            ol = y0l + (((y1l - y0l) * fq[div][ph]) >> 14);
            orr = y0r + (((y1r - y0r) * fq[div][ph]) >> 14);
        }
#ifdef FX_STATS
        if (absv(ol) > pk_ol) pk_ol = absv(ol);
        if (absv(orr) > pk_or) pk_or = absv(orr);
#endif
        out_w = ((uint32_t)ol << 16) | ((uint32_t)orr & 0xffff);
        while (USR(UART0) & 1) rx(UBUF(UART0));
        while (USR(UART1) & 1) rx(UBUF(UART1));
        if (resync) {                  /* after a load / rate change (pools cleared): start clean */
            resync = 0;
            while (ISTAT & ST_PDIR2FULL) (void)PDIR2;
            ISTAT = ST_PDIR2UNOV | ST_IIS2TXUNOV;
            PDOR3 = 0; PDOR3 = 0;
#ifdef FX_STATS
            tprev = t0 = TCN0;
#endif
        }
#ifdef FX_STATS                        /* load measurement: test build only */
        t1 = TCN0;
        bt = (uint16_t)(t1 - t0);
        busy += bt;
        if (bt > maxbusy) maxbusy = bt;
        ticks += (uint16_t)(t1 - tprev);
        tprev = t1;
#endif
        frames++;
        if ((frames & 63) == 0) {
            wd();
            st = ISTAT;
            if (st & ST_PDIR2UNOV) ovr++;
            if (st & ST_IIS2TXUNOV) und++;
            if (st & (ST_PDIR2UNOV | ST_IIS2TXUNOV)) ISTAT = st & (ST_PDIR2UNOV | ST_IIS2TXUNOV);
            if ((frames & 0x3fff) == 0) GPIO_OUT ^= 2;     /* heartbeat */
#ifdef FX_STATS
            if ((frames & 127) == 0) report_byte();
#endif
        }
#ifdef FX_STATS
        if (++sec == 44100) { sec = 0; snapshot(); }
#endif
    }
}

void rt_main(void)
{
    uart_tx = LDR_UART == 1 ? UART1 : UART0;
    UCR(uart_tx) = 0x04;               /* transmitter on (receiver untouched) */
    TMR0 = 0;
    TMR0 = 0xff03;                     /* bus / 256, free run: ~231,000 ticks/s */
    /* return: DSP IIS2 TX <- PDOR3 (FIFO reset, then running) */
    IIS2CFG = 0x8b90;
    IIS2CFG = 0x8390;
    /* PDIR2 <- iis3RcvData (the main CPU's send), full at 1 sample */
    DINCTL = (DINCTL & ~0x0000e238UL) | (5 << 3) | 0x200;
    DINCTL = DINCTL & ~0x200UL;
    mode = FXM_THRU;                   /* until the main CPU says otherwise (latency check) */
    div = 1;
    loop();
}

void rt_recover(void)
{
    faults++;
    mod = 0;
    rs = 0;
    resync = 1;
    loop();
}
