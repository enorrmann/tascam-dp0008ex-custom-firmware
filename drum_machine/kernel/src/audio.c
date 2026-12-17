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
 *
 * Effects send / return (kernel 1.44, ARCHITECTURE.md §5.6):
 *
 *   render (send bus) ─▶ send_ring (SRAM1) ─IRQ─▶ PDOR1 ─▶ IIS2 TX ─▶ DSP
 *   DSP ─▶ IIS3 RX ─▶ PDIR2 ─DMA1─▶ in_blk[] ─▶ mixed into the output
 *
 * IIS2 TX takes PDOR1 (no DMA for it, UM 17.5): the "IIS2 TX FIFO empty"
 * interrupt (secondary 3, level 6) writes 4 frames each time, ~11,025 a
 * second.  The ring is indexed by render frame (like the dry output) and
 * the DMA0 interrupt puts the send's read position back on the frame the
 * dry output is starting (1.45: a late interrupt no longer makes the send
 * drift behind; 1.44 drifted ~156 frames/s until the ring was full).  The return blocks are mixed
 * into the output blocks one for one, RET_LAG blocks behind DMA1; the
 * resulting wet latency is measured once at boot (audio_fx_calibrate:
 * an impulse on the send, the DSP in pass-through).
 *
 * The codec's input (kernel 1.59, audio_input_*):
 *
 *   codec ADC ─▶ IIS1 RX ─▶ PDIR1 ─IRQ─▶ in_ring (SDRAM) ─task─▶ (half-band down at 22.05 kHz) ─▶ the app's fn
 *
 * PDIR1 has no DMA either (UM 17.5): its "full" interrupt (secondary 0,
 * level 6) at 3 frames of its 6 (DataInControl 7:6 = 10) reads 3 frames,
 * ~14,700 times a second while an application listens, and leaves 3 frames
 * of time (68 us) to the interrupts that delay it.  The codec is the stock
 * firmware's set-up (app_entry ran it before kboot): only the input mode
 * changes (audio_input_source).
 */
#include <string.h>
#include "kernel.h"
#include "audio.h"
#include "dsp.h"
#include "dspfx.h"
#include "halfband.h"
#include "FreeRTOS.h"
#include "task.h"

/* (1.56) where the audio task's time goes, in prof_t counts (PROF_HZ): the whole loop, the application's render
 * and post, the half-rate stage's own work (send ring, return, the half-band up), the three interrupts.  Test and
 * CPU-log builds only (DM_TEST, DM_RTSTATS): elsewhere the macros are empty */
#if defined(DM_TEST) || defined(DM_RTSTATS)
static uint32_t pf_task, pf_app, pf_fill, pf_isr, pf_isr_n;
#define PF_T(v)        uint16_t v = prof_t()
#define PF_ADD(a, t0)  ((a) += (uint16_t)(prof_t() - (t0)))
#define PF_ISR(t0)     (pf_isr += (uint16_t)(prof_t() - (t0)), pf_isr_n++)
#define PF_POST(t0, t1) (pf_app += (uint16_t)((t1) - (t0)), pf_fill -= (uint16_t)((t1) - (t0)))   /* the post: the app's */
#else
#define PF_POST(t0, t1) ((void)0)
#define PF_T(v)        const uint16_t v __attribute__((unused)) = 0
#define PF_ADD(a, t0)  ((void)0)
#define PF_ISR(t0)     ((void)0)
#endif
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

