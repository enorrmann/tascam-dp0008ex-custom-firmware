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
 * chained in time; it must never call the scheduler).  DMA1's is level 6.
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
 *   codec ADC ─▶ IIS1 RX ─▶ PDIR1 ─IRQ─▶ ain_ring (SDRAM) ─task─▶ (half-band down at 22.05 kHz) ─▶ the app's fn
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
static uint32_t pf_task, pf_app, pf_fill, pf_isr SRAM_DATA __attribute__((used));   /* (2.0) the interrupts' count: their own
                                                     * counters (6 B of SRAM0 code each less: SLOOP's LOG build fits);
                                                     * (k2.1) pf_isr: audio_send_isr's asm adds to it too */
#define PF_T(v)        uint16_t v = prof_t()
#define PF_ADD(a, t0)  ((a) += (uint16_t)(prof_t() - (t0)))
#define PF_ISR(t0)     (pf_isr += (uint16_t)(prof_t() - (t0)))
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
#define CHUNK    AUDIO_CHUNK             /* frames per render call (audio.h: 64, a port's choice 128) */
_Static_assert(CHUNK == 64 || CHUNK == 128, "AUDIO_CHUNK: 64 or 128 (the DMA block is 128)");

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
#define SRAM1HI_BSS __attribute__((section(KSEC(".sram1hi.bss")), aligned(4)))
#define SEND_N    2048                   /* frames, power of two: L[31:16] R[15:0] */
#define SEND_SLACK 12                    /* frames the send may be off the dry before a resync */
#define RET_LAG   2                      /* return blocks kept between DMA1 and the mix */
#define PDOR1L    REG32(MBAR2 + 0x034)
#define PDOR1R    REG32(MBAR2 + 0x044)
#define INT_IIS2TXEMPTY 3                /* secondary interrupt (UM Table 9-22) */
#define INT_BASE  64                     /* INTBASE: secondary interrupt n = vector 64 + n */
#define SEND_LEVEL 6
static uint32_t send_ring[SEND_N] SRAM1HI_BSS __attribute__((used));   /* (audio_send_isr's asm reads it) */
static int32_t sbuf[CHUNK * 2] SRAM1HI_BSS;
/* (k2.1) Silence (the render returns 0: nothing written): frames of zeros written in a row to the send ring and to
 * the output blocks; once they hold nothing else (SEND_N, NBLK x BLK), nothing more is written there.  The rule:
 * work done more often than it changes anything (OPTIMIZATIONS.md section 0). */
static uint32_t s_zrun SRAM_DATA, o_zrun SRAM_DATA;
#define OUT_ZERO (NBLK * BLK)

/* the return's words: any sound in them (a block of silence from the DSP is mixed as nothing) */
static int ret_any(const uint32_t *r, uint32_t n)
{
    uint32_t o = 0;
    while (n--) o |= *r++;
    return o != 0;
}
/* (k2.1) The send parked: once the ring holds only zeros (s_zrun >= SEND_N: the interrupt has sent zeros for 1,400
 * frames and more, the ring is read 512 behind) its interrupt is masked: "the action of the IIS transmitters on FIFO
 * underrun is to repeat the last sample" (UM 17.4, interrupt sources), a zero, and the DSP hears silence as before.
 * DMA0's interrupt keeps s_rd at the dry output's frame meanwhile (no resync counted); the first block of sound
 * (rendered 512 frames ahead) unmasks it, the FIFO's underrun flag cleared then (no audio_send_unov).  11,025
 * interrupts a second less at rest (1.1 % of the CPU, PADLOOP in the emulator).  Not while RTBENCH times the send
 * (audio_send_bench). */
static volatile int send_mux;                /* (1.58) the third send on the link (audio_send_mux) */
static volatile uint8_t send_park;           /* (read each DMA0 block and each pass: the SDRAM will do) */
static void send_park_set(int on)
{
    uint16_t sr;
    __asm volatile ("move.w %%sr,%0\n\tmove.w #0x2700,%%sr" : "=d"(sr) : : "memory");   /* (DMA0's guard writes it too) */
    send_park = (uint8_t)on;
    if (on) INTERRUPTEN &= ~(1UL << INT_IIS2TXEMPTY);
    else INTERRUPTEN |= 1UL << INT_IIS2TXEMPTY;
    __asm volatile ("move.w %0,%%sr" : : "d"(sr) : "memory");
    if (!on) REG32(MBAR2 + 0x098) = 0x20000000;   /* the underrun flag of the parked time (the FIFO refilled) */
}
/* after each fill: parked once the ring is only zeros, back with the first sound */
static inline __attribute__((always_inline)) void send_park_check(void)
{
    if (s_zrun >= SEND_N && !send_mux && !audio_send_bench) {   /* (the tagged pattern: not a sample the FIFO may */
        if (!send_park) send_park_set(1);                       /*  repeat; RTBENCH: the send unparked) */
    } else if (send_park)
        send_park_set(0);
}
/* the send ring's frames w.. (n) silent, the run counted (the first 46 ms of a silence only: the SDRAM): zeros, or
 * with the third send on the link (send_mux) the tagged pattern a silent mux pass writes, each pair's second
 * frame FX_MUX_TAG (its aux zero); the run starts again when the link changes */
static uint8_t s_zmux;
static __attribute__((noinline)) void send_zero(uint32_t w, uint32_t n)
{
    uint32_t i, t;
    if (s_zmux != (uint8_t)send_mux) {
        s_zmux = (uint8_t)send_mux;
        s_zrun = 0;
    }
    t = s_zmux ? FX_MUX_TAG : 0;
    for (i = 0; i < n; i++)
        send_ring[(w + i) & (SEND_N - 1u)] = (i & 1u) ? t : 0;
    s_zrun += n;
}
#ifdef AUDIO_AUX_SRAM1M                      /* a port whose SRAM1 high area is full (JT-4000: its middle area is free) */
int32_t audio_aux[AUDIO_AUX_N] SRAM1M_BSS;
#else
int32_t audio_aux[AUDIO_AUX_N] SRAM1HI_BSS;
#endif
static volatile uint32_t s_wr SRAM_DATA __attribute__((used)), s_rd SRAM_DATA __attribute__((used));   /* render frame indices */
static uint32_t fr_base SRAM_DATA;           /* render frame index of output block 0 */
volatile uint32_t audio_send_resync SRAM_DATA;
static uint32_t send_irqs_blk SRAM_DATA;
volatile uint32_t audio_send_storm SRAM_DATA;   /* the send interrupt was turned off (storm) */
volatile uint32_t audio_send_irqs SRAM_DATA, audio_send_under SRAM_DATA, audio_send_drop, audio_send_unov;
volatile uint8_t audio_send_bench;          /* (k2.1, usbprobe's RTBENCH) send_irq keeps the ring full */
volatile uint32_t audio_ret_resync;
volatile uint32_t audio_ret_quiet;          /* (k2.2) passes whose return was not mixed: the send parked, it brought nothing */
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
/* The render's block: 512 B (1 KB with AUDIO_CHUNK=128).  (k2.2) AUDIO_BUF_SRAM1, a port's choice: in SRAM1's DMA
 * area (as fast; not loaded: cleared with the DMA blocks) for a port whose SRAM0, the one with room for its code, is
 * full (SLOOP: 92 B over with 2.2's fill; PADLOOP).  Not for JT-4000: its engine overlay takes that area. */
