/*
 * DSP effects runtime (kernel 1.44): runs on the effects DSP (MCF5253
 * family, 118.5 MHz, 128 KB SRAM), loaded at 0x70B000 by dsp_own's
 * second-stage loader.  It replaces the hardware pass-through of dsp_own:
 *
 *   main IIS2 TX (PDOR1 = effect send) -> DSP IIS3 RX -> PDIR2 -> here
 *   here -> PDOR3 -> DSP IIS2 TX -> main IIS3 RX (PDIR2, DMA1 = return)
 *
 * By blocks of BL frames (kernel 1.58; one frame a pass before).  (1.59) The link is an interrupt, "PDIR2
 * full" (secondary 1, level LINK_IPL, link_isr): each frame that comes in goes to a ring and the output ring's
 * frame for that slot goes to PDOR3 at once; a block that is complete is processed while the next one comes in.
 * The latency is 2 BL frames (2.2 ms), whatever the effect's load, and the main CPU measures it at boot with the
 * rest of the path.  Why an interrupt: on the unit the DSP's TX does not take a frame written late.  The 1.58
 * runtime polled the link between the module's stages (up to ~25 us after the frame came) and lost ~2,800 frames
 * a second while a module ran (`tu` in ECHOFIELD's CPU.LOG; the fritura on the return; none in pass-through, where
 * the loop looks at once), whatever the slack written ahead (3 or 5 frames) or the spacing of the reads.  The
 * 1.56 runtime wrote right after each read.  rt_main first silences what the DSP's resident loader left on (IMR,
 * INTPRI, the UARTs' interrupts) and points spurious requests at an rte: without it the first such image never
 * answered (`dspfx runtime NO`), as the kernel's hw_early_init learned at v0.41.
 * The effect is a module (fxapi.h) in FX_SLOT, called at 44100 / div Hz:
 * the input is averaged over div frames, the output linearly interpolated
 * back to 44.1 kHz.  A FXH_BLOCK module gets the BL / div frames at once and
 * calls host->io() (rt_io: the UARTs) between its stages; the others get them one by
 * one with rt_io() in between, every FX_IO_CYCLES (the UART's receiver holds three bytes).
 *
 * Commands arrive on the UART link (fxapi.h, FXC_*): rt_io() queues the
 * bytes (36 KB/s at most, ~40 a block), the loop reads them between blocks,
 * so a parameter never changes under a module at work.  A module image is
 * written straight into FX_SLOT while nothing runs (the return is silent).
 * Status (FX_STATS) goes back on the same UART, a byte every third block, an 83-byte
 * report about once a second (FXS_*); GPIO_OUT bit 1 toggles about every
 * 16384 frames (heartbeat, GPIO_INT_STAT bit 1 on the main CPU).
 *
 * Memory: VBR 0x700000, module FX_SLOT..FX_SLOT_END, pool B FX_SLOT_END..
 * 0x708000, host->work 0x708000..0x708400 (FX_WORK words: out of this program's 8 KB), loaders
 * 0x708400..0x70AB98 (+ scratch 0x70AF00; none runs again once this program does), this program
 * 0x70B000..0x70D000, the link's rings 0x70D000..0x70D600, stack ..0x70E000, pool A 0x70E000..0x720000 (72 KB,
 * across the SRAM0/SRAM1 boundary, which are contiguous).
 */
#include <stdint.h>
#include "fxapi.h"
#include "cfint.h"