/* effect send (SRAM1 above the reset stack: CPU only, single cycle) */
#define SRAM1HI_BSS __attribute__((section(".sram1hi.bss"), aligned(4)))
#define SEND_N    2048                   /* frames, power of two: L[31:16] R[15:0] */
#define SEND_SLACK 12                    /* frames the send may be off the dry before a resync */
#define RET_LAG   2                      /* return blocks kept between DMA1 and the mix */
#define PDOR1L    REG32(MBAR2 + 0x034)
#define PDOR1R    REG32(MBAR2 + 0x044)
#define INT_IIS2TXEMPTY 3                /* secondary interrupt (UM Table 9-22) */
#define INT_BASE  64                     /* INTBASE: secondary interrupt n = vector 64 + n */
#define SEND_LEVEL 6
static uint32_t send_ring[SEND_N] SRAM1HI_BSS;
static int32_t sbuf[CHUNK * 2] SRAM1HI_BSS;
#ifdef AUDIO_AUX_SRAM1M                      /* a port whose SRAM1 high area is full (JT-4000: its middle area is free) */
int32_t audio_aux[AUDIO_AUX_N] SRAM1M_BSS;
#else
int32_t audio_aux[AUDIO_AUX_N] SRAM1HI_BSS;
#endif
static volatile int send_mux;
static volatile uint32_t s_wr SRAM_DATA, s_rd SRAM_DATA;   /* render frame indices */
static uint32_t fr_base SRAM_DATA;           /* render frame index of output block 0 */
volatile uint32_t audio_send_resync SRAM_DATA;
static uint32_t send_irqs_blk SRAM_DATA;
volatile uint32_t audio_send_storm SRAM_DATA;   /* the send interrupt was turned off (storm) */
volatile uint32_t audio_send_irqs SRAM_DATA, audio_send_under SRAM_DATA, audio_send_drop, audio_send_unov;
volatile uint32_t audio_ret_resync;
static volatile int32_t ret_gain;        /* Q15, 0 = the return is not mixed */
static volatile int calib;               /* 1 armed, 2 impulse sent, 3 found */
static volatile uint32_t calib_f0, calib_g;
static uint32_t r_idx;
static int r_on;

static audio_render_fn render;
static void *render_ctx;
static volatile audio_post_fn post;
static void *post_ctx;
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
volatile uint32_t audio_overloads;          /* the render could not keep up: audio task slept */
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

#ifdef DM_TEST
/* test tone (system menu): overrides the render callback */
static volatile uint32_t tone_left;
volatile int audio_tone_left_only;       /* DSP probe: right channel silent */
static uint32_t tone_phase, tone_inc;
static const int16_t sine256[257] = { 0,804,1608,2410,3212,4011,4808,5602,6393,7179,7962,8739,9512,10278,11039,11793,12539,13279,14010,14732,15446,16151,16846,17530,18204,18868,19519,20159,20787,21403,22005,22594,23170,23731,24279,24811,25329,25832,26319,26790,27245,27683,28105,28510,28898,29268,29621,29956,30273,30571,30852,31113,31356,31580,31785,31971,32137,32285,32412,32521,32609,32678,32728,32757,32767,32757,32728,32678,32609,32521,32412,32285,32137,31971,31785,31580,31356,31113,30852,30571,30273,29956,29621,29268,28898,28510,28105,27683,27245,26790,26319,25832,25329,24811,24279,23731,23170,22594,22005,21403,20787,20159,19519,18868,18204,17530,16846,16151,15446,14732,14010,13279,12539,11793,11039,10278,9512,8739,7962,7179,6393,5602,4808,4011,3212,2410,1608,804,0,-804,-1608,-2410,-3212,-4011,-4808,-5602,-6393,-7179,-7962,-8739,-9512,-10278,-11039,-11793,-12539,-13279,-14010,-14732,-15446,-16151,-16846,-17530,-18204,-18868,-19519,-20159,-20787,-21403,-22005,-22594,-23170,-23731,-24279,-24811,-25329,-25832,-26319,-26790,-27245,-27683,-28105,-28510,-28898,-29268,-29621,-29956,-30273,-30571,-30852,-31113,-31356,-31580,-31785,-31971,-32137,-32285,-32412,-32521,-32609,-32678,-32728,-32757,-32767,-32757,-32728,-32678,-32609,-32521,-32412,-32285,-32137,-31971,-31785,-31580,-31356,-31113,-30852,-30571,-30273,-29956,-29621,-29268,-28898,-28510,-28105,-27683,-27245,-26790,-26319,-25832,-25329,-24811,-24279,-23731,-23170,-22594,-22005,-21403,-20787,-20159,-19519,-18868,-18204,-17530,-16846,-16151,-15446,-14732,-14010,-13279,-12539,-11793,-11039,-10278,-9512,-8739,-7962,-7179,-6393,-5602,-4808,-4011,-3212,-2410,-1608,-804,0 };   /* sin, Q15, +1 wrap entry */
#endif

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
    PF_T(pt0);
    uint32_t t = o_tail;
    const uint32_t *p;
    uint8_t s = DSR_DMA(DMA_OUT);
    DCR_DMA(DMA_OUT) = 0;
    DSR_DMA(DMA_OUT) = DSR_DONE;             /* clears status and the interrupt */
    if (s & (DSR_CE | DSR_BES | DSR_BED))
        audio_dmaerr++;
    if (o_head != t) {
        uint32_t f = fr_base + t * BLK;      /* first frame of the block starting now */
        int32_t e = (int32_t)(s_rd - f);
        p = out_blk[t & (NBLK - 1)];
        o_tail = t + 1;
        if (e > SEND_SLACK || e < -SEND_SLACK) {   /* the send goes with the dry output */
            s_rd = f;
            audio_send_resync++;
        }
    } else {
        p = silence;
        audio_underruns += BLK;
    }
    SAR_DMA(DMA_OUT) = (uint32_t)p;
    set_bcr(DMA_OUT, BLK * 4);
    DCR_DMA(DMA_OUT) = DCR_OUT;
    audio_irqs++;
    {   /* send interrupt storm guard: ~32 per block expected (128 frames / 4) */
        uint32_t si = audio_send_irqs;
        if (si - send_irqs_blk > 400) {
            INTERRUPTEN &= ~(1UL << INT_IIS2TXEMPTY);
            audio_send_storm++;
        }
        send_irqs_blk = si;
    }
    PF_ISR(pt0);
}

