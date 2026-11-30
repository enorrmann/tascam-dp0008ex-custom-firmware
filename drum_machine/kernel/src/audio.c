/*
 * Audio output HAL (see audio.h), DMA version (kernel 1.04).
 *
 * Signal path (MCF5249 UM ch. 14 and 17.5; ARCHITECTURE.md §3):
 *
 *   render task ──▶ out_blk[] (SRAM1) ──DMA0──▶ PDOR3 ─┬─▶ IIS1 TX ─▶ codec DAC
 *                                                       └─▶ IIS2 TX ─▶ DSP IIS3 RX
 *   DSP IIS2 TX ─▶ IIS3 RX ─▶ PDIR2 ──DMA1──▶ in_blk[] (SRAM1) ─▶ return / peaks
 *
 * PDOR3 and PDIR2 are the only audio FIFOs the DMA can serve (UM 17.5):
 * one long word = 16-bit left (31:16) + 16-bit right (15:0), Table 17-28.
 * DMA0 runs on "PDOR3 FIFO empty" (DMACONFIG bit 0 = 1, DMAROUTE byte 0 =
 * 0x80), cycle-steal, one 16-byte line (4 frames) per request, the way
 * Rockbox drives the same chip.  DMA1 runs on "PDIR2 full" (DMACONFIG
 * bit 1 = 0, DMAROUTE byte 1 = 0x81), one long word per request.
 *
 * Each channel moves one block of BLK frames and interrupts when done:
 * ~345 interrupts per second each, against 11,025 of the old TX-empty
 * interrupt (which took ~8 % of the CPU and ~17 % of a long SD read).
 * DMA0's interrupt is level 7 (never masked, so the next block is always
 * chained in time; it must never call FreeRTOS).  DMA1's is level 6.
 * The DSP keeps getting the same mix it got before (through PDOR3 instead
 * of PDOR1) and what it sends back is in in_blk[]: an effects return, or,
 * later, the processed master (see ARCHITECTURE.md §5.4).
 *
 * Back end "null": if DMA0 never completes a block, a task renders in
 * real time and discards the result (engine and sequencer keep running).
 */
#include <string.h>
#include "kernel.h"
#include "audio.h"
#include "dsp.h"
#include "FreeRTOS.h"
#include "task.h"

#define BLK      128                     /* frames per DMA block (512 B) */
#define NBLK     8                       /* output blocks, power of two */
#define QBLK     4                       /* blocks kept rendered ahead of the one playing (512 frames) */
#define NIBLK    8                       /* input blocks, power of two */
#define CHUNK    64                      /* frames per render call */

#define DMA_OUT  0
#define DMA_IN   1
#define DCR_OUT  (DCR_INT | DCR_EEXT | DCR_CS | DCR_AA | DCR_SINC | DCR_SSIZE(3) | DCR_DSIZE(0))
#define DCR_IN   (DCR_INT | DCR_EEXT | DCR_CS | DCR_SSIZE(0) | DCR_DINC | DCR_DSIZE(0))
#define DMA_OUT_LEVEL 7                  /* autovector 31 */
#define DMA_IN_LEVEL  6                  /* autovector 30 */

/* SRAM1: the only on-chip RAM the DMA reaches (UM 6.1) */
static uint32_t out_blk[NBLK][BLK] SRAM1_BSS;
static uint32_t silence[BLK] SRAM1_BSS;
static uint32_t in_blk[NIBLK][BLK] SRAM1_BSS;

static audio_render_fn render;
static void *render_ctx;
static uint32_t rate = 44100;
static volatile uint32_t frames_total, load_pct, overruns;
static volatile int running;
static TaskHandle_t task;
/* The audio task's stack is in SRAM0: every call, spill and local of the
 * render path goes there, and the SDRAM is slow (0.58: half the render time). */
#define AUDIO_STACK_WORDS 768
static StackType_t audio_stack[AUDIO_STACK_WORDS] SRAM_DATA;
static StaticTask_t audio_tcb;
static int hw;                           /* 1 = DMA0 completes blocks */
static int b24;
int audio_step;                          /* start-up step that made DMA0 run (3 = none) */                          /* MPARK BCR24BIT */