#ifdef AUDIO_BUF_SRAM1
static int32_t fill_buf[CHUNK * 2] SRAM1_BSS;
#else
static int32_t fill_buf[CHUNK * 2] SRAM_DATA;
#endif
static StackType_t audio_stack[AUDIO_STACK_WORDS] SRAM_DATA;
static StaticTask_t audio_tcb;           /* (1.61) SRAM when the port has room (tools/rtsram.py) */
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
/* (1.60) The level-6 interrupts off the task's stack: the effect send (11 025 a second at 44.1 kHz), the input (up to
 * 14 700) and DMA1.  An interrupt starts on the stack of the task it interrupts, in the SDRAM (the heap): each of them
 * saved and restored its registers there, 8-13 longs, ~1.5 % of the CPU at 44.1 kHz in the send alone (emulator,
 * PADLOOP: dp8 EMU_SDRAM).  The CPU still puts its 8-byte frame there (the V2 core has one A7).  (2.1) The stack is
 * the kernel's (rt_kstack, SRAM when room: the tick's and the idle loop's; was a 160-byte one of its own): from a
 * task's stack ISR6_ENTRY moves to its top and keeps the task's SP in the top word; on it already (the tick, the idle
 * loop, a handler on them) it stays, the SP kept the same way below the frame.  Then the scratch registers, and the
 * handler, a plain C function that saves what else it uses.  Level 6 does not interrupt level 6; DMA0's (level 7) can
 * come on top.  The need: the tick's ~72 B (2.0, the unit) + 20 + 4 + 36 (the input's handler) + 8 + 24 (DMA0's frame
 * and registers) of the 380.  A fault there: exc_default moves to the reset stack (start.S).  RT_KMAGIC at the
 * bottom: the audio task checks it every pass. */