SRAM_CODE __attribute__((interrupt_handler)) void audio_dma_in_isr(void)
{
    PF_T(pt0);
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
    PF_ISR(pt0);
}

/* IIS2 TX FIFO empty: the next 4 frames of the send (zeros until started
 * or when the ring is empty).  Left before right (UM 17.4.6.3); 20-bit
 * format, bits 29..10 (Table 17-26): the 16-bit send goes to 29..14. */
SRAM_CODE __attribute__((interrupt_handler)) void audio_send_isr(void)
{
    PF_T(pt0);
    uint32_t r = s_rd, w = s_wr, k;
    for (k = 0; k < 4; k++, r++) {
        uint32_t x = 0;
        int32_t a = (int32_t)(w - r);        /* frames rendered ahead of this one */
        if (a > 0 && a <= SEND_N) x = send_ring[r & (SEND_N - 1)];
        else audio_send_under++;
        PDOR1L = (uint32_t)((int32_t)(x & 0xffff0000UL) >> 2);
        PDOR1R = (uint32_t)((int32_t)(x << 16) >> 2);
    }
    s_rd = r;
    audio_send_irqs++;
    PF_ISR(pt0);
}

/* FUN_ffe01234 values, except the transmitters' TXSOURCE (bits 10:8):
 * IIS1 (codec DAC) and IIS2 (to the DSP) both = 011 PDOR3 (UM Table 17-7).
 * PDIR2 = iis3RcvData (the DSP's output), DataInControl bits 13,5:3 = 0101
 * (Table 17-25), full request at 1 sample.  PDIR1 / PDIR3 stay as before
 * but nobody reads them. */
/* PDIR3 = iis3RcvData, PDIR2 = iis3RcvData, PDIR1 = iis1RcvData (the codec ADC), PDIR1 "full" at 3 frames (1.59) */
#define DIN_BASE (0x00050004UL | (5 << 3) | (2 << 6))
static void iis_config(void)
{
    IIS1CONFIG = 0x6390 | 0x800;             /* TX FIFO reset */
    IIS2CONFIG = 0x8190 | 0x800;             /* 1.44: TX = 001 PDOR1, the effect send */
    IIS3CONFIG = 0x8090;
    IIS4CONFIG = 0x8090;
    AUDIOGLOB = 0x17dc;
    DATAINCONTROL = DIN_BASE | 0x200;        /* PDIR2 reset */
    EBU1TXCH1 = 0x20000000;
    EBU1CONFIG = 0x4034;
    IIS1CONFIG = 0x6390;
    IIS2CONFIG = 0x8190;
    DATAINCONTROL = DIN_BASE;
}

/* effect send: IIS2 TX empty interrupt, level SEND_LEVEL, vector INT_BASE + 3 */
static void send_start(void)
{
    volatile uint32_t *vbr = (volatile uint32_t *)KERNEL_BASE;
    INTERRUPTEN &= ~(1UL << INT_IIS2TXEMPTY);
    s_rd = s_wr;
    memset(send_ring, 0, sizeof send_ring);
    memset(audio_aux, 0, sizeof audio_aux);     /* (NOLOAD: not cleared at boot) */
    vbr[INT_BASE + INT_IIS2TXEMPTY] = (uint32_t)audio_send_isr;
    INTBASE = INT_BASE;
    INTPRI(0) = (INTPRI(0) & ~(0xfUL << (4 * INT_IIS2TXEMPTY))) | ((uint32_t)SEND_LEVEL << (4 * INT_IIS2TXEMPTY));
    INTERRUPTEN |= 1UL << INT_IIS2TXEMPTY;
    PDOR1L = 0; PDOR1R = 0;                  /* the first write takes the FIFO out of reset */
}