/* shared with the interrupts: block counters (monotonic) */
static volatile uint32_t o_head SRAM_DATA;   /* output blocks rendered (task) */
static volatile uint32_t o_tail SRAM_DATA;   /* output blocks handed to DMA0 (ISR) */
static volatile uint32_t i_head SRAM_DATA;   /* input blocks completed by DMA1 (ISR) */
static uint32_t i_tail;                      /* input blocks looked at (task) */
volatile uint32_t audio_irqs SRAM_DATA, audio_underruns SRAM_DATA;
volatile uint32_t audio_txerr, audio_dmaerr SRAM_DATA, audio_in_irqs SRAM_DATA, audio_kicks;
volatile uint32_t audio_render_max_us, audio_render_sum_us, audio_render_n;   /* per CHUNK, diag */
volatile int32_t audio_in_peak[4];           /* [0..1] unused (no PDIR1 any more); [2..3] DSP return L/R, << 16 */

/* capture (diagnostic): output words when rendered, DSP return when received
 * (not time aligned: the return lags by the queue, ~QBLK+1 blocks) */
int32_t cap_out[CAP_N], cap_in1[CAP_N], cap_in3[CAP_N];
static volatile uint32_t cap_pos = CAP_N, cap_ipos = CAP_N;   /* CAP_N = idle, CAP_N + 1 = armed */

/* raw tap of the DSP return (DSP probe): every word DMA1 brings in */
static uint32_t *tap_buf;
static uint32_t tap_mask;
static volatile uint32_t tap_w;

/* test tone (system menu): overrides the render callback */
static volatile uint32_t tone_left;
volatile int audio_tone_left_only;       /* DSP probe: right channel silent */
static uint32_t tone_phase, tone_inc;
static const int16_t sine256[257] = { 0,804,1608,2410,3212,4011,4808,5602,6393,7179,7962,8739,9512,10278,11039,11793,12539,13279,14010,14732,15446,16151,16846,17530,18204,18868,19519,20159,20787,21403,22005,22594,23170,23731,24279,24811,25329,25832,26319,26790,27245,27683,28105,28510,28898,29268,29621,29956,30273,30571,30852,31113,31356,31580,31785,31971,32137,32285,32412,32521,32609,32678,32728,32757,32767,32757,32728,32678,32609,32521,32412,32285,32137,31971,31785,31580,31356,31113,30852,30571,30273,29956,29621,29268,28898,28510,28105,27683,27245,26790,26319,25832,25329,24811,24279,23731,23170,22594,22005,21403,20787,20159,19519,18868,18204,17530,16846,16151,15446,14732,14010,13279,12539,11793,11039,10278,9512,8739,7962,7179,6393,5602,4808,4011,3212,2410,1608,804,0,-804,-1608,-2410,-3212,-4011,-4808,-5602,-6393,-7179,-7962,-8739,-9512,-10278,-11039,-11793,-12539,-13279,-14010,-14732,-15446,-16151,-16846,-17530,-18204,-18868,-19519,-20159,-20787,-21403,-22005,-22594,-23170,-23731,-24279,-24811,-25329,-25832,-26319,-26790,-27245,-27683,-28105,-28510,-28898,-29268,-29621,-29956,-30273,-30571,-30852,-31113,-31356,-31580,-31785,-31971,-32137,-32285,-32412,-32521,-32609,-32678,-32728,-32757,-32767,-32757,-32728,-32678,-32609,-32521,-32412,-32285,-32137,-31971,-31785,-31580,-31356,-31113,-30852,-30571,-30273,-29956,-29621,-29268,-28898,-28510,-28105,-27683,-27245,-26790,-26319,-25832,-25329,-24811,-24279,-23731,-23170,-22594,-22005,-21403,-20787,-20159,-19519,-18868,-18204,-17530,-16846,-16151,-15446,-14732,-14010,-13279,-12539,-11793,-11039,-10278,-9512,-8739,-7962,-7179,-6393,-5602,-4808,-4011,-3212,-2410,-1608,-804,0 };   /* sin, Q15, +1 wrap entry */

/* ---------------------------------------------------------------- */
/* DMA channel helpers */

static inline __attribute__((always_inline)) void set_bcr(int ch, uint32_t bytes)
{
    if (b24) BCR_DMA(ch) = bytes;
    else     REG16(MBAR + 0x30c + 0x40 * ch) = (uint16_t)bytes;
}