#define REG8(a)  (*(volatile uint8_t  *)(a))
#define REG16(a) (*(volatile uint16_t *)(a))
#define REG32(a) (*(volatile uint32_t *)(a))
#define MBAR  0x40000000UL
#define MBAR2 0x80000000UL
#define SWSR     REG8 (MBAR + 0x003)
#define TMR0     REG16(MBAR + 0x140)
#define TCN0     REG16(MBAR + 0x14c)
#define TMR1     REG16(MBAR + 0x180)
#define TCN1     REG16(MBAR + 0x18c)                  /* (1.59) bus clock / 1: 59 MHz, the reads' spacing */
#define ISTAT    REG32(MBAR2 + 0x098)          /* read: status, write: clear */
#define PDOR3    REG32(MBAR2 + 0x074)
#define PDIR2    REG32(MBAR2 + 0x074)
#define IIS2CFG  REG32(MBAR2 + 0x014)
#define DINCTL   REG32(MBAR2 + 0x030)
#define GPIO_OUT REG32(MBAR2 + 0x004)
#define INTERRUPTEN REG32(MBAR2 + 0x094)
#define INTERRUPTEN3 REG32(MBAR2 + 0x0e4)
#define GPIO_INT_EN REG32(MBAR2 + 0x0c4)
#define INTPRI(n)   REG32(MBAR2 + 0x140 + 4 * (n))
#define INTPRI0     INTPRI(0)
#define INTBASE     REG8 (MBAR2 + 0x16b)
#define SPURVEC     REG8 (MBAR2 + 0x167)
#define IMR         REG32(MBAR + 0x044)
#define INT_PDIR2FULL 1                        /* secondary interrupt 1 (as the main CPU's audio.c) */
#define LINK_IPL      6
#define LINK_VEC      (64 + INT_PDIR2FULL)     /* INTBASE 64 */
#define ST_PDIR2FULL  (1UL << 1)
#define ST_PDIR2UNOV  (1UL << 10)
#define ST_IIS2TXUNOV (1UL << 29)
#define LDR_UART (*(volatile uint32_t *)0x70af0c)   /* left by dsp_own's loader */
#define UART0    (MBAR + 0x1c0)
#define UART1    (MBAR + 0x200)
#define USR(u)   REG8((u) + 0x04)                   /* bit 0 RXRDY, bit 2 TXRDY */
#define UCR(u)   REG8((u) + 0x08)
#define UBUF(u)  REG8((u) + 0x0c)
#define UIMR(u)  REG8((u) + 0x14)

#define RT_VER     1
#define POOL_A     0x70E000UL
#define POOL_A_END 0x720000UL
#define POOL_B     FX_SLOT_END
#define POOL_B_END 0x708000UL
#define XWORK      ((int32_t *)0x708000UL)   /* host->work, FX_WORK words */

extern volatile uint32_t exc_fmt, exc_pc;
void rt_main(void);
void rt_recover(void);
void spur_isr(void);

static const struct fx_module *mod;    /* 0 = none: the return is silent */
static uint32_t mode;                  /* FXM_* */
static uint32_t div = 1;
static int32_t y1l, y1r;               /* the effect's last output (the interpolation's start) */
static int32_t par[FX_NPARAM];
static uint32_t pset;                  /* parameters the main CPU set since the load */
static uint32_t pa, pb;                /* pool cursors */
static uint32_t resync;
static uint32_t uart_tx;

#define BL     FX_BLOCK                /* link frames a block: a multiple of every div */
#define RING   (4 * BL)                /* frames: a block at work, one coming in, two of output ahead */
/* (1.59) the rings at the stack's bottom (0x70D000..0x70D600, the stack keeps 2.5 KB): out of this program's 8 KB */
#define in_r  ((uint32_t *)0x70D000UL)
#define out_r ((uint32_t *)(0x70D000UL + 4 * RING))
/* (1.59) PDIR2 is never read twice within RD_SPACE bus cycles (2 us), as the 1.56 runtime (a frame a pass) never
 * did: a frame held is read when the interrupt comes back */
#define RD_SPACE 120
static uint16_t rd_t;
static volatile uint32_t io_n;         /* frames moved (link_isr) */
static uint32_t io_p;                  /* where in the rings: in_r filled, out_r sent up to there */
static uint32_t blk_n, blk_p;          /* frames processed (a multiple of BL), and where in in_r */
static uint8_t ub_r[256];              /* the UART's bytes, until the loop reads them */
static uint8_t ub_w, ub_rd;
static int32_t xb[2 * BL];             /* a block at the module's rate, in and out */
static int32_t xaux[BL];               /* FXH_MUX: the third send of the block (host->aux) */
static uint32_t mux_p;                 /* FXH_MUX: 1 = the pairs start one frame early (the previous block's last) */