static void send_stop(void)
{
    INTERRUPTEN &= ~(1UL << INT_IIS2TXEMPTY);
}

/* ---------------------------------------------------------------- */
/* (1.59) the codec's input */

#define ISTAT            REG32(MBAR2 + 0x098)   /* InterruptStat (read), InterruptClear (write) */
#define ISTAT_PDIR1FULL  (1UL << 0)             /* at least 3 frames (DIN_BASE) */
#define ISTAT_PDIR1UNOV  (1UL << 12)
#define PDIR1L           REG32(MBAR2 + 0x034)   /* (PDOR1L's address: reads PDIR1, writes PDOR1) */
#define PDIR1R           REG32(MBAR2 + 0x054)
#define INT_PDIR1FULL    0                      /* secondary interrupt (UM Table 9-22) */
#define INPUT_LEVEL      6
#define IN_N             2048                   /* frames, power of two: 46 ms at 44.1 kHz */
#define IN_PIECE         64                     /* input frames per decimation / call */

static uint32_t in_ring[IN_N];                  /* packed 16-bit L:R, as PDIR2's words */
static volatile uint32_t in_w SRAM_DATA;        /* frames written (interrupt) */
static uint32_t in_r;                           /* frames handed on (task) */
static audio_input_fn volatile in_fn;
static void *in_ctx;
static uint32_t in_h[HB_DH + 1 + IN_PIECE];     /* the decimator's history + the new frames */
static uint32_t in_odd;                         /* a frame left over after the last even pair */
static uint32_t in_pk[IN_PIECE];
static int32_t in_lr[2 * IN_PIECE];
volatile uint32_t audio_input_irqs SRAM_DATA, audio_input_over, audio_input_lost;

/* PDIR1's word (Table 17-26: ~s s d19..d0 0..0, the sample in bits 29:10) to 16 bits, two of them packed */
#define IN_PACK(l, r) ((((l) << 1) & 0xffff0000UL) | (((r) << 1) >> 16))

/* at least 3 frames in the FIFO: 3 read (again if 3 more came meanwhile; nothing if the flag is gone) */
SRAM_CODE __attribute__((interrupt_handler)) void audio_input_isr(void)
{
    PF_T(pt0);
    uint32_t w = in_w;
    int k = 2;                                  /* the FIFO holds 6 */
    while ((ISTAT & ISTAT_PDIR1FULL) && k--) {
        uint32_t l0 = PDIR1L, r0 = PDIR1R, l1 = PDIR1L, r1 = PDIR1R, l2 = PDIR1L, r2 = PDIR1R;
        in_ring[w & (IN_N - 1)] = IN_PACK(l0, r0);
        in_ring[(w + 1) & (IN_N - 1)] = IN_PACK(l1, r1);
        in_ring[(w + 2) & (IN_N - 1)] = IN_PACK(l2, r2);
        w += 3;
    }
    in_w = w;
    audio_input_irqs++;
    PF_ISR(pt0);
}

/* the audio task: what came in since the last pass, to the application */
static void input_drain(void)
{
    uint32_t w = in_w, r = in_r;
    if (ISTAT & ISTAT_PDIR1UNOV) {              /* the interrupt came too late: frames lost in the FIFO */
        audio_input_over++;
        ISTAT = ISTAT_PDIR1UNOV;
    }
    if (w - r > IN_N - 8) {                     /* the task was late: the ring went round */
        audio_input_lost += w - r - IN_N / 2;
        r = w - IN_N / 2;
    }
    while (r != w) {
        uint32_t n = w - r, m, i;
        if (n > IN_PIECE) n = IN_PIECE;
        if (rate == 22050) {
            uint32_t t = in_odd + n, *h = in_h + HB_DH + in_odd;
            for (i = 0; i < n; i++)
                h[i] = in_ring[(r + i) & (IN_N - 1)];
            m = t >> 1;
            hb_down_emac(in_pk, in_h, m);
            for (i = 0; i < HB_DH + (t & 1); i++)
                in_h[i] = in_h[2 * m + i];
            in_odd = t & 1;
        } else {
            for (i = 0; i < n; i++)
                in_pk[i] = in_ring[(r + i) & (IN_N - 1)];
            m = n;
        }
        for (i = 0; i < m; i++) {
            in_lr[2 * i] = ((int32_t)in_pk[i] >> 16) << 8;
            in_lr[2 * i + 1] = (int32_t)(int16_t)in_pk[i] << 8;
        }
        if (m)
            in_fn(in_lr, m, in_ctx);
        r += n;
    }
    in_r = r;
}