static inline __attribute__((always_inline)) uint32_t get_bcr(int ch)
{
    return b24 ? (BCR_DMA(ch) & 0xffffff) : REG16(MBAR + 0x30c + 0x40 * ch);
}

/* Reload a channel with the next block.  DCR goes to 0 first: with EEXT
 * still set and BCR = 0 a pending request would end in a configuration
 * error (UM 14.4.4).  No START: the FIFO request (a level) starts it, and
 * a forced line into a FIFO that still holds 4 frames could overflow it. */
SRAM_CODE __attribute__((interrupt_handler)) void audio_dma_out_isr(void)
{
    uint32_t t = o_tail;
    const uint32_t *p;
    uint8_t s = DSR_DMA(DMA_OUT);
    DCR_DMA(DMA_OUT) = 0;
    DSR_DMA(DMA_OUT) = DSR_DONE;             /* clears status and the interrupt */
    if (s & (DSR_CE | DSR_BES | DSR_BED))
        audio_dmaerr++;
    if (o_head != t) {
        p = out_blk[t & (NBLK - 1)];
        o_tail = t + 1;
    } else {
        p = silence;
        audio_underruns += BLK;
    }
    SAR_DMA(DMA_OUT) = (uint32_t)p;
    set_bcr(DMA_OUT, BLK * 4);
    DCR_DMA(DMA_OUT) = DCR_OUT;
    audio_irqs++;
}

SRAM_CODE __attribute__((interrupt_handler)) void audio_dma_in_isr(void)
{
    uint32_t h = i_head + 1;
    uint8_t s = DSR_DMA(DMA_IN);
    DCR_DMA(DMA_IN) = 0;
    DSR_DMA(DMA_IN) = DSR_DONE;
    if (s & (DSR_CE | DSR_BES | DSR_BED))
        audio_dmaerr++;
    i_head = h;                              /* block h-1 is complete */
    DAR_DMA(DMA_IN) = (uint32_t)in_blk[h & (NIBLK - 1)];
    set_bcr(DMA_IN, BLK * 4);
    DCR_DMA(DMA_IN) = DCR_IN;
    audio_in_irqs++;
}

/* FUN_ffe01234 values, except the transmitters' TXSOURCE (bits 10:8):
 * IIS1 (codec DAC) and IIS2 (to the DSP) both = 011 PDOR3 (UM Table 17-7).
 * PDIR2 = iis3RcvData (the DSP's output), DataInControl bits 13,5:3 = 0101
 * (Table 17-25), full request at 1 sample.  PDIR1 / PDIR3 stay as before
 * but nobody reads them. */
static void iis_config(void)
{
    IIS1CONFIG = 0x6390 | 0x800;             /* TX FIFO reset */
    IIS2CONFIG = 0x8390 | 0x800;
    IIS3CONFIG = 0x8090;
    IIS4CONFIG = 0x8090;
    AUDIOGLOB = 0x17dc;
    DATAINCONTROL = 0x00050004 | (5 << 3) | 0x200;   /* PDIR2 reset */
    EBU1TXCH1 = 0x20000000;
    EBU1CONFIG = 0x4034;
    IIS1CONFIG = 0x6390;
    IIS2CONFIG = 0x8390;
    DATAINCONTROL = 0x00050004 | (5 << 3);
}