#define TX_SLACK 3                     /* frames written ahead into the TX FIFO (of 6), as in 1.56 */

/* statistics: totals and this second's */
static uint32_t frames, ovr, und, stalls, cmd_ok, cmd_bad, faults, loads, fails, pool_used;
#ifdef FX_STATS                        /* load / peaks / reports: test build only */
static uint32_t sec, busy, ticks, maxbusy;
/* (1.59) the longest time between two looks at the link this second (TCN0 ticks, 4.3 us) and where it ended:
 * 1 the loop's top (after the way back up, the stats), 2 the block's look before the module, 3 the module's own
 * (host->io between its stages), 4 between commands */
static uint16_t io_t;
static uint32_t maxgap, gap_ph;
static uint32_t io_n0, held, und_io, und_ph;   /* frames read at the last report, reads held back, TX under/overruns
                                                * seen at a look (and the look's phase, the first of the second) */
static uint8_t io_ph;
#define IO_PH(p) (io_ph = (p))
static int32_t pk_il, pk_ir, pk_ol, pk_or;
static uint32_t rep[FXS_WORDS];
static int32_t rep_pos = -1;           /* byte being sent, -1 = idle */
/* (1.59) a byte every third block: at one a block (918 a second, 1.58) the main CPU's UART1 receiver (polled by the
 * audio task, a few bytes of FIFO) lost bytes and on the unit nearly every report failed its sum (rx_bad) */
static uint32_t rep_blk;
static uint32_t rep_sum;
#else
#define IO_PH(p) ((void)0)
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

/* (1.59) the link by interrupt ("PDIR2 full", level LINK_IPL): each frame that comes in goes to the ring and the
 * frame two blocks after it out to PDOR3 at once.  On the chip the DSP's TX did not take a frame written late: the
 * 1.58 runtime, polling between the module's stages (up to ~25 us after the frame came), lost frames all the time a
 * module ran (`tu` ~2,800 a second, the noise on the return; none in pass-through, where the loop looks at once;
 * the 1.56 runtime wrote right after each read).  The modules' host->io() is now only the UART. */
__attribute__((interrupt_handler)) void link_isr(void)
{
    uint32_t st = ISTAT, p;
    uint16_t t;
#ifdef FX_STATS
    if (st & ST_IIS2TXUNOV) {
        if (!und_io++) und_ph = io_ph;
        und++;
        ISTAT = ST_IIS2TXUNOV;
    }
#endif
    if (!(st & ST_PDIR2FULL)) return;
    t = TCN1;
    if ((uint16_t)(t - rd_t) < RD_SPACE) {
#ifdef FX_STATS
        held++;
#endif
        return;
    }
    rd_t = t;
    p = io_p;
    in_r[p] = PDIR2;
    PDOR3 = out_r[p];
    io_p = p + 1 < RING ? p + 1 : 0;
    io_n++;
}

/* the UART's bytes to their ring.  Called from a module's process() too (host->io): it touches nothing a module sees */
static __attribute__((noinline)) void rt_io(void)   /* one copy: the runtime's 8 KB (called through host->io too) */
{
#ifdef FX_STATS
    {
        uint16_t t = TCN0, g = (uint16_t)(t - io_t);
        io_t = t;
        if (g > maxgap) maxgap = g, gap_ph = io_ph;
    }
#endif
    while (USR(UART0) & 1) ub_r[ub_w++] = UBUF(UART0);
    while (USR(UART1) & 1) ub_r[ub_w++] = UBUF(UART1);
}

#ifdef FX_STATS
/* (1.59) canaries: what the module left of the pools gets a pattern at the load; each report counts the words
 * something changed since (the chip's block runtime: is anything writing into the DSP's SRAM behind its back?) */