void audio_input_start(audio_input_fn fn, void *ctx)
{
    volatile uint32_t *vbr = (volatile uint32_t *)KERNEL_BASE;
    audio_input_stop();
    if (!fn || !hw)
        return;
    memset(in_h, 0, sizeof in_h);
    in_odd = 0;
    in_r = in_w;
    in_ctx = ctx;
    vbr[INT_BASE + INT_PDIR1FULL] = (uint32_t)audio_input_isr;
    INTBASE = INT_BASE;
    INTPRI(0) = (INTPRI(0) & ~(0xfUL << (4 * INT_PDIR1FULL))) | ((uint32_t)INPUT_LEVEL << (4 * INT_PDIR1FULL));
    DATAINCONTROL = DIN_BASE | 0x100;           /* PDIR1 reset: it ran over since boot, nobody read it */
    DATAINCONTROL = DIN_BASE;
    ISTAT = ISTAT_PDIR1UNOV | (1UL << 11);      /* its overrun and resync flags */
    __asm volatile ("" ::: "memory");
    in_fn = fn;                                 /* (the audio task is not running: it is above the caller) */
    INTERRUPTEN |= 1UL << INT_PDIR1FULL;
}

void audio_input_stop(void)
{
    INTERRUPTEN &= ~(1UL << INT_PDIR1FULL);
    in_fn = 0;
}

/* the codec's register reg, then its value(s): one QSPI queue, CS2 held */
static int codec_write(const uint16_t *w, int n)
{
    int r;
    qspi_lock(WAIT_FOREVER);
    r = qspi_xfer(QSPI_CODEC, w, n);
    qspi_unlock();
    return r;
}

/* FUN_0000db10 for each channel (A = left, B = right): its mic switch, then 0x57 (each channel's input "1",
 * FUN_0000d8a8), 0x5A (FUN_0000d9bc: 0) and the gains 0x4F (A) / 0x50 (B) (FUN_0000da28: Low 0x0C, Mid / High 0x16,
 * Ext. High 0x20) */