static void dma_start(void)
{
    volatile uint32_t *vbr = (volatile uint32_t *)KERNEL_BASE;
    int ch;
    b24 = MPARK & MPARK_BCR24BIT;
    for (ch = DMA_OUT; ch <= DMA_IN; ch++) {
        DCR_DMA(ch) = 0;
        DSR_DMA(ch) = DSR_DONE;
    }
    memset(silence, 0, sizeof silence);
    memset(out_blk, 0, sizeof out_blk);
    memset(in_blk, 0, sizeof in_blk);
    INTERRUPTEN &= ~0x10UL;                  /* no TX-empty interrupt any more */
    DMACONFIG = 0x01;                        /* DMA0req = PDOR3 empty, DMA1req = PDIR2 full */
    DMAROUTE = (DMAROUTE & 0xffff0000UL) | (DMAREQ_AUDIO2 << 8) | DMAREQ_AUDIO1;
    vbr[24 + DMA_OUT_LEVEL] = (uint32_t)audio_dma_out_isr;
    vbr[24 + DMA_IN_LEVEL] = (uint32_t)audio_dma_in_isr;
    ICR(6 + DMA_OUT) = ICR_AVEC | ICR_IL(DMA_OUT_LEVEL) | ICR_IP(3);
    ICR(6 + DMA_IN) = ICR_AVEC | ICR_IL(DMA_IN_LEVEL) | ICR_IP(2);
    IMR &= ~(IMR_DMA(DMA_OUT) | IMR_DMA(DMA_IN));
    o_head = o_tail = 0;
    i_head = i_tail = 0;
    DAR_DMA(DMA_OUT) = (uint32_t)&PDOR3;
    SAR_DMA(DMA_OUT) = (uint32_t)silence;
    set_bcr(DMA_OUT, BLK * 4);
    SAR_DMA(DMA_IN) = (uint32_t)&PDIR2;
    DAR_DMA(DMA_IN) = (uint32_t)in_blk[0];
    set_bcr(DMA_IN, BLK * 4);
    DCR_DMA(DMA_IN) = DCR_IN;
    DCR_DMA(DMA_OUT) = DCR_OUT;
    /* UM Table 17-7 note 13: a TX FIFO that leaves reset stays in reset
     * until the first long word is written to it, so without this write
     * "PDOR3 empty" never asserts (1.04: DMA0 never moved). */
    PDOR3 = 0;
}

/* DMA0 restarted with a forced START (diagnostic fallback) */
static void dma_out_kick(void)
{
    DCR_DMA(DMA_OUT) = 0;
    DSR_DMA(DMA_OUT) = DSR_DONE;
    SAR_DMA(DMA_OUT) = (uint32_t)silence;
    set_bcr(DMA_OUT, BLK * 4);
    DCR_DMA(DMA_OUT) = DCR_OUT | DCR_START;
}

static void dma_stop(void)
{
    IMR |= IMR_DMA(DMA_OUT) | IMR_DMA(DMA_IN);
    DCR_DMA(DMA_OUT) = 0;
    DCR_DMA(DMA_IN) = 0;
    DSR_DMA(DMA_OUT) = DSR_DONE;
    DSR_DMA(DMA_IN) = DSR_DONE;
}

/* ---------------------------------------------------------------- */
/* render side */

static inline __attribute__((always_inline)) uint32_t pack(int32_t l, int32_t r)
{
    l = (l + 0x80) >> 8;                     /* 24-bit mix -> 16 bits (PDOR3 keeps 16 MSB) */
    r = (r + 0x80) >> 8;
    if (l > 32767) l = 32767; else if (l < -32768) l = -32768;
    if (r > 32767) r = 32767; else if (r < -32768) r = -32768;
    return ((uint32_t)l << 16) | ((uint32_t)r & 0xffff);
}

SRAM_CODE static void fill(uint32_t *dst, uint32_t n)
{
    static int32_t buf[CHUNK * 2] SRAM_DATA;
    uint32_t i;
    if (tone_left) {
        for (i = 0; i < n; i++) {
            /* 440 Hz, 32-bit phase, 256-point table + linear interpolation */
            uint32_t idx = tone_phase >> 24, fr = (tone_phase >> 8) & 0xffff;
            int32_t a0 = sine256[idx], a1 = sine256[idx + 1];
            int32_t s = (a0 + (((a1 - a0) * (int32_t)(fr >> 1)) >> 15)) << 7;   /* -6 dB */
            tone_phase += tone_inc;
            buf[2 * i] = s;
            buf[2 * i + 1] = audio_tone_left_only ? 0 : s;
        }
        tone_left = tone_left > n ? tone_left - n : 0;
    } else if (render && running) {
        uint32_t t0 = cpu_us(), dt;
        render(buf, n, render_ctx);
        dt = cpu_us() - t0;
        if (dt > audio_render_max_us) audio_render_max_us = dt;
        audio_render_sum_us += dt;
        audio_render_n++;
    } else {
        memset(buf, 0, n * 8);
    }
    for (i = 0; i < n; i++)
        dst[i] = pack(buf[2 * i], buf[2 * i + 1]);
    frames_total += n;
}