static uint32_t cn_bad;
static inline uint32_t cn_val(uint32_t a) { return a * 2654435761UL ^ 0xa5a5a5a5UL; }
static void canary_range(uint32_t a, uint32_t e, int check)
{
    volatile uint32_t *p;
    for (p = (volatile uint32_t *)a; p < (volatile uint32_t *)e; p++) {
        if (!check) *p = cn_val((uint32_t)p);
        else {
            if (*p != cn_val((uint32_t)p)) cn_bad++;
            if (!((uint32_t)p & 0x1ff)) rt_io();   /* (a module that leaves most of the pools: 80 KB) */
        }
    }
}
static void canary_fill(void)
{
    canary_range(pb, POOL_B_END, 0);
    canary_range(pa, POOL_A_END, 0);
}
static void canary_check(void)
{
    if (!mod) return;
    canary_range(pb, POOL_B_END, 1);
    canary_range(pa, POOL_A_END, 1);
}
#endif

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
    h.io = rt_io;
    h.aux = xaux;
    h.work = XWORK;
    if (m->init(&h)) return -2;
    for (i = 0; i < m->nparams; i++)
        if (pset & (1UL << i)) m->set_param(i, par[i]);
    pool_used = (pa - POOL_A) + (pb - POOL_B);
#ifdef FX_STATS
    canary_fill();
#endif
    y1l = y1r = 0;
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
static __attribute__((noinline)) void snapshot(void)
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
        rep[FXS_POOL] = (gap_ph << 28) | ((maxgap > 0xfff ? 0xfff : maxgap) << 16) | ((pool_used >> 4) & 0xffff);
        rep[FXS_STALL] = (stalls & 0xffff) | (fails << 16);
        rep[FXS_IOFR] = io_n - io_n0;
        rep[FXS_HELD] = (held > 0xffffff ? 0xffffff : held) | (und_ph << 24);
        rep[FXS_UNDIO] = und_io;
        canary_check();
        rep[FXS_CANARY] = cn_bad;
        io_n0 = io_n;
        rep_pos = 0;
        rep_sum = 0;
    }
    busy = ticks = maxbusy = maxgap = held = und_io = und_ph = 0;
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

static inline uint32_t pack(int32_t l, int32_t r) { return ((uint32_t)l << 16) | ((uint32_t)r & 0xffff); }

static inline int32_t absv(int32_t x) { return x < 0 ? -x : x; }

#ifdef FX_STATS
static __attribute__((noinline)) void peaks(const uint32_t *p, int32_t *l, int32_t *r)
{
    uint32_t i;
    for (i = 0; i < BL; i++) {
        int32_t a = absv((int32_t)p[i] >> 16), b = absv((int16_t)p[i]);
        if (a > *l) *l = a;
        if (b > *r) *r = b;
    }
}
#endif

/* Q14 steps of the way back to 44.1 kHz (1 and 2 need no product) */
static const int16_t fq[FX_DIV_MAX + 1] = { 0, 16384, 8192, 5461, 4096 };

/* FXH_MUX at divider 2: which frame of each pair carries the tag (the kernel's pairs can slip by a frame at a send
 * resync); then the first frames to x, the second ones' L to xaux.  0 = the link does not carry it (the kernel's
 * duplicate frames): the caller averages */
static int demux(const uint32_t *in, uint32_t prev, int32_t *x)
{
    uint32_t i, t0 = 0, t1 = 0;
    for (i = 0; i < BL; i += 2) {
        t0 += (in[i + 1] & 0xffff) == FX_MUX_TAG;
        t1 += (in[i] & 0xffff) == FX_MUX_TAG;
    }
    if (t0 >= BL / 3) mux_p = 0;
    else if (t1 >= BL / 3) mux_p = 1;
    else return 0;
    for (i = 0; i < BL / 2; i++, x += 2) {
        uint32_t a = mux_p ? (i ? in[2 * i - 1] : prev) : in[2 * i], b = in[2 * i + 1 - mux_p];
        x[0] = (int32_t)a >> 16;
        x[1] = (int16_t)a;
        xaux[i] = (int32_t)b >> 16;
    }
    return 1;
}