int audio_input_source(int mode_a, int mode_b)
{
    static const uint8_t gain[AUDIO_IN_MODES] = { 0x0c, 0x16, 0x0c, 0x16, 0x20 };
    uint16_t w57[2] = { 0x57, 0x11 }, w5a[2] = { 0x5a, 0x00 }, wg[3];
    uint32_t sr;
    if (mode_a < 0 || mode_a >= AUDIO_IN_MODES || mode_b < 0 || mode_b >= AUDIO_IN_MODES)
        return -1;
    sr = irq_disable();
    GPIO_FUNCTION |= MIC_A_BIT | MIC_B_BIT;    /* (as the stock firmware leaves them: GPIO outputs) */
    GPIO_ENABLE |= MIC_A_BIT | MIC_B_BIT;
    irq_restore(sr);
    gpio_out_modify(MIC_A_BIT | MIC_B_BIT, (mode_a <= AUDIO_IN_MIC_HIGH ? MIC_A_BIT : 0) |
                                           (mode_b <= AUDIO_IN_MIC_HIGH ? MIC_B_BIT : 0));
    wg[0] = 0x4f;
    wg[1] = gain[mode_a];
    wg[2] = gain[mode_b];
    if (codec_write(w57, 2) || codec_write(w5a, 2) || codec_write(wg, 3))
        return -2;
    return 0;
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
    fr_base = frames_total;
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
    send_start();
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
    send_stop();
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

/* Half rate (kernel 1.55, opt-in: audio_start(22050, ...)).  The application renders, gets the effects return
 * mixed in and runs its post stage at 22.05 kHz (half the work); here the output goes back up to 44.1 kHz with
 * a half-band FIR (31 taps, the odd phase's 8 symmetric pairs, Q14: flat to 8.6 kHz, -1.4 dB at 10 kHz, the
 * images under -55 dB) on the 16-bit samples the DAC gets anyway.  The send is written twice per frame (the
 * DSP's runtime averages each pair at its rate divider 2), the return is averaged two by two.  Latency: 8
 * frames at 22.05 kHz (0.36 ms). */
/* (1.56) the FIR in dsplib/halfband.h, on the EMAC (hb_up_emac, checked on the chip: OPTIMIZATIONS.md §2c) on a packed history:
 * the DAC's words, L and R in one */
static uint32_t hb_p[HB_H + CHUNK / 2] SRAM_DATA;
static int hb_on;                                /* the history holds half-rate samples */
SRAM_CODE static void fill_half(uint32_t *dst, uint32_t n, const uint32_t *ret, int32_t *buf)
{
    uint32_t m = n / 2, i, w;
    PF_T(pf0);
    render(buf, sbuf, m, render_ctx);
    PF_T(pf1);
    PF_ADD(pf_app, pf0);
    if (calib == 1) {
        sbuf[0] = sbuf[1] = 0x400000;
        calib_f0 = frames_total;
        calib = 2;
    }
    w = frames_total;
    if ((int32_t)(w - s_rd) > SEND_N - (int32_t)n) audio_send_drop += n;
    if (send_mux)                                /* (1.58) the third send in each pair's second frame, tagged */
        for (i = 0; i < m; i++) {
            send_ring[(w + 2 * i) & (SEND_N - 1)] = pack(sbuf[2 * i], sbuf[2 * i + 1]);
            send_ring[(w + 2 * i + 1) & (SEND_N - 1)] = (pack(audio_aux[i], 0) & 0xffff0000UL) | FX_MUX_TAG;
            audio_aux[i] = 0;
        }
    else
        for (i = 0; i < m; i++) {
            uint32_t x = pack(sbuf[2 * i], sbuf[2 * i + 1]);
            send_ring[(w + 2 * i) & (SEND_N - 1)] = x;
            send_ring[(w + 2 * i + 1) & (SEND_N - 1)] = x;
        }
    s_wr = w + n;
    if (ret) {
        int32_t g = ret_gain;
        if (calib == 2)
            for (i = 0; i < n; i++) {
                int32_t l = (int32_t)ret[i] >> 16;
                if (l > 8192 || l < -8192) { calib_g = frames_total + i; calib = 3; break; }
            }
        if (g)
            for (i = 0; i < m; i++) {
                uint32_t a = ret[2 * i], b = ret[2 * i + 1];
                buf[2 * i] += ((((int32_t)a >> 16) + ((int32_t)b >> 16)) * g) >> 8;
                buf[2 * i + 1] += (((int32_t)(int16_t)a + (int32_t)(int16_t)b) * g) >> 8;
            }
    }
    if (post) {
        PF_T(pp0);
        post(buf, m, post_ctx);
        PF_T(pp1);
        PF_POST(pp0, pp1);
    }
    if (!hb_on) {                                /* from silence (the first block, after full rate) */
        for (i = 0; i < HB_H; i++) hb_p[i] = 0;
        hb_on = 1;
    }
    for (i = 0; i < m; i++)
        hb_p[HB_H + i] = hb_pack(buf[2 * i], buf[2 * i + 1]);
    hb_up_emac(dst, hb_p, m);
    for (i = 0; i < HB_H; i++)
        hb_p[i] = hb_p[m + i];
    frames_total += n;
    PF_ADD(pf_fill, pf1);
}

/* (1.56) the full-rate path on its own: in the SRAM, unless the port only runs at half rate (AUDIO_HALF_ONLY in
 * its CFLAGS, SLOOP): then it is cold (silence before the start, the test tone) and stays in the SDRAM, ~700 B
 * of SRAM for the port's own hot code */
#ifdef AUDIO_HALF_ONLY
#define FULL_CODE __attribute__((noinline))
#else
#define FULL_CODE SRAM_CODE __attribute__((noinline))
#endif
static int32_t fill_buf[CHUNK * 2] SRAM_DATA;
static void fill_full(uint32_t *dst, uint32_t n, const uint32_t *ret);

SRAM_CODE static void fill(uint32_t *dst, uint32_t n, const uint32_t *ret)
{
    if (rate == 22050 && render && running
#ifdef DM_TEST
        && !tone_left
#endif
        ) {
        fill_half(dst, n, ret, fill_buf);
        return;
    }
    fill_full(dst, n, ret);
}

FULL_CODE static void fill_full(uint32_t *dst, uint32_t n, const uint32_t *ret)
{
    int32_t *buf = fill_buf;
    uint32_t i, w;
    int sent = 0;
    hb_on = 0;
#ifdef DM_TEST                               /* test tone: test build only */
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
    } else
#endif
    if (render && running) {
#ifdef DM_TEST
        uint32_t t0 = cpu_us(), dt;
#endif
        PF_T(pf0);
        render(buf, sbuf, n, render_ctx);
        PF_ADD(pf_app, pf0);
        sent = 1;
#ifdef DM_TEST                               /* render time: test build only */
        dt = cpu_us() - t0;
        if (dt > audio_render_max_us) audio_render_max_us = dt;
        audio_render_sum_us += dt;
        audio_render_n++;
#endif
    } else {
        memset(buf, 0, n * 8);
    }
    if (!sent) memset(sbuf, 0, n * 8);
    if (calib == 1) {                        /* latency check: one impulse on the send */
        sbuf[0] = sbuf[1] = 0x400000;
        calib_f0 = frames_total;
        calib = 2;
    }
    w = frames_total;                        /* the send ring is indexed like the output */
    if ((int32_t)(w - s_rd) > SEND_N - (int32_t)n) audio_send_drop += n;   /* unread frames overwritten */
    i = 0;
    if (send_mux && sent) {                  /* (1.58) the third send: each pair's mean send, then its mean aux, tagged */
        for (; i + 1 < n; i += 2) {
            send_ring[(w + i) & (SEND_N - 1)] = pack((sbuf[2 * i] + sbuf[2 * i + 2]) >> 1, (sbuf[2 * i + 1] + sbuf[2 * i + 3]) >> 1);
            send_ring[(w + i + 1) & (SEND_N - 1)] =
                (pack((audio_aux[i] + audio_aux[i + 1]) >> 1, 0) & 0xffff0000UL) | FX_MUX_TAG;
        }
        memset(audio_aux, 0, sizeof audio_aux);
    }
    for (; i < n; i++)
        send_ring[(w + i) & (SEND_N - 1)] = pack(sbuf[2 * i], sbuf[2 * i + 1]);
    s_wr = w + n;
    if (ret) {
        int32_t g = ret_gain;
        if (calib == 2)                      /* where the impulse comes back (not mixed) */
            for (i = 0; i < n; i++) {
                int32_t l = (int32_t)ret[i] >> 16;
                if (l > 8192 || l < -8192) { calib_g = frames_total + i; calib = 3; break; }
            }
        if (g)
            for (i = 0; i < n; i++) {
                buf[2 * i] += (((int32_t)ret[i] >> 16) * g) >> 7;
                buf[2 * i + 1] += ((int32_t)(int16_t)ret[i] * g) >> 7;
            }
    }
    if (sent && post) {                      /* the application's stage on the whole mix */
        PF_T(pp0);
        post(buf, n, post_ctx);
        PF_ADD(pf_app, pp0);
    }
    for (i = 0; i < n; i++)
        dst[i] = pack(buf[2 * i], buf[2 * i + 1]);
    frames_total += n;
}