static void capture_out(const uint32_t *b)
{
    uint32_t k, p = cap_pos;
    if (p == CAP_N + 1) {                    /* armed: start on the first sound */
        for (k = 0; k < BLK; k++) {
            int32_t l = (int32_t)b[k] >> 16;
            if (l > 256 || l < -256) break;
        }
        if (k == BLK) return;
        p = 0;
        cap_ipos = 0;
    }
    for (k = 0; k < BLK && p < CAP_N; k++, p++) {
        cap_out[p] = (int32_t)b[k];
        cap_in1[p] = 0;
    }
    cap_pos = p;
}

/* one output block: CHUNK-sized render calls (keeps the "render 64fr" stats) */
static void render_block(void)
{
    uint32_t h = o_head, *dst = out_blk[h & (NBLK - 1)], k;
    for (k = 0; k < BLK; k += CHUNK)
        fill(dst + k, CHUNK);
    if (cap_pos != CAP_N)
        capture_out(dst);
    __asm volatile ("" ::: "memory");
    o_head = h + 1;
}

/* DSP return: peaks and capture of the blocks DMA1 completed.  The
 * per-sample work only when someone looks (audio test screen, tap,
 * capture): 1.29 log, audio 6 % with nothing playing. */
volatile int audio_in_meter;
static void input_poll(void)
{
    uint32_t h = i_head;
    if (!audio_in_meter && !tap_buf && cap_ipos >= CAP_N) {
        i_tail = h;
        return;
    }
    if (h - i_tail > NIBLK - 1)              /* fell behind: skip to the newest */
        i_tail = h - (NIBLK - 1);
    while (i_tail != h) {
        const uint32_t *b = in_blk[i_tail & (NIBLK - 1)];
        if (tap_buf) {
            uint32_t k, w = tap_w;
            for (k = 0; k < BLK; k++, w++)
                tap_buf[w & tap_mask] = b[k];
            tap_w = w;
        }
        int32_t pl = audio_in_peak[2], pr = audio_in_peak[3];
        uint32_t k, p = cap_ipos;
        for (k = 0; k < BLK; k++) {
            int32_t l = (int32_t)b[k] >> 16, r = (int16_t)b[k];
            if (l < 0) l = -l;
            if (r < 0) r = -r;
            if (l << 16 > pl) pl = l << 16;
            if (r << 16 > pr) pr = r << 16;
            if (p < CAP_N) cap_in3[p++] = (int32_t)b[k];
        }
        cap_ipos = p;
        audio_in_peak[2] = pl;
        audio_in_peak[3] = pr;
        i_tail++;
    }
}

/* Safety net, logged: DMA0 stopped completing blocks (bus error...).
 * Restart it with a forced START.  Measured in real time, not in loop
 * passes: after a pause (audio_pause) vTaskDelayUntil catches up on the
 * missed ticks without waiting, and 1.05 counted those passes as
 * milliseconds (165 false kicks after the SD speed test). */
static uint32_t wd_irqs, wd_t0;
static void watchdog(void)
{
    uint32_t n = audio_irqs, now = uptime_ms();
    if (n != wd_irqs) { wd_irqs = n; wd_t0 = now; return; }
    if (now - wd_t0 < 20) return;            /* a block is 2.9 ms */
    wd_t0 = now;
    audio_kicks++;
    klog("dma0 stall s%02x b%u k%u", (unsigned)DSR_DMA(DMA_OUT),
         (unsigned)get_bcr(DMA_OUT), (unsigned)audio_kicks);
    dma_out_kick();
}