/* one block of the link's frames, in to out (prev: the frame before in[0]) */
static void block(const uint32_t *in, uint32_t *out, uint32_t prev)
{
    uint32_t i, n;
    int32_t *x = xb;
    if (mode == FXM_THRU) {
        for (i = 0; i < BL; i++) out[i] = in[i];
        return;
    }
    if (!mod || mode == FXM_MUTE) {
        for (i = 0; i < BL; i++) out[i] = 0;
        return;
    }
    /* down to the module's rate: the mean of div frames */
    if (div == 2 && (mod->hflags & FXH_MUX) && demux(in, prev, x))
        n = BL / 2;
    else if (div == 2) {
        for (i = 0; i < BL / 2; i++) xaux[i] = 0;
        n = BL / 2;
        for (i = 0; i < n; i++, x += 2) {
            uint32_t a = *in++, b = *in++;
            x[0] = (((int32_t)a >> 16) + ((int32_t)b >> 16)) >> 1;
            x[1] = ((int32_t)(int16_t)a + (int16_t)b) >> 1;
        }
    } else {
        static const uint8_t cnt[FX_DIV_MAX + 1] = { 0, BL, BL / 2, BL / 3, BL / 4 };
        n = cnt[div];
        for (i = 0; i < n; i++) xaux[i] = 0;
        for (i = 0; i < n; i++, x += 2) {
            int32_t l = 0, r = 0;
            uint32_t k;
            for (k = 0; k < div; k++) { uint32_t a = *in++; l += (int32_t)a >> 16; r += (int16_t)a; }
            if (div == 3) { l = (l * 10923) >> 15; r = (r * 10923) >> 15; }
            else if (div == 4) { l >>= 2; r >>= 2; }
            x[0] = l;
            x[1] = r;
        }
    }
    IO_PH(2);
    rt_io();
    IO_PH(3);
    if (mod->hflags & FXH_BLOCK)
        mod->process(xb, xb, n);
    else
        for (i = 0, x = xb; i < n; i++, x += 2) {
            mod->process(x, x, 1);
            rt_io();
        }
    IO_PH(5);
    rt_io();
    /* back to 44.1 kHz: straight lines between the module's frames, a look at the link every 8 */
    {
        int32_t l0 = y1l, r0 = y1r;
        for (i = 0, x = xb; i < n; i++, x += 2) {
            if (i && !(i & 7)) rt_io();
            int32_t l = sat16(x[0]), r = sat16(x[1]), dl = l - l0, dr = r - r0;
            if (div == 2) *out++ = pack(l0 + (dl >> 1), r0 + (dr >> 1));
            else if (div > 2) {
                uint32_t k;
                int32_t f = 0;
                for (k = 1; k < div; k++) {
                    f = div == 3 && k == 2 ? 10923 : f + fq[div];
                    *out++ = pack(l0 + ((dl * f) >> 14), r0 + ((dr * f) >> 14));
                }
            }
            *out++ = pack(l, r);
            l0 = l;
            r0 = r;
        }
        y1l = l0;
        y1r = r0;
    }
}

/* after a load / rate change (pools cleared, the link not looked at for ms): start clean */
static void link_sync(void)
{
    uint32_t i;
    INTERRUPTEN = 0;
    while (ISTAT & ST_PDIR2FULL) (void)PDIR2;
    ISTAT = ST_PDIR2UNOV | ST_IIS2TXUNOV;
    for (i = 0; i < RING; i++) out_r[i] = 0;
    io_n = io_p = blk_n = blk_p = 0;
    for (i = 0; i < TX_SLACK; i++)     /* the TX FIFO's slack */
        PDOR3 = 0;
    rd_t = TCN1 - RD_SPACE;
    INTERRUPTEN = 1UL << INT_PDIR2FULL;
    __asm volatile ("move.w #0x2000,%%sr" ::: "memory");   /* (exc_catch and _start leave 0x2700) */
}