#ifdef DM_TEST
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

#endif

/* one output block: CHUNK-sized render calls (keeps the "render 64fr" stats) */
static void render_block(void)
{
    uint32_t h = o_head, *dst = out_blk[h & (NBLK - 1)], k;
    const uint32_t *ret = 0;
    if (ret_gain || calib == 2) {            /* the return block that goes with this one */
        uint32_t ih = i_head;
        if (!r_on || (int32_t)(ih - r_idx) < 1 || ih - r_idx > NIBLK - 2) {
            r_idx = ih - RET_LAG;
            r_on = 1;
            audio_ret_resync++;
        }
        ret = in_blk[r_idx & (NIBLK - 1)];
        r_idx++;
    } else {
        r_on = 0;
    }
    for (k = 0; k < BLK; k += CHUNK)
        fill(dst + k, CHUNK, ret ? ret + k : 0);
#ifdef DM_TEST
    if (cap_pos != CAP_N)
        capture_out(dst);
#endif
    __asm volatile ("" ::: "memory");
    o_head = h + 1;
}

#ifdef DM_TEST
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
#endif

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
    uint32_t acc = 0, busy = 0, span = 0, last = TEST_US();   /* load: test build only */
    static uint32_t trash[CHUNK];
    (void)arg;
    for (;;) {
        /* every 2 ms: a block is 2.9 ms and QBLK (4) blocks are kept rendered
         * ahead, so half the wake-ups of 1 ms cost nothing in safety */
        vTaskDelayUntil(&wake, 2);
        if (xTaskGetTickCount() - wake > 4)  /* resumed after a pause: no catch-up burst */
            wake = xTaskGetTickCount();
        uint32_t t0 = TEST_US();
        if (hw) {
            uint32_t st;
            int nr = 0;
            if (in_fn) {                     /* (1.59) the codec's input to the application, before the render: what came
                                              * in up to now reaches it (an application that mixes the input into its
                                              * render reads it a fixed lag behind: after the render, it lagged a pass) */
                PF_T(pi0);
                input_drain();
                PF_ADD(pf_task, pi0);
            }
            while (o_head - o_tail < QBLK) {
                /* QBLK blocks rendered and still behind: rendering is slower
                 * than real time.  Sleep one tick so every other task still
                 * runs (it froze the unit), the audio drops out meanwhile */
                if (nr++ == QBLK) {
                    audio_overloads++;
                    vTaskDelay(1);
                    wake = xTaskGetTickCount();
                    break;
                }
                PF_T(pb0);
                render_block();
                PF_ADD(pf_task, pb0);            /* (a block at a time: the 16-bit clock wraps after 7.4 ms) */
            }
            PF_T(pt0);
#ifdef DM_TEST
            input_poll();                    /* meters / tap / capture: test screens */
#endif
            st = REG32(MBAR2 + 0x098);
            if (st & 0xa0000000) {           /* iis1/iis2 TX under/overrun */
                if (st & 0x80000000) audio_txerr++;
                if (st & 0x20000000) audio_send_unov++;   /* the send interrupt was late */
                REG32(MBAR2 + 0x098) = st & 0xf0000000;
            }
            dspfx_poll();
            watchdog();
            PF_ADD(pf_task, pt0);
        } else {
            acc += rate;
            uint32_t n = acc / 1000;
            acc %= 1000;
            while (n) {
                uint32_t b = n > CHUNK ? CHUNK : n;
                fill(trash, b, 0);           /* nobody plays it */
                n -= b;
            }
        }
        uint32_t now = TEST_US();
        busy += now - t0;
        span += now - last;
        last = now;
        if (TEST_US() && span >= 200000) {
            load_pct = busy * 100 / span;
            if (busy > span) overruns++;
            busy = span = 0;
        }
    }
}