static void audio_task(void *arg)
{
    TickType_t wake = xTaskGetTickCount();
    uint32_t acc = 0, busy = 0, span = 0, last = cpu_us();
    static uint32_t trash[CHUNK];
    (void)arg;
    for (;;) {
        /* every 2 ms: a block is 2.9 ms and QBLK (4) blocks are kept rendered
         * ahead, so half the wake-ups of 1 ms cost nothing in safety */
        vTaskDelayUntil(&wake, 2);
        if (xTaskGetTickCount() - wake > 4)  /* resumed after a pause: no catch-up burst */
            wake = xTaskGetTickCount();
        uint32_t t0 = cpu_us();
        if (hw) {
            uint32_t st;
            while (o_head - o_tail < QBLK)
                render_block();
            input_poll();
            st = REG32(MBAR2 + 0x098);
            if (st & 0xa0000000) {           /* iis1/iis2 TX under/overrun */
                audio_txerr++;
                REG32(MBAR2 + 0x098) = st & 0xf0000000;
            }
            watchdog();
        } else {
            acc += rate;
            uint32_t n = acc / 1000;
            acc %= 1000;
            while (n) {
                uint32_t b = n > CHUNK ? CHUNK : n;
                fill(trash, b);              /* nobody plays it */
                n -= b;
            }
        }
        uint32_t now = cpu_us();
        busy += now - t0;
        span += now - last;
        last = now;
        if (span >= 200000) {
            load_pct = busy * 100 / span;
            if (busy > span) overruns++;
            busy = span = 0;
        }
    }
}

/* Audio interface and DMA registers read back */
void audio_log_regs(const char *what)
{
    klog("%s: IIS %04x %04x %04x %04x", what, (unsigned)(IIS1CONFIG & 0xffff),
         (unsigned)(IIS2CONFIG & 0xffff), (unsigned)(IIS3CONFIG & 0xffff), (unsigned)(IIS4CONFIG & 0xffff));
    klog(" EBU %08x DIN %08x", (unsigned)EBU1CONFIG, (unsigned)DATAINCONTROL);
    klog(" GLOB %04x IEN %08x", (unsigned)AUDIOGLOB, (unsigned)INTERRUPTEN);
    klog(" ISTAT %08x", (unsigned)REG32(MBAR2 + 0x098));
    klog(" DMA rt %08x cf %02x mp %02x", (unsigned)DMAROUTE, (unsigned)DMACONFIG, (unsigned)MPARK);
    klog(" D0 %08x s%02x b%u", (unsigned)DCR_DMA(DMA_OUT), (unsigned)DSR_DMA(DMA_OUT),
         (unsigned)get_bcr(DMA_OUT));
    klog(" D1 %08x s%02x b%u", (unsigned)DCR_DMA(DMA_IN), (unsigned)DSR_DMA(DMA_IN),
         (unsigned)get_bcr(DMA_IN));
    klog(" irq %u/%u und %u", (unsigned)audio_irqs, (unsigned)audio_in_irqs, (unsigned)audio_underruns);
    klog(" err d%u t%u k%u", (unsigned)audio_dmaerr, (unsigned)audio_txerr, (unsigned)audio_kicks);
}

/* CPU speed probe (diagnostic): a register-only loop (core clock) and a
 * loop through a volatile stack variable (SDRAM data access), in us. */
static void bench(const char *what)
{
    uint32_t t0, t1, t2, n = 1000000;
    volatile uint32_t v = 0;
    uint32_t i;
    t0 = cpu_us();
    __asm volatile ("1: subq.l #1,%0\n\t bne.s 1b" : "+d"(n));
    t1 = cpu_us();
    for (i = 0; i < 100000; i++)
        v = v + 1;
    t2 = cpu_us();
    klog("bench %s: 1M bucle reg %u us, 100k ram %u us", what, (unsigned)(t1 - t0), (unsigned)(t2 - t1));
}