static void loop(void) __attribute__((noreturn));
static void loop(void)
{
    uint32_t spin = 0, hb = 0;
#ifdef FX_STATS
    uint16_t tprev = TCN0;
#endif
    link_sync();
    for (;;) {
        uint32_t n = io_n, st;
        IO_PH(1);
        rt_io();
        if (io_n == n) {
            if (++spin > 100000) { spin = 0; stalls++; wd(); }   /* no audio clock */
        } else spin = 0;
        while (ub_rd != ub_w) {                      /* (a load's bytes: no module at work) */
            rx(ub_r[ub_rd++]);
            if (resync) break;
            IO_PH(4);
            rt_io();                                 /* a set_param() can take thousands of cycles */
        }
        if (resync) {
            resync = 0;
            link_sync();
#ifdef FX_STATS
            tprev = TCN0;
#endif
            continue;
        }
        if (io_n - blk_n < BL) continue;
        {
            const uint32_t *in = in_r + blk_p;
            uint32_t *out = out_r + (blk_p < 2 * BL ? blk_p + 2 * BL : blk_p - 2 * BL);   /* sent two blocks later */
#ifdef FX_STATS
            uint16_t t0 = TCN0, t1;
            uint32_t bt;
#endif
            block(in, out, in_r[blk_p ? blk_p - 1 : RING - 1]);
            blk_n += BL;
            blk_p = blk_p + BL < RING ? blk_p + BL : 0;
            IO_PH(6);
            rt_io();
#ifdef FX_STATS
            peaks(in, &pk_il, &pk_ir);
            rt_io();
            peaks(out, &pk_ol, &pk_or);
            rt_io();
            t1 = TCN0;
            bt = (uint16_t)(t1 - t0);
            busy += bt;
            if (bt > maxbusy) maxbusy = bt;
            ticks += (uint16_t)(t1 - tprev);
            tprev = t1;
#endif
        }
        frames += BL;
        wd();
        st = ISTAT;
        if (st & ST_PDIR2UNOV) ovr++;
        if (st & ST_IIS2TXUNOV) und++;
        if (st & (ST_PDIR2UNOV | ST_IIS2TXUNOV)) ISTAT = st & (ST_PDIR2UNOV | ST_IIS2TXUNOV);
        if ((frames ^ hb) & 0x4000) { hb = frames; GPIO_OUT ^= 2; }     /* heartbeat */
#ifdef FX_STATS
        if (++rep_blk >= 3) {                       /* a byte every 144 frames (3.3 ms), as 1.56's every 128 */
            rep_blk = 0;
            report_byte();
        }
        sec += BL;
        if (sec >= 44100) { sec -= 44100; snapshot(); }
#endif
    }
}

#ifdef FX_BOOTCHECK
/* CHECK=1 builds, once at boot: the EMAC forms the modules use (cfint.h cf_q31, cf_q31p; in integer mode cf_imac2x2,
 * cf_imul2) against their C models on this chip.  The mismatches (255 at most) go to the main CPU as 'C' n ~n, eight times (dspfx_boot: BOOTCHECK). */