void audio_prof(struct audio_prof *p)
{
#if defined(DM_TEST) || defined(DM_RTSTATS)
    p->task = pf_task, p->app = pf_app, p->fill = pf_fill, p->isr = pf_isr, p->isr_n = pf_isr_n;
#else
    memset(p, 0, sizeof *p);
#endif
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
#ifndef DM_TEST
    (void)what; (void)t0; (void)t1; (void)t2; (void)n; (void)v; (void)i;
    return;                                /* measurement: test build only */
#endif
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
    BOOTCHECK("half-band", hb_check(300));
    BOOTCHECK("half-band down", hb_down_check(300));
    audio_log_regs("audio");
    bench("con dma audio");
    audio_underruns = 0;                     /* silence played before the task ran */
    task = xTaskCreateStatic(audio_task, "audio", AUDIO_STACK_WORDS, NULL, 6, audio_stack, &audio_tcb);
    if (hw && !d)
        dspfx_boot();                        /* effects runtime + default effect (dspfx.c) */
}

/* effect return level, Q15 (0 = not mixed) */
void audio_fx_return(int32_t q15)        { ret_gain = q15; }
void audio_send_mux(int on)              { send_mux = on; }
void audio_post(audio_post_fn fn, void *ctx)
{
    post = 0;
    post_ctx = ctx;
    post = fn;
}

/* Wet latency in frames (send rendered at frame F comes back mixed into
 * the output frame F + latency); -1 = the impulse never came back */
int32_t audio_fx_calibrate(uint32_t timeout_ms)
{
    uint32_t t0 = uptime_ms();
    calib = 1;
    while (calib != 3 && uptime_ms() - t0 < timeout_ms)
        delay_ms(2);
    if (calib != 3) { calib = 0; return -1; }
    calib = 0;
    return (int32_t)(calib_g - calib_f0);
}
int audio_hw_ok(void)                    { return hw; }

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
#ifdef DM_TEST
void audio_test_tone(uint32_t ms)
{
    tone_inc = (uint32_t)(((440u << 16) / rate) << 16);   /* 2^32 * 440 / rate */
    tone_left = rate / 1000 * ms;
}
#endif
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