_Static_assert(RT_KSTACK == 384, "ISR6_ENTRY's offsets: 380 = the task's SP, 364 = the scratch registers");
#define ISR6_ENTRY(name, handler, sec)                               \
    void name(void);                                                \
    __asm__(".section " sec ",\"ax\"\n"                              \
            "\t.balign 2\n"                                          \
            "\t.global " #name "\n"                                  \
            "\t.type   " #name ",@function\n"                        \
            #name ":\n"                                              \
            "\tcmpa.l  #rt_kstack,%sp\n"                             \
            "\tjcs     1f\n"                                         \
            "\tcmpa.l  #rt_kstack+384,%sp\n"                         \
            "\tjcs     2f\n"                                         \
            "1:\tmove.l  %sp,rt_kstack+380\n"                        \
            "\tlea     rt_kstack+364,%sp\n"                          \
            "\tjra     3f\n"                                         \
            "2:\tmove.l  %sp,-4(%sp)\n"                              \
            "\tlea     -20(%sp),%sp\n"                               \
            "3:\tmovem.l %d0-%d1/%a0-%a1,(%sp)\n"                    \
            "\tjsr     " #handler "\n"                               \
            "\tmovem.l (%sp),%d0-%d1/%a0-%a1\n"                      \
            "\tmove.l  16(%sp),%sp\n"                                \
            "\trte\n"                                                \
            "\t.size   " #name ",.-" #name "\n"                      \
            "\t.previous")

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
        if (send_park)                       /* (k2.1) the send parked: its place kept with the dry's */
            s_rd = f;
        else if (e > SEND_SLACK || e < -SEND_SLACK) {   /* the send goes with the dry output */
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

ISR6_ENTRY(audio_dma_in_isr, dma_in_irq, ".sram.text");
void dma_in_irq(void) __attribute__((used));   /* (k2.1) called only from the asm entry above: LTO must keep it */
SRAM_CODE void dma_in_irq(void)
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
/* (k2.1) 11,025 a second: the common case in assembly, no C call and no stack (5 registers into send_sv: level 6
 * does not interrupt level 6, and DMA0's level 7 saves its own); the 4 frames all rendered and not across the
 * ring's end.  Anything else (the start, an empty ring, frames left of a resync) goes to the C one through
 * ISR6_ENTRY, as before.  Was ~205 cycles a call (entry, the C prologue, a check a frame). */
static uint32_t send_sv[6] SRAM_DATA __attribute__((used));   /* a0 d0 d1 d2 a1, the PF start */
#if defined(DM_TEST) || defined(DM_RTSTATS)
#define SEND_PF0 "\tmove.w  0x4000014c,%d2\n\tmove.l  %d2,send_sv+20\n"   /* TCN0: the interrupts' time (PF_ISR) */
#define SEND_PF1 "\tmove.w  0x4000014c,%d2\n\tsub.l   send_sv+20,%d2\n\tand.l   #0xffff,%d2\n\tadd.l   %d2,pf_isr\n"
#else
#define SEND_PF0 ""
#define SEND_PF1 ""
#endif
_Static_assert(SEND_N == 2048, "audio_send_isr: the ring's mask and its last 4-frame start");
void audio_send_isr(void);
__asm__(".section .sram.text,\"ax\"\n"
        "\t.balign 2\n"
        "\t.global audio_send_isr\n"
        "\t.type   audio_send_isr,@function\n"
        "audio_send_isr:\n"
        "\tmove.l  %a0,send_sv\n"
        "\tlea     send_sv+4,%a0\n"
        "\tmovem.l %d0-%d2/%a1,(%a0)\n"
        SEND_PF0
        "\tmove.l  s_rd,%d0\n"
        "\tmove.l  s_wr,%d1\n"
        "\tsub.l   %d0,%d1\n"                    /* frames rendered ahead of r: 4..SEND_N */
        "\tsubq.l  #4,%d1\n"
        "\tcmp.l   #2044,%d1\n"
        "\tjhi     9f\n"
        "\tmove.l  %d0,%d1\n"
        "\tand.l   #2047,%d1\n"
        "\tcmp.l   #2044,%d1\n"                  /* the 4 not across the ring's end */
        "\tjhi     9f\n"
        "\taddq.l  #4,%d0\n"
        "\tmove.l  %d0,s_rd\n"
        "\tlea     send_ring,%a0\n"
        "\tlea     (%a0,%d1.l*4),%a0\n"
        "\tlea     0x80000034,%a1\n"             /* PDOR1L; PDOR1R 16 above */
        "\tmoveq   #4,%d0\n"
        "1:\tmove.l  (%a0)+,%d1\n"               /* L[31:16] R[15:0] -> each to bits 29..14 */
        "\tmove.l  %d1,%d2\n"
        "\tclr.w   %d2\n"
        "\tasr.l   #2,%d2\n"
        "\tmove.l  %d2,(%a1)\n"
        "\tswap    %d1\n"
        "\tclr.w   %d1\n"
        "\tasr.l   #2,%d1\n"
        "\tmove.l  %d1,16(%a1)\n"
        "\tsubq.l  #1,%d0\n"
        "\tjne     1b\n"
        "\taddq.l  #1,audio_send_irqs\n"
        SEND_PF1
        "\tlea     send_sv+4,%a0\n"
        "\tmovem.l (%a0),%d0-%d2/%a1\n"
        "\tmove.l  send_sv,%a0\n"
        "\trte\n"
        "9:\tlea     send_sv+4,%a0\n"             /* the rest: the C one */
        "\tmovem.l (%a0),%d0-%d2/%a1\n"
        "\tmove.l  send_sv,%a0\n"
        "\tjra     audio_send_isr_c\n"
        "\t.size   audio_send_isr,.-audio_send_isr\n"
        "\t.previous");
/* the rare cases: in the SDRAM (k2.1) */
ISR6_ENTRY(audio_send_isr_c, send_irq, ".text.audio_send_isr_c");
void send_irq(void) __attribute__((used));
void send_irq(void)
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
    if (audio_send_bench) s_wr = r + SEND_N - 4u;   /* (RTBENCH) the ring kept full: the probe's masked windows time */
    audio_send_irqs++;                               /* the common path (audio_send_isr), not this one */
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
    volatile uint32_t *vbr = kernel_vbr;
    INTERRUPTEN &= ~(1UL << INT_IIS2TXEMPTY);
    send_park = 0;
    s_zrun = 0;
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

/* packed 16-bit L:R, as PDIR2's words; on a line (KBSS16's section, one of its own: dropped with the rest) */
static uint32_t ain_ring[IN_N] __attribute__((section(".bss.a16.ain_ring"), aligned(16), used));
static volatile uint32_t ain_w SRAM_DATA __attribute__((used));   /* frames written (interrupt) */
static uint32_t in_r;                           /* frames handed on (task) */
static audio_input_fn volatile in_fn;
static void *in_ctx;
static uint32_t in_h[HB_DH + 1 + IN_PIECE];     /* the decimator's history + the new frames */
static uint32_t in_odd;                         /* a frame left over after the last even pair */
static uint32_t in_pk[IN_PIECE];
/* (LOOPER) AUDIO_INPUT_SRAM1: a port whose input always runs, at 44.1 kHz (its Makefile): the block handed on in SRAM1
 * (512 B of .sram1hi) and unpacked straight from the ring, no pass through in_pk */
#ifdef AUDIO_INPUT_SRAM1
static int32_t in_lr[2 * IN_PIECE] SRAM1HI_BSS;
#else
static int32_t in_lr[2 * IN_PIECE];
#endif
volatile uint32_t audio_input_irqs SRAM_DATA, audio_input_over, audio_input_lost;
#ifdef AUDIO_SPY
volatile audio_spy_fn audio_spy;
#endif
static volatile uint32_t ain_bits SRAM_DATA __attribute__((used));   /* the words' bits, or'ed (interrupt): 0 in IN_DATA = not one bit from the ADC */
#ifndef DM_NOLOG
static volatile uint32_t ain_frm SRAM_DATA __attribute__((used));   /* (2.2) and'ed: each word's bit 31 ^ bit 30 (~s s); bit 31 cleared = a word out of frame */
#endif
static volatile uint8_t in_gate;                /* (2.4) the codec is collapsed: the application gets silence for its input */
static volatile uint32_t in_twins, in_rails;    /* (2.2) twin frames, frames with both halves at the rails (input_drain):
                                                 * the codec's collapse, audio_input_watch */
/* (2.2, 2026-12-25) the input's level over a stretch, for codec_probe: every frame's two halves, peak and sum */
#ifndef DM_NOLOG
static volatile uint8_t in_meter;
static uint32_t m_pk[2], m_sum[2], m_n;
#endif
#define IN_DATA          0x3ffffc00UL           /* the 20-bit sample in PDIR1's word */
#define IN_TWIN          8192                   /* -12 dBFS */
#define IN_RAIL          32000

/* PDIR1's word (Table 17-26: ~s s d19..d0 0..0, the sample in bits 29:10) to 16 bits, two of them packed.  (Until
 * 2026-12-23 one bit up, the sign twice: 6 dB low; a take on the unit clipped flat at 16,384) */
#define IN_PACK(l, r) ((((l) << 2) & 0xffff0000UL) | (((r) << 2) >> 16))

/* at least 3 frames in the FIFO: 3 read (3 more came meanwhile: the interrupt comes again; nothing if the flag is gone).
 * (2.3) 14,700 a second: the common case in assembly, as the send's: no C call, no stack (its registers into ain_sv).
 * The 3 across the ring's end (3 of 2048), or no flag: the C one through ISR6_ENTRY, as before.  Both in sections of
 * their own: a port that never calls audio_input_start (SLOOP, JT-4000, the drum machine) drops them (--gc-sections) */
static uint32_t ain_sv[8] SRAM_DATA __attribute__((used));   /* a0, d0-d4 a1, the PF start */
#if defined(DM_TEST) || defined(DM_RTSTATS)
#define IN_PF0 "\tmove.w  0x4000014c,%d2\n\tmove.l  %d2,ain_sv+28\n"   /* TCN0: the interrupts' time (PF_ISR) */
#define IN_PF1 "\tmove.w  0x4000014c,%d2\n\tsub.l   ain_sv+28,%d2\n\tand.l   #0xffff,%d2\n\tadd.l   %d2,pf_isr\n"
#else
#define IN_PF0 ""
#define IN_PF1 ""
#endif
/* a frame: L before R (UM 17.4.6.3); IN_PACK */
#define IN_FRAME "\tmove.l  (%a1),%d0\n\tmove.l  32(%a1),%d1\n"
#define IN_STORE "\tlsl.l   #2,%d0\n\tlsl.l   #2,%d1\n\tswap    %d1\n\tmove.w  %d1,%d0\n\tmove.l  %d0,(%a0)+\n"
_Static_assert(IN_N == 2048, "audio_input_isr: the ring's mask and its last 3-frame start");
void audio_input_isr(void);
__asm__(".section .sram.text.input,\"ax\"\n"
        "\t.balign 2\n"
        "\t.global audio_input_isr\n"
        "\t.type   audio_input_isr,@function\n"
        "audio_input_isr:\n"
        "\tmove.l  %a0,ain_sv\n"
        "\tlea     ain_sv+4,%a0\n"
        "\tmovem.l %d0-%d4/%a1,(%a0)\n"
        IN_PF0
        "\tlea     0x80000034,%a1\n"             /* PDIR1L; PDIR1R 32 above, InterruptStat 100 */
        "\tmove.l  100(%a1),%d0\n"
        "\tbtst    #0,%d0\n"                     /* ISTAT_PDIR1FULL */
        "\tjeq     9f\n"
        "\tmove.l  ain_w,%d3\n"
        "\tmove.l  %d3,%d0\n"
        "\tand.l   #2047,%d0\n"
        "\tcmp.l   #2045,%d0\n"                  /* the 3 not across the ring's end */
        "\tjhi     9f\n"
        "\tlea     ain_ring,%a0\n"
        "\tlea     (%a0,%d0.l*4),%a0\n"
        IN_FRAME IN_STORE
        IN_FRAME IN_STORE
        IN_FRAME
        "\tmove.l  %d0,%d2\n"                    /* ain_bits |= l | r */
        "\tor.l    %d1,%d2\n"
        "\tor.l    %d2,ain_bits\n"
#ifndef DM_NOLOG
        "\tmove.l  %d0,%d2\n"                    /* ain_frm &= (l ^ l << 1) & (r ^ r << 1) */
        "\tadd.l   %d2,%d2\n"
        "\teor.l   %d0,%d2\n"
        "\tmove.l  %d1,%d4\n"
        "\tadd.l   %d4,%d4\n"
        "\teor.l   %d1,%d4\n"
        "\tand.l   %d4,%d2\n"
        "\tand.l   %d2,ain_frm\n"
#endif
        IN_STORE
        "\taddq.l  #3,%d3\n"
        "\tmove.l  %d3,ain_w\n"
        "\taddq.l  #1,audio_input_irqs\n"
        IN_PF1
        "\tlea     ain_sv+4,%a0\n"
        "\tmovem.l (%a0),%d0-%d4/%a1\n"
        "\tmove.l  ain_sv,%a0\n"
        "\trte\n"
        "9:\tlea     ain_sv+4,%a0\n"              /* the rest: the C one */
        "\tmovem.l (%a0),%d0-%d4/%a1\n"
        "\tmove.l  ain_sv,%a0\n"
        "\tjra     audio_input_isr_c\n"
        "\t.size   audio_input_isr,.-audio_input_isr\n"
        "\t.previous");
ISR6_ENTRY(audio_input_isr_c, input_irq, ".text.audio_input_isr_c");
void input_irq(void) __attribute__((used));
void input_irq(void)
{
    PF_T(pt0);
    uint32_t w = ain_w;
    if (ISTAT & ISTAT_PDIR1FULL) {
        uint32_t l0 = PDIR1L, r0 = PDIR1R, l1 = PDIR1L, r1 = PDIR1R, l2 = PDIR1L, r2 = PDIR1R;
        ain_ring[w & (IN_N - 1)] = IN_PACK(l0, r0);
        ain_ring[(w + 1) & (IN_N - 1)] = IN_PACK(l1, r1);
        ain_ring[(w + 2) & (IN_N - 1)] = IN_PACK(l2, r2);
        ain_bits |= l2 | r2;
#ifndef DM_NOLOG
        ain_frm &= (l2 ^ (l2 << 1)) & (r2 ^ (r2 << 1));
#endif
        ain_w = w + 3;
    }
    audio_input_irqs++;
    PF_ISR(pt0);
}

#ifdef AUDIO_INPUT_SRAM1
/* (2.3) n frames of the ring from r on into SRAM: by lines, 9 cycles a frame against 25 one at a time */
static void ring_read(uint32_t *d, uint32_t r, uint32_t n)
{
    while (n) {
        uint32_t p = r & (IN_N - 1), k = 1;
        if ((p & 3) || n < 4) *d = ain_ring[p];
        else {
            k = n < IN_N - p ? n >> 2 : (IN_N - p) >> 2;
            cf_lines(d, ain_ring + p, k);
            k <<= 2;
        }
        d += k, r += k, n -= k;
    }
}
#endif
/* the audio task: what came in since the last pass, to the application */
static void input_drain(void)
{
    uint32_t w = ain_w, r = in_r;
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
        {                                       /* (2.2) a piece's last frame: both halves loud and the same (3 %); both at the rails */
            uint32_t x = ain_ring[(r + n - 1) & (IN_N - 1)];
            int32_t a = (int16_t)(x >> 16), b = (int16_t)x, d = a - b;
            if (a < 0) a = -a;
            if (b < 0) b = -b;
            if (d < 0) d = -d;
            if (a >= IN_TWIN && b >= IN_TWIN && d <= a >> 5) in_twins++;
            if (a >= IN_RAIL && b >= IN_RAIL) in_rails++;
        }
#ifndef DM_NOLOG
        if (in_meter) {
            for (i = 0; i < n; i++) {
                uint32_t x = ain_ring[(r + i) & (IN_N - 1)];
                int32_t a = (int16_t)(x >> 16), b = (int16_t)x;
                if (a < 0) a = -a;
                if (b < 0) b = -b;
                if ((uint32_t)a > m_pk[0]) m_pk[0] = (uint32_t)a;
                if ((uint32_t)b > m_pk[1]) m_pk[1] = (uint32_t)b;
                m_sum[0] += (uint32_t)a, m_sum[1] += (uint32_t)b;
            }
            m_n += n;
        }
#endif
#ifdef AUDIO_SPY
        if (audio_spy)
            for (i = 0; i < n; i++) audio_spy(&ain_ring[(r + i) & (IN_N - 1)], 0, 0, 1);
#endif
        if (rate == 22050) {
            uint32_t t = in_odd + n, *h = in_h + HB_DH + in_odd;
            for (i = 0; i < n; i++)
                h[i] = ain_ring[(r + i) & (IN_N - 1)];
            m = t >> 1;
            hb_down_emac(in_pk, in_h, m);
            for (i = 0; i < HB_DH + (t & 1); i++)
                in_h[i] = in_h[2 * m + i];
            in_odd = t & 1;
        } else {
#ifdef AUDIO_INPUT_SRAM1
            int32_t *d = in_lr;
            const uint32_t *s = (const uint32_t *)in_lr + IN_PIECE;   /* (in its upper half, unpacked from there down) */
            ring_read((uint32_t *)in_lr + IN_PIECE, r, n);
            for (i = 0; i < n; i++) {
                uint32_t x = *s++;
                *d++ = ((int32_t)x >> 16) << 8;
                *d++ = (int32_t)(int16_t)x << 8;
            }
            if (in_gate) memset(in_lr, 0, n * 8u);
            in_fn(in_lr, n, in_ctx);
            r += n;
            continue;
#endif
            for (i = 0; i < n; i++)
                in_pk[i] = ain_ring[(r + i) & (IN_N - 1)];
            m = n;
        }
        for (i = 0; i < m; i++) {
            in_lr[2 * i] = ((int32_t)in_pk[i] >> 16) << 8;
            in_lr[2 * i + 1] = (int32_t)(int16_t)in_pk[i] << 8;
        }
        if (in_gate) memset(in_lr, 0, m * 8u);
        if (m)
            in_fn(in_lr, m, in_ctx);
        r += n;
    }
    in_r = r;
}