static __attribute__((cold, noinline)) int32_t q31_c(int32_t a, int32_t b) { return cf_q31_c(a, b); }
static __attribute__((cold, noinline)) void emac_check(void)
{
    uint32_t s = 0x9E3779B9u, bad = 0, i, m = cf_emac_frac();
    for (i = 0; i < 2000; i++) {
        int32_t v[4], y0, y1;
        uint32_t k;
        for (k = 0; k < 4; k++) {
            s ^= s << 13, s ^= s >> 17, s ^= s << 5;
            v[k] = (int32_t)s >> ((i >> k) & 1 ? (s >> 3) & 31 : 0);
            if (!(s & 0x700)) v[k] = (int32_t)((s & 0x800 ? 0x80000000u : 0x7fffffffu) >> ((s >> 12) & 1 ? 0 : 16));
        }
        bad += cf_q31(v[0], v[1]) != q31_c(v[0], v[1]);
        cf_q31p(v[0], v[2], v[3], v[1], &y0, &y1);
        bad += y0 != q31_c(v[0], v[2]) || y1 != q31_c(v[3], v[1]);
        if (!(i & 63)) wd();
    }
    cf_emac_int();
    for (i = 0; i < 2000; i++) {
        int32_t v[4], y0, y1;
        uint32_t k;
        for (k = 0; k < 4; k++) {
            s ^= s << 13, s ^= s >> 17, s ^= s << 5;
            v[k] = (int32_t)s >> ((s >> 3) & 31);
        }
        cf_imac2x2(v[0], v[1], v[2], v[3], v[3], v[0], v[1], v[2], &y0, &y1);
        bad += y0 != (int32_t)((uint32_t)v[0] * (uint32_t)v[1] + (uint32_t)v[2] * (uint32_t)v[3]);
        bad += y1 != (int32_t)((uint32_t)v[3] * (uint32_t)v[0] + (uint32_t)v[1] * (uint32_t)v[2]);
        cf_imul2(v[1], v[2], v[0], v[3], &y0, &y1);
        bad += y0 != (int32_t)((uint32_t)v[1] * (uint32_t)v[2]) || y1 != (int32_t)((uint32_t)v[0] * (uint32_t)v[3]);
        if (!(i & 63)) wd();
    }
    cf_emac_restore(m);
    if (bad > 255) bad = 255;
    for (i = 0; i < 24; i++) {
        while (!(USR(uart_tx) & 0x04)) wd();
        UBUF(uart_tx) = (uint8_t)(i % 3 == 0 ? 'C' : i % 3 == 1 ? bad : ~bad);
    }
}
#endif

void rt_main(void)
{
    uart_tx = LDR_UART == 1 ? UART1 : UART0;
    UCR(uart_tx) = 0x04;               /* transmitter on (receiver untouched) */
    TMR0 = 0;
    TMR0 = 0xff03;                     /* bus / 256, free run: ~231,000 ticks/s */
    TMR1 = 0;
    TMR1 = 0x0003;                     /* bus / 1, free run: the reads' spacing (RD_SPACE) */
    /* the link's interrupt (link_sync turns it on).  First silence whatever the DSP's resident loader left on, as
     * the kernel's hw_early_init does (from_scratch/ARCHITECTURE.md): the first 1.59 image lowered the mask with the
     * loader's sources still live and the runtime never answered (`dspfx runtime NO`).  Spurious requests (the
     * secondary controller's SPURVEC, and vector 24) return at once (rt_start.S spur_isr). */
    {
        uint32_t n;
        IMR = 0xffffffffUL;
        for (n = 0; n < 8; n++) INTPRI(n) = 0;
        INTERRUPTEN = 0;
        INTERRUPTEN3 = 0;
        GPIO_INT_EN = 0;
        UIMR(UART0) = 0;
        UIMR(UART1) = 0;
    }
    ((volatile uint32_t *)0x700000UL)[24] = (uint32_t)spur_isr;
    ((volatile uint32_t *)0x700000UL)[LINK_VEC] = (uint32_t)link_isr;
    SPURVEC = 24;
    INTBASE = 64;
    INTPRI0 = (uint32_t)LINK_IPL << (4 * INT_PDIR2FULL);
    /* return: DSP IIS2 TX <- PDOR3 (FIFO reset, then running) */
    IIS2CFG = 0x8b90;
    IIS2CFG = 0x8390;
    /* PDIR2 <- iis3RcvData (the main CPU's send), full at 1 sample */
    DINCTL = (DINCTL & ~0x0000e238UL) | (5 << 3) | 0x200;
    DINCTL = DINCTL & ~0x200UL;
    cf_emac_clear();                   /* the accumulators hold anything at reset: the modules' forms take them as 0
                                        * (the chip's CHECK build: "dsp emac 3 bad", ACC0 ACC2 ACC1 at their first use) */
#ifdef FX_BOOTCHECK
    emac_check();
#endif
    mode = FXM_THRU;                   /* until the main CPU says otherwise (latency check) */
    div = 1;
    loop();
}

void rt_recover(void)
{
    faults++;
    cf_emac_clear();                   /* (a fault may leave a product in an accumulator) */
    mod = 0;
    rs = 0;
    resync = 1;
    loop();
}