/* Called once at boot by the system layer. */
void audio_init(void)
{
    uint32_t i0, j0;
    int d;
    iis_config();
    delay_ms(100);
    d = dsp_start_own();
    delay_ms(100);
    bench("sin irq audio");
    dma_start();
    /* Output mute: GPIO_OUT bit 7, 1 = muted.  The flash loader leaves it at
     * 1 and the stock firmware clears it at the end of its audio start-up
     * (FUN_0000d6cc(0) at 0x9cb6). */
    delay_ms(20);
    gpio_out_modify(AUDIO_MUTE_BIT, 0);
    /* 44.1 kHz / 128 = ~34 blocks in 100 ms.  Step 0 = normal start (FIFO
     * released by the PDOR3 write); if DMA0 does not run, 1 = forced START,
     * 2 = IIS2 (to the DSP) off PDOR3, in case two transmitters on PDOR3
     * stop the request.  Each step logged. */
    {
        int step;
        for (step = 0; step < 3; step++) {
            if (step == 1)
                dma_out_kick();
            if (step == 2) {
                IIS2CONFIG = 0x8090 | 0x800;     /* TX = digital zero, FIFO reset */
                IIS2CONFIG = 0x8090;
                PDOR3 = 0;
                dma_out_kick();
            }
            i0 = audio_irqs;
            j0 = audio_in_irqs;
            delay_ms(100);
            klog("audio s%d: out %u in %u", step, (unsigned)(audio_irqs - i0), (unsigned)(audio_in_irqs - j0));
            if (audio_irqs - i0 > 20)
                break;
        }
        hw = step < 3;
        audio_step = step;
    }
    klog("audio: dsp %s -> %s", d ? "NO" : "ok", hw ? "dma" : "null");
    audio_log_regs("audio");
    bench("con dma audio");
    audio_underruns = 0;                     /* silence played before the task ran */
    task = xTaskCreateStatic(audio_task, "audio", AUDIO_STACK_WORDS, NULL, 6, audio_stack, &audio_tcb);
}

int audio_start(uint32_t r, audio_render_fn fn, void *ctx)
{
    render_ctx = ctx;
    render = fn;
    rate = r;
    running = 1;
    return 0;
}

void audio_stop(void)            { running = 0; }

/* diagnostics: audio DMA and render task off / on */
void audio_pause(int on)
{
    if (on) {
        if (task) vTaskSuspend(task);
        if (hw) dma_stop();
    } else {
        if (hw) dma_start();
        wd_irqs = audio_irqs;
        wd_t0 = uptime_ms();
        if (task) vTaskResume(task);
    }
}
/* DSP probe helpers */
void audio_tap(uint32_t *buf, uint32_t words_pow2)
{
    tap_buf = 0;
    tap_w = 0;
    tap_mask = words_pow2 - 1;
    __asm volatile ("" ::: "memory");
    tap_buf = buf;
}
uint32_t audio_tap_pos(void)     { return tap_w; }
/* codec DAC fed by the DSP's output (IIS1 TXSOURCE 0 101 = IIS3 RcvData,
 * UM Table 17-7) or by PDOR3 again.  Only bits 10:8 change, no FIFO reset:
 * a reset would hold the FIFO until a first write (note 13) and stall DMA0. */
void audio_dac_from_dsp(int on)
{
    IIS1CONFIG = on ? 0x6590 : 0x6390;
}
uint32_t audio_rate(void)        { return rate; }
const char *audio_backend(void)  { return hw ? "dma" : "null"; }
uint32_t audio_frames(void)      { return frames_total; }
uint32_t audio_load_pct(void)    { return load_pct; }
uint32_t audio_overruns(void)    { return overruns; }
void audio_test_tone(uint32_t ms)
{
    tone_inc = (uint32_t)(((440u << 16) / rate) << 16);   /* 2^32 * 440 / rate */
    tone_left = rate / 1000 * ms;
}
void audio_capture_start(void)   { cap_ipos = 0; cap_pos = 0; }
int  audio_capture_done(void)    { return cap_pos == CAP_N && cap_ipos >= CAP_N; }
void audio_capture_arm(void)     { cap_ipos = CAP_N; cap_pos = CAP_N + 1; }

/* configSUPPORT_STATIC_ALLOCATION = 1 requires the idle task's memory from
 * the application (kept in SDRAM, it does nothing time-critical). */
void vApplicationGetIdleTaskMemory(StaticTask_t **tcb, StackType_t **stack, configSTACK_DEPTH_TYPE *words)
{
    static StaticTask_t idle_tcb;
    static StackType_t idle_stack[configMINIMAL_STACK_SIZE];
    *tcb = &idle_tcb;
    *stack = idle_stack;
    *words = configMINIMAL_STACK_SIZE;
}

/* frames rendered but not yet played: queued blocks + what is left of the
 * playing one (a block lasts 2.9 ms, this is read in one go) */
uint32_t audio_queued(void)
{
    uint32_t q = (o_head - o_tail) * BLK;
    if (hw) {
        uint32_t left = get_bcr(DMA_OUT) / 4;
        q += left <= BLK ? left : 0;
    }
    return q;
}