void audio_input_start(audio_input_fn fn, void *ctx)
{
    volatile uint32_t *vbr = kernel_vbr;
    audio_input_stop();
    if (!fn || !hw)
        return;
    memset(in_h, 0, sizeof in_h);
    in_odd = 0;
#ifndef DM_NOLOG
    ain_frm = ~0u;
#endif
    in_r = ain_w;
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

/* The codec: its registers are those of TI's PCM3793A / 94A (SLAS529A).  The stock firmware sets it up (Table 3:
 * FUN_0000e5e4, then the levels of FUN_0000e150) before kboot takes over, and takes it down (Table 4: FUN_0000dfe8) every
 * time before it lets go of the power.  The kernel uses it as it finds it, takes it down at the power off
 * (audio_codec_off) and, when it gives nothing (audio_input_watch), down, reset and up again (codec_cycle).
 * (LOOPER's CPU.LOG, 2026-12-23 / 25: until then the power was cut with the codec up.  By the images' times, the input was
 * good in the first boot of each image, after the stock's own power off, and dead in the three after one of ours: likely
 * the cause, not proven.  Its registers written again on top, without taking it down: both rails for seconds, then deaf) */
#define VCOM_DOWN_MS 750                        /* Table 4 step 9, Table 3 step 23: VCOM's capacitor */
#define VCOM_UP_MS   450
static const uint8_t CODEC_DOWN[][2] = {        /* Table 4: outputs and ADC muted, front end, VCOM; the wait; the rest */
    { 0x44, 0x7f }, { 0x45, 0x7f }, { 0x51, 0x30 }, { 0x58, 0x11 }, { 0x49, 0xfc }, { 0x52, 0x00 }, { 0x5a, 0x00 },
    { 0x4a, 0x00 }, /* wait */ { 0x49, 0xe0 }, { 0x48, 0x00 }, { 0x49, 0x00 } };
#define DOWN_WAIT 8u                            /* before this one */
static const uint8_t CODEC_UP[][2] = {          /* Table 3 in the stock's order, its last values */
    { 0x40, 0x33 }, { 0x41, 0x33 }, { 0x42, 0x73 }, { 0x43, 0x73 }, { 0x44, 0x3f }, { 0x45, 0x3f }, { 0x46, 0x00 },
    { 0x4b, 0x80 }, { 0x51, 0x00 }, { 0x7d, 0x1c }, { 0x5a, 0x00 }, { 0x49, 0xe0 }, { 0x56, 0x01 }, { 0x48, 0x03 },
    { 0x58, 0x11 }, { 0x49, 0xfc }, { 0x4c, 0x03 }, { 0x4a, 0x01 }, { 0x52, 0x3f }, { 0x57, 0x11 }, { 0x4f, 0x0c },
    { 0x50, 0x0c }, /* wait */ { 0x49, 0xff }, { 0x59, 0x77 }, { 0x4a, 0x03 } };
#define UP_WAIT 22u
static int8_t in_mode[2] = { -1, -1 };          /* audio_input_source's last */

/* ms by the tick timer's own count, its interrupt masked (delay_loops takes 4 times what it says); 20,000 reads at most
 * each, for a timer that does not run (a panic before the scheduler) */
static void wait_masked(uint32_t ms)
{
    uint32_t last = TCN1, c, k;
    while (ms--)
        for (k = 20000; k; k--) {
            c = TCN1;
            if (c < last) k = 1;                /* round */
            last = c;
        }
}
static int codec_down(int off)                  /* off: interrupts masked for good, no locks, no tasks */
{
    uint32_t i;
    int bad = 0;
    for (i = 0; i < sizeof CODEC_DOWN / sizeof CODEC_DOWN[0]; i++) {
        uint16_t w[2] = { CODEC_DOWN[i][0], CODEC_DOWN[i][1] };
        if (i == DOWN_WAIT) {
            if (off) wait_masked(VCOM_DOWN_MS + 10);
            else delay_ms(VCOM_DOWN_MS);
        }
        bad |= off ? qspi_xfer(QSPI_CODEC, w, 2) : codec_write(w, 2);
    }
    return bad;
}

/* the power off's (hw_power_off), interrupts masked: 0.8 s */
void audio_codec_off(void)
{
    GPIO_OUT |= AUDIO_MUTE_BIT;
    codec_down(1);
}

/* down, reset (0x55), up: 1.2 s, the output muted.  (2.4) A step a call: the watch runs in the UI's task, which waits for
 * none of it.  1: not done yet.  The waits are the least there must be */
static uint16_t cyc_at;                         /* the next write, from 1; 0: none to do */
static int codec_cycle(uint32_t now)
{
    static const uint8_t RST[][2] = { { 0x55, 0x80 } };
    static uint32_t t;
    static int bad;
    const uint32_t nd = sizeof CODEC_DOWN / sizeof CODEC_DOWN[0], nu = sizeof CODEC_UP / sizeof CODEC_UP[0];
    if (!cyc_at) {
        gpio_out_modify(AUDIO_MUTE_BIT, AUDIO_MUTE_BIT);
        cyc_at = 1, bad = 0, t = now;
    }
    for (;;) {
        uint32_t i = cyc_at - 1u;
        const uint8_t *q = i < nd ? CODEC_DOWN[i] : i == nd ? RST[0] : CODEC_UP[i - nd - 1u];
        uint32_t ms = i == DOWN_WAIT ? VCOM_DOWN_MS : i == nd + 1u ? 10u : i == nd + 1u + UP_WAIT ? VCOM_UP_MS : 0;
        uint16_t w[2];
        if (i == nd + 1u + nu) break;
        if (ms && now - t <= ms) return 1;
        w[0] = q[0], w[1] = q[1];
        bad |= codec_write(w, 2);
        t = now;
        cyc_at++;
    }
    if (in_mode[0] >= 0) bad |= audio_input_source(in_mode[0], in_mode[1]);
    gpio_out_modify(AUDIO_MUTE_BIT, 0);
    cyc_at = 0;
    klog("codec: zeros in, off and on %d", bad);
    return 0;
}

/* An ADC is never silent to the last of 20 bits: a second of exact zeros is a codec that does not work.  Cycled, twice at
 * most, then left alone (audio_input_dead 3) until it gives something.  What comes in the first CODEC_SETTLE ms after a
 * cycle does not count: its way up is not a sign of life.
 * (2.2, 2026-12-25) The codec's collapse: both ADCs past full scale, then the same waveform on both channels, sample by sample
 * (LOOPER, the unit: 1.5 s, the jack at high gain and the mic at its own alike, then deaf: 30 dB under the mic's noise floor;
 * no write to the codec then).  input_drain looks at a piece's last frame (~690 a second).  In 300 ms, COLLAPSE_TW twins
 * (-12 dBFS or more, within 3 %) and COLLAPSE_RAIL frames with both at the rails: from then on the application gets silence
 * for its input (in_gate), until neither comes for COLLAPSE_END ms.  (2.4) Nothing else: the output plays on and the codec is
 * left alone.  Until then the output was muted and the codec asked (codec_probe) in the UI's task: LOOPER on the unit
 * (2026-12-26), a collapse while a WAV was made into a loop: keys, screen and loops stopped 3 s, and the probe's fourth step
 * (the gains written again) brought the rails back, so 3 s more.  No write ever cured one (ARCHITECTURE.md 5.6).
 * The collapse on the unit: 92 twins and 13 at the rails in 400 ms; 60 s of good input: 2 twins at most, no rails.  A mono
 * source into both inputs at the same gain makes twins, not rails: only one that clips both would be taken for it */
#ifndef DM_NOLOG
/* (2.2, 2026-12-25 b; log builds only) What is wrong when the input goes: asked of the codec itself, a step at a time.  The ADC's side
 * (0x51 format and mute, 0x52 power, 0x57 the inputs, 0x5A, the gains; 0x53..0x59 as the stock leaves them) written again
 * with the stock's values, one register or group at a time, then the mic switches turned over and back; after each the
 * input's level over PROBE_METER ms goes to audio_probe_row (the application logs the rows): the step that brings the
 * level back is what was wrong, none: it is not in the registers.  No reset, VCOM untouched, the output plays on but
 * for the switches' two steps: 3 s of the caller, so (2.4) only when it is asked for (audio_input_probe; why: 3). */
#define PROBE_SETTLE  200u
#define PROBE_METER   200u
volatile uint32_t audio_probe_n;
uint16_t audio_probe_row[AUDIO_PROBE_ROWS][6];
static volatile uint8_t probe_rq;
void audio_input_probe(void) { probe_rq = 1; }
static int w2(unsigned reg, unsigned val);
static void probe_row(unsigned why, unsigned stage)
{
    uint16_t *q = audio_probe_row[audio_probe_n % AUDIO_PROBE_ROWS];
    uint32_t k;
    m_pk[0] = m_pk[1] = m_sum[0] = m_sum[1] = m_n = 0;
    in_meter = 1;
    delay_ms(PROBE_METER);
    in_meter = 0;
    q[0] = (uint16_t)why, q[1] = (uint16_t)stage;
    for (k = 0; k < 2; k++) {
        uint32_t av = m_n ? m_sum[k] / (m_n / 10u + 1u) : 0xffffu;     /* 10 x the mean of |x| */
        q[2 + k] = (uint16_t)(m_pk[k] > 0xffffu ? 0xffffu : m_pk[k]);
        q[4 + k] = (uint16_t)(av > 0xffffu ? 0xffffu : av);
    }
    audio_probe_n++;
}
static int codec_probe(unsigned why)
{
    int bad = 0;
    unsigned st = 0;
    probe_row(why, st++);                       /* 0: as it is */
#define PROBE_STEP() (delay_ms(PROBE_SETTLE), probe_row(why, st++))
    bad |= w2(0x57, 0x11);                      /* 1: the inputs' selector */
    PROBE_STEP();
    bad |= w2(0x52, 0x3f);                      /* 2: the ADCs', gain amplifiers' and mic bias's power */
    PROBE_STEP();
    bad |= w2(0x51, 0x00);                      /* 3: the ADC's format, mute, high-pass */
    PROBE_STEP();
    bad |= w2(0x5a, 0x00);                      /* 4: the boost and the gains */
    if (in_mode[0] >= 0) bad |= audio_input_source_part(in_mode[0], in_mode[1], AUDIO_IN_GA | AUDIO_IN_GB);
    PROBE_STEP();
    bad |= w2(0x53, 0x00) | w2(0x54, 0x00) | w2(0x56, 0x01) | w2(0x58, 0x11) | w2(0x59, 0x77);   /* 5: the rest up to 0x59 */
    PROBE_STEP();
    if (in_mode[0] >= 0) {                      /* (the switches click: the output muted for these two, 0.8 s) */
        uint32_t sw = GPIO_OUT & (MIC_A_BIT | MIC_B_BIT), mu = GPIO_OUT & AUDIO_MUTE_BIT;
        gpio_out_modify(AUDIO_MUTE_BIT, AUDIO_MUTE_BIT);
        gpio_out_modify(MIC_A_BIT | MIC_B_BIT, sw ^ (MIC_A_BIT | MIC_B_BIT));    /* 6: the mic switches the other way */
        PROBE_STEP();
        gpio_out_modify(MIC_A_BIT | MIC_B_BIT, sw);                              /* 7: and back */
        PROBE_STEP();
        gpio_out_modify(AUDIO_MUTE_BIT, mu);
    }
#undef PROBE_STEP
    return bad;
}
#endif
static int w2(unsigned reg, unsigned val)
{
    uint16_t w[2] = { (uint16_t)reg, (uint16_t)val };
    return codec_write(w, 2);
}

#define CODEC_SETTLE  500u
#define COLLAPSE_TW   40u
#define COLLAPSE_RAIL 6u
#define COLLAPSE_END  500u
volatile uint8_t audio_input_dead;
volatile uint32_t audio_codec_sets, audio_codec_collapses, audio_input_twins, audio_input_rails, audio_input_frm, audio_input_resync;
static int collapse_watch(uint32_t now)         /* 1: the codec is collapsed */
{
    static uint32_t t_win, t_last, t_seen, r_seen, tw[3], rw[3];
    static uint8_t on, k;
    uint32_t t = in_twins, r = in_rails;
    if (now - t_win >= 100u) {                  /* the next of three 100 ms buckets */
        k = (uint8_t)((k + 1u) % 3u);
        tw[k] = rw[k] = 0;
        t_win = now;
    }
    if (t != t_seen || r != r_seen) t_last = now;
    tw[k] += t - t_seen, rw[k] += r - r_seen;
    t_seen = t, r_seen = r;
    audio_input_twins = t, audio_input_rails = r;
    if (!on && tw[0] + tw[1] + tw[2] >= COLLAPSE_TW && rw[0] + rw[1] + rw[2] >= COLLAPSE_RAIL) {
        in_gate = 1;
        klog("codec: collapse, input gated");
        on = 1;
    }
    if (!on) return 0;
    if (now - t_last < COLLAPSE_END) return 1;
    on = 0;
    in_gate = 0;
    audio_codec_collapses++;
    klog("codec: collapse over, input open");
    ain_bits = 0;
    return 1;
}
/* the ADC's registers again, the stock's values (no VCOM, no reset: < 1 ms) */
static int codec_again(void)
{
    int bad = w2(0x57, 0x11) | w2(0x52, 0x3f) | w2(0x51, 0x00) | w2(0x5a, 0x00) | w2(0x53, 0x00) | w2(0x54, 0x00) |
              w2(0x56, 0x01) | w2(0x58, 0x11) | w2(0x59, 0x77);
    if (in_mode[0] >= 0) bad |= audio_input_source(in_mode[0], in_mode[1]);
    return bad;
}
void audio_input_watch(void)
{
    static uint32_t t0;                         /* the last time it was alive, or cycled */
    static uint8_t on;
    uint32_t now = uptime_ms();
    if (cyc_at) {                               /* (2.4) the codec on its way down and up: a step a call */
        if (codec_cycle(now)) return;
        audio_codec_sets++;
        audio_input_dead++;
        ain_bits = 0;
        t0 = uptime_ms();
        return;
    }
    if (!in_fn) {
        on = 0;
        return;
    }
#ifndef DM_NOLOG
    if (!(ain_frm & 0x80000000UL)) {             /* (diagnostic) words out of frame, the FIFO's L / R resync */
        audio_input_frm++;
        ain_frm = ~0u;
    }
    if (ISTAT & (1UL << 11)) {
        audio_input_resync++;
        ISTAT = 1UL << 11;
    }
#endif
    if (collapse_watch(now)) {
        t0 = uptime_ms(), on = 1;
        ain_bits = 0;
        return;
    }
#ifndef DM_NOLOG
    if (probe_rq) {                             /* (asked: audio_input_probe) */
        probe_rq = 0;
        klog("codec: probe asked %d", codec_probe(3));
        t0 = uptime_ms(), on = 1;
        ain_bits = 0;
        return;
    }
#endif
    if (on && audio_input_dead && now - t0 < CODEC_SETTLE) {
        ain_bits = 0;
        return;
    }
    if (!on || (ain_bits & IN_DATA)) {
        if (on && audio_input_dead) klog("codec: alive, %ums", (unsigned)(now - t0));
        if (on) audio_input_dead = 0;
        ain_bits = 0;
        t0 = now, on = 1;
        return;
    }
    if (now - t0 < 1000u || audio_input_dead >= 3) return;
    if (!audio_input_dead) {                    /* first its registers again */
        int r = codec_again();
        audio_codec_sets++;
        klog("codec: zeros in, set again %d", r);
    } else if (audio_input_dead < 2) {
        codec_cycle(now);                       /* (its first steps; the rest: above) */
        return;
    } else klog("codec: dead %08x %08x", (unsigned)DATAINCONTROL, (unsigned)IIS1CONFIG);
    audio_input_dead++;
    ain_bits = 0;
    t0 = uptime_ms();
}

/* FUN_0000db10 for each channel (A = left, B = right): its mic switch, then 0x57 (each channel's input "1",
 * FUN_0000d8a8), 0x5A (FUN_0000d9bc: 0) and the gains 0x4F (A) / 0x50 (B) (FUN_0000da28: Low 0x0C, Mid / High 0x16,
 * Ext. High 0x20) */
int audio_input_source_part(int mode_a, int mode_b, unsigned parts)
{
    static const uint8_t gain[AUDIO_IN_MODES] = { 0x0c, 0x16, 0x0c, 0x16, 0x20 };
    uint16_t w[2];
    uint32_t sr;
    int bad = 0;
    if (mode_a < 0 || mode_a >= AUDIO_IN_MODES || mode_b < 0 || mode_b >= AUDIO_IN_MODES)
        return -1;
    in_mode[0] = (int8_t)mode_a, in_mode[1] = (int8_t)mode_b;
    if (parts & AUDIO_IN_SW) {
        sr = irq_disable();
        GPIO_FUNCTION |= MIC_A_BIT | MIC_B_BIT;    /* (as the stock firmware leaves them: GPIO outputs) */
        GPIO_ENABLE |= MIC_A_BIT | MIC_B_BIT;
        irq_restore(sr);
        gpio_out_modify(MIC_A_BIT | MIC_B_BIT, (mode_a <= AUDIO_IN_MIC_HIGH ? MIC_A_BIT : 0) |
                                               (mode_b <= AUDIO_IN_MIC_HIGH ? MIC_B_BIT : 0));
    }
    /* (2026-12-25 b) a register a frame, as the stock's FUN_0000d8a8 / d9bc / da28 (until then the two gains in one frame
     * of three bytes, the register after them 0x51: the ADC's mute and format) */
    if (parts & AUDIO_IN_57) w[0] = 0x57, w[1] = 0x11, bad |= codec_write(w, 2);
    if (parts & AUDIO_IN_5A) w[0] = 0x5a, w[1] = 0x00, bad |= codec_write(w, 2);
    if (parts & AUDIO_IN_GA) w[0] = 0x4f, w[1] = gain[mode_a], bad |= codec_write(w, 2);
    if (parts & AUDIO_IN_GB) w[0] = 0x50, w[1] = gain[mode_b], bad |= codec_write(w, 2);
    return bad ? -2 : 0;
}
int audio_input_source(int mode_a, int mode_b)
{
    return audio_input_source_part(mode_a, mode_b, AUDIO_IN_ALL);
}

static void dma_start(void)
{
    volatile uint32_t *vbr = kernel_vbr;
    int ch;
    b24 = MPARK & MPARK_BCR24BIT;
    for (ch = DMA_OUT; ch <= DMA_IN; ch++) {
        DCR_DMA(ch) = 0;
        DSR_DMA(ch) = DSR_DONE;
    }
    memset(silence, 0, sizeof silence);
    memset(out_blk, 0, sizeof out_blk);
    memset(fill_buf, 0, sizeof fill_buf);
    o_zrun = OUT_ZERO;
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

/* 24-bit mix -> 16 bits (PDOR3 keeps 16 MSB), rounded, saturated; (k2.1) cfint.h cf_pack_dac: one compare a
 * channel and swap + move.w, the same bits (tools/cfint/check.sh) */
#define pack(l, r) cf_pack_dac((l), (r))

#ifndef AUDIO_FULL_ONLY                          /* (k2.1) a port at 44.1 kHz only: none of it (1.7 KB of SRAM) */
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
static uint32_t hb_z;                            /* (k2.1) zeros pushed in a row: HB_H, the history all zero */
SRAM_CODE static void fill_half(uint32_t *dst, uint32_t n, const uint32_t *ret, int32_t *buf)
{
    uint32_t m = n / 2, i, w;
    int snd;
    PF_T(pf0);
    snd = render(buf, sbuf, m, render_ctx);
    PF_T(pf1);
    PF_ADD(pf_app, pf0);
    if (!snd && (calib == 1 || (ret && ret_gain && ret_any(ret, n)))) {
        memset(buf, 0, m * 8u);                  /* (the rare cases of a silent render: as a block of zeros, the */
        memset(sbuf, 0, m * 8u);                 /*  impulse, the effect's tail mixed) */
        snd = 1;
    } else if (snd == AUDIO_DRY && (calib == 1 || send_mux)) {   /* (k2.2: the impulse, the third send's pass: the */
        memset(sbuf, 0, m * 8u);                                 /*  send as zeros) */
        snd = 1;
    }
    if (calib == 1) {
        sbuf[0] = sbuf[1] = 0x400000;
        calib_f0 = frames_total;
        calib = 2;
    }
    w = frames_total;
    if ((int32_t)(w - s_rd) > SEND_N - (int32_t)n) audio_send_drop += n;
    if (send_mux && snd) {                       /* (1.58) the third send in each pair's second frame, tagged; (k2.2)
                                                  * not in a silence: sbuf is not written then, send_zero's pattern */
        for (i = 0; i < m; i++) {
            send_ring[(w + 2 * i) & (SEND_N - 1)] = pack(sbuf[2 * i], sbuf[2 * i + 1]);
            send_ring[(w + 2 * i + 1) & (SEND_N - 1)] = (pack(audio_aux[i], 0) & 0xffff0000UL) | FX_MUX_TAG;
            audio_aux[i] = 0;
        }
        s_zrun = 0;
    } else if (snd == 1) {
        for (i = 0; i < m; i++) {
            uint32_t x = pack(sbuf[2 * i], sbuf[2 * i + 1]);
            send_ring[(w + 2 * i) & (SEND_N - 1)] = x;
            send_ring[(w + 2 * i + 1) & (SEND_N - 1)] = x;
        }
        s_zrun = 0;
    } else if (s_zrun < SEND_N || s_zmux != (uint8_t)send_mux)
        send_zero(w, n);
    s_wr = w + n;
    send_park_check();
    if (ret) {
        int32_t g = ret_gain;
        if (calib == 2)
            for (i = 0; i < n; i++) {
                int32_t l = (int32_t)ret[i] >> 16;
                if (l > 8192 || l < -8192) { calib_g = frames_total + i; calib = 3; break; }
            }
        if (g && snd == AUDIO_DRY && s_zrun >= SEND_N && !ret_any(ret, n)) {   /* (k2.2) nothing sent for a ring */
            audio_ret_quiet++;                                                 /* and nothing back: not mixed */
            g = 0;
        }
        if (g && snd)                            /* (silent: the return silent too, above) */
            for (i = 0; i < m; i++) {
                uint32_t a = ret[2 * i], b = ret[2 * i + 1];
                buf[2 * i] += ((((int32_t)a >> 16) + ((int32_t)b >> 16)) * g) >> 8;
                buf[2 * i + 1] += (((int32_t)(int16_t)a + (int32_t)(int16_t)b) * g) >> 8;
            }
    }
    if (post) {
        PF_T(pp0);
        snd = post(buf, &hb_p[HB_H], m, snd != 0, post_ctx);   /* (k2.2: AUDIO_PACKED, the history's new words written) */
        PF_T(pp1);
        PF_POST(pp0, pp1);
    }
    if (!hb_on) {                                /* from silence (the first block, after full rate) */
        for (i = 0; i < HB_H; i++) hb_p[i] = 0;
        hb_on = 1;
        hb_z = HB_H;
    }
    if (snd || hb_z < HB_H) {                    /* sound, or the filter's history still holds some */
        if (snd == AUDIO_PACKED)
            hb_z = 0;
        else if (snd) {
            for (i = 0; i < m; i++)
                hb_p[HB_H + i] = hb_pack(buf[2 * i], buf[2 * i + 1]);
            hb_z = 0;
        } else {
            memset(&hb_p[HB_H], 0, m * 4u);
            hb_z += m;
        }
        hb_up_emac(dst, hb_p, m);
        for (i = 0; i < HB_H; i++)
            hb_p[i] = hb_p[m + i];
        o_zrun = 0;
    } else if (o_zrun < OUT_ZERO) {              /* the history all zero: zeros out, until the blocks hold nothing else */
        memset(dst, 0, n * 4u);
        o_zrun += n;
    }
    frames_total += n;
    PF_ADD(pf_fill, pf1);
}
#endif

/* (1.56) the full-rate path on its own: in the SRAM, unless the port only runs at half rate (AUDIO_HALF_ONLY in
 * its CFLAGS, SLOOP): then it is cold (silence before the start, the test tone) and stays in the SDRAM, ~700 B
 * of SRAM for the port's own hot code.  (k2.1) The other way, AUDIO_FULL_ONLY (a port at 44.1 kHz only: the drum
 * machine, JT-4000, PADLOOP's 44.1 build): no half-rate path at all */
#ifdef AUDIO_HALF_ONLY
#define FULL_CODE __attribute__((noinline))
#else
#define FULL_CODE SRAM_CODE __attribute__((noinline))
#endif
static void fill_full(uint32_t *dst, uint32_t n, const uint32_t *ret);

SRAM_CODE static void fill(uint32_t *dst, uint32_t n, const uint32_t *ret)
{
#ifndef AUDIO_FULL_ONLY
    if (
#ifndef AUDIO_HALF_ONLY                      /* (k2.1) a half-rate-only port: no rate to look at (audio_start) */
        rate == 22050 &&
#endif
        render && running
#ifdef DM_TEST
        && !tone_left
#endif
        ) {
        fill_half(dst, n, ret, fill_buf);
        return;
    }
#endif
    fill_full(dst, n, ret);
}

FULL_CODE static void fill_full(uint32_t *dst, uint32_t n, const uint32_t *ret)
{
    int32_t *buf = fill_buf;
    uint32_t i, w;
    int32_t g;
    int sent = 0, snd = 0;
#ifndef AUDIO_FULL_ONLY
    hb_on = 0;
#endif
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
        snd = 1;
    } else
#endif
    if (render && running) {
#ifdef DM_TEST
        uint32_t t0 = cpu_us(), dt;
#endif
        PF_T(pf0);
        snd = render(buf, sbuf, n, render_ctx);   /* (k2.1) 0: silence, neither buffer written */
        PF_ADD(pf_app, pf0);
        sent = 1;
#ifdef DM_TEST                               /* render time: test build only */
        dt = cpu_us() - t0;
        if (dt > audio_render_max_us) audio_render_max_us = dt;
        audio_render_sum_us += dt;
        audio_render_n++;
#endif
    }
    if (!snd && (calib == 1 || (ret && ret_gain && ret_any(ret, n)))) {
        memset(buf, 0, n * 8);               /* (the rare cases of silence: as a block of zeros, the impulse, the */
        memset(sbuf, 0, n * 8);              /*  effect's tail mixed) */
        snd = 1;
    } else if (snd && !sent)
        memset(sbuf, 0, n * 8);              /* (the test tone) */
    else if (snd == AUDIO_DRY && (calib == 1 || send_mux)) {   /* (k2.2: the impulse, the third send's pass: the */
        memset(sbuf, 0, n * 8);                                /*  send as zeros) */
        snd = 1;
    }
    if (calib == 1) {                        /* latency check: one impulse on the send */
        sbuf[0] = sbuf[1] = 0x400000;
        calib_f0 = frames_total;
        calib = 2;
    }
    w = frames_total;                        /* the send ring is indexed like the output */
    if ((int32_t)(w - s_rd) > SEND_N - (int32_t)n) audio_send_drop += n;   /* unread frames overwritten */
    g = ret ? ret_gain : 0;                  /* (Q15 under 32768: audio_fx_return; a 16 x 16 multiply) */
    if (ret && calib == 2)                   /* where the impulse comes back (not mixed) */
        for (i = 0; i < n; i++) {
            int32_t l = (int32_t)ret[i] >> 16;
            if (l > 8192 || l < -8192) { calib_g = frames_total + i; calib = 3; break; }
        }
    i = 0;
    if (snd != 1) {                          /* (k2.1) silence, (k2.2) or the send's alone (AUDIO_DRY): zeros in the
                                              * ring, until it holds nothing else */
        if (s_zrun < SEND_N || s_zmux != (uint8_t)send_mux) send_zero(w, n);
        if (snd && g) {                      /* the return under the dry: unless the ring is all zeros (the send
                                              * parked) and it brings nothing back */
            if (s_zrun >= SEND_N && !ret_any(ret, n))
                audio_ret_quiet++;
            else {
                const uint32_t *rp = ret;
                int32_t *b = buf;
                for (i = 0; i < n; i++, b += 2) {
                    uint32_t x = *rp++;
                    b[0] += ((int32_t)(int16_t)(x >> 16) * (int16_t)g) >> 7;
                    b[1] += ((int32_t)(int16_t)x * (int16_t)g) >> 7;
                }
            }
        }
    } else if (send_mux && sent) {           /* (1.58) the third send: each pair's mean send, then its mean aux, tagged */
        for (; i + 1 < n; i += 2) {
            send_ring[(w + i) & (SEND_N - 1)] = pack((sbuf[2 * i] + sbuf[2 * i + 2]) >> 1, (sbuf[2 * i + 1] + sbuf[2 * i + 3]) >> 1);
            send_ring[(w + i + 1) & (SEND_N - 1)] =
                (pack((audio_aux[i] + audio_aux[i + 1]) >> 1, 0) & 0xffff0000UL) | FX_MUX_TAG;
        }
        memset(audio_aux, 0, sizeof audio_aux);
        for (; i < n; i++)
            send_ring[(w + i) & (SEND_N - 1)] = pack(sbuf[2 * i], sbuf[2 * i + 1]);
        if (g)
            for (i = 0; i < n; i++) {
                buf[2 * i] += ((int32_t)(int16_t)(ret[i] >> 16) * (int16_t)g) >> 7;
                buf[2 * i + 1] += ((int32_t)(int16_t)ret[i] * (int16_t)g) >> 7;
            }
        s_zrun = 0;
    } else {                                 /* (k2.1) the send and the return in one pass, the ring by its runs */
        const int32_t *sb = sbuf;
        const uint32_t *rp = ret;
        int32_t *b = buf;
        uint32_t left = n, k = w & (SEND_N - 1);
        while (left) {
            uint32_t run = SEND_N - k < left ? SEND_N - k : left, j;
            uint32_t *q = &send_ring[k];
            if (g)
                for (j = 0; j < run; j++, sb += 2, b += 2) {
                    uint32_t x = *rp++;
                    *q++ = pack(sb[0], sb[1]);
                    b[0] += ((int32_t)(int16_t)(x >> 16) * (int16_t)g) >> 7;
                    b[1] += ((int32_t)(int16_t)x * (int16_t)g) >> 7;
                }
            else
                for (j = 0; j < run; j++, sb += 2)
                    *q++ = pack(sb[0], sb[1]);
            left -= run;
            k = 0;
        }
        s_zrun = 0;
    }
    s_wr = w + n;
    send_park_check();
    if (sent && post) {                      /* the application's stage on the whole mix */
        PF_T(pp0);
        snd = post(buf, dst, n, snd != 0, post_ctx);
        PF_ADD(pf_app, pp0);
    }
    if (snd == AUDIO_PACKED)                 /* (k2.2) the post wrote the block's words itself */
        o_zrun = 0;
    else if (snd) {
        const int32_t *b = buf;
        uint32_t *d = dst, *e = dst + n;
        while (d < e) {
            *d++ = pack(b[0], b[1]);
            b += 2;
        }
        o_zrun = 0;
    } else if (o_zrun < OUT_ZERO) {          /* silence: zeros, until the output blocks hold nothing else */
        memset(dst, 0, n * 4u);
        o_zrun += n;
    }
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
#ifdef AUDIO_SPY
    if (audio_spy) audio_spy(0, dst, ret, BLK);
#endif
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
        if (rt_kstack[0] != RT_KMAGIC)       /* (2.1) the tick's, the idle loop's, the level-6 handlers' (rtos.h) */
            panic("kernel stack");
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
                if ((st & 0x20000000) && !send_park) audio_send_unov++;   /* the send interrupt was late (not: parked) */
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
    p->task = pf_task, p->app = pf_app, p->fill = pf_fill, p->isr = pf_isr;
    p->isr_n = audio_irqs + audio_in_irqs + audio_send_irqs + audio_input_irqs;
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
void audio_fx_return(int32_t q15)        { ret_gain = q15 > 32767 ? 32767 : q15; }   /* (k2.1: fill_full's 16 x 16) */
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
#ifdef AUDIO_FULL_ONLY
    if (r != 44100) panic("audio_start %u: an AUDIO_FULL_ONLY build", (unsigned)r);
#endif
#ifdef AUDIO_HALF_ONLY
    if (r != 22050) panic("audio_start %u: an AUDIO_HALF_ONLY build", (unsigned)r);
#endif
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

uint32_t stack_used(const uint32_t *bottom, uint32_t words)
{
    uint32_t i = 0;
    while (i < words && bottom[i] == 0xa5a5a5a5u)
        i++;
    return (words - i) * 4u;
}

/* (2.1) the kernel's stack (the tick, the panel's scan in it, the idle loop, the level-6 handlers), the audio task's,
 * the app's */
void kernel_stacks(uint32_t used[3])
{
#if RT_STATS                                     /* the stacks filled (rt.c) */
    used[0] = stack_used(rt_kstack + 1, RT_KSTACK / 4 - 1);   /* word 0 the magic */
    used[1] = stack_used((const uint32_t *)audio_stack, AUDIO_STACK_WORDS);
    used[2] = rt_stack_used(sys_app_task());
#else
    used[0] = used[1] = used[2] = 0;
#endif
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
