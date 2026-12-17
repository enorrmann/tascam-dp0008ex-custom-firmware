/*
 * dmacopy.c: memory-to-memory copies by DMA channel 2, asynchronous (kernel 1.57, PORTING.md rule 25).
 *
 * The DMA moves between the SDRAM and SRAM1 (not SRAM0, not the flash) while the CPU runs; a copy ends with an
 * interrupt (level DMAC_IPL) that starts the next one queued. The CPU's own copy is memcpy (movem by lines);
 * what each costs is in usbprobe's EMUCAL (dma_*_us, cpu_rd_us, cpu_wr_us, cpu_sdram_dma_us: the bus the CPU
 * loses meanwhile).
 *
 *   t = dma_copy(dst, src, n);     queue it; returns a ticket (0: done already, by the CPU: see below)
 *   dma_copy_done(t)               1 once it is in place
 *   dma_copy_wait(t)               until then (spins: copies take microseconds); 0, or -1 on a time-out
 *   dma_copy_errors()              bus errors and time-outs so far
 *   dma_copy_sync(dst, src, n)     both
 *
 * Three ways, the caller picks (dma_copy_ex's mode; OPTIMIZATIONS.md section 3 has the figures):
 *   DMA_SHARE  BWC 001, the default (dma_copy): the core keeps priority, the DMA takes the gaps. For a copy beside
 *              real work: the audio, an engine.
 *   DMA_FAST   BWC 000: the DMA first, the fastest (lines 21 us/KB to SRAM1, 30 SDRAM to SDRAM), but every SDRAM
 *              access of the CPU waits out the copy. Only where nothing real-time touches the SDRAM meanwhile (a load
 *              at start-up, the audio stopped), or for a copy short enough that the wait does not matter.
 *   DMA_CPU    memcpy now (movem lines, 29 / 35 us/KB): small copies, the data needed at once, or ends the DMA
 *              cannot reach.
 * BWC = 001 by default, not 000: with 000 the DMA has priority over the core (UM 9.7.1.1) and the CPU's SDRAM accesses stall
 * for the whole copy (chip: 1000 loads 404 us alone, 1351 us beside a line copy; queueing 102 KB took 2.7 ms).
 * With BWC != 0 and MPARK's park-on-core (0x41) the core keeps the bus and the DMA takes the gaps: SRAM code
 * (the engines) leaves it all of them.
 * Line transfers (16 bytes, the SDRAM's burst) when dst, src and n are multiples of 16, else longs when of 4.
 * Anything else, or an end in SRAM0 / the flash, or a full queue, is copied by the CPU at once (ticket 0).
 * The ISR and the queue stay in SDRAM: a few words a copy, not hot (SRAM is for the per-sample work, rule 19).
 */
#include <string.h>
#include "kernel.h"
#include "mcf5249.h"
#include "board.h"

#define DMAC_CH   2
#define DMAC_IPL  2                     /* free: 3 tick, 4 QSPI, 5 UART, 6/7 audio (autovectors are per level) */
#define DMAC_Q    16u                   /* a power of 2 */
#define DMAC_MAXB 0xFFF0u               /* per transfer (BCR 16 bits when BCR24BIT = 0) */

struct dmac_job { uint32_t dst, src, n, ticket, bwc; };

static struct dmac_job q[DMAC_Q];
static volatile uint32_t q_r, q_w, t_issued, t_done, dmac_err;
static volatile int running;
static int dmac_on;
uint32_t dma_copy_jobs, dma_copy_cpu;

static int dma_reach(uint32_t a, uint32_t n)       /* the SDRAM or SRAM1 */
{
    uint32_t e = a + n;
    if (a < 0x00800000u && e <= 0x00800000u) return 1;                          /* SDRAM, 8 MB */
    if (a >= 0xA0010000u && e <= 0xA0020000u) return 1;                         /* SRAM1 */
    return 0;
}

/* start q[q_r]'s next piece; called with the interrupt masked or from it */
static void dmac_kick(void)
{
    struct dmac_job *j = &q[q_r & (DMAC_Q - 1)];
    uint32_t n = j->n > DMAC_MAXB ? DMAC_MAXB : j->n, sz = ((j->dst | j->src | n) & 15) ? 0 : 3;
    DCR_DMA(DMAC_CH) = 0;
    DSR_DMA(DMAC_CH) = DSR_DONE;
    SAR_DMA(DMAC_CH) = j->src;
    DAR_DMA(DMAC_CH) = j->dst;
    BCR_DMA(DMAC_CH) = (MPARK & MPARK_BCR24BIT) ? n : n << 16;
    j->dst += n, j->src += n, j->n -= n;
    running = 1;
    DCR_DMA(DMAC_CH) = DCR_INT | DCR_BWC(j->bwc) | DCR_SINC | DCR_SSIZE(sz) | DCR_DINC | DCR_DSIZE(sz) | DCR_START;
}

/* the transfer that ended: its status, the job's next piece or the next job */
static void dmac_done(void)
{
    uint8_t st = DSR_DMA(DMAC_CH);
    DSR_DMA(DMAC_CH) = DSR_DONE;
    if (st & (DSR_BES | DSR_BED))
        dmac_err++;
    if (q[q_r & (DMAC_Q - 1)].n == 0) {
        t_done = q[q_r & (DMAC_Q - 1)].ticket;
        q_r++;
    }
    running = 0;
    if (q_r != q_w)
        dmac_kick();
}

__attribute__((interrupt_handler)) void dma_copy_isr(void)
{
    dmac_done();
}

void dma_copy_init(void)
{
    volatile uint32_t *vbr = (volatile uint32_t *)KERNEL_BASE;
    if (dmac_on)
        return;
    DCR_DMA(DMAC_CH) = 0;
    DSR_DMA(DMAC_CH) = DSR_DONE;
    q_r = q_w = t_issued = t_done = 0;
    vbr[24 + DMAC_IPL] = (uint32_t)dma_copy_isr;
    ICR(6 + DMAC_CH) = ICR_AVEC | ICR_IL(DMAC_IPL) | ICR_IP(0);
    IMR &= ~IMR_DMA(DMAC_CH);
    dmac_on = 1;
}

uint32_t dma_copy_ex(void *dst, const void *src, uint32_t n, int mode)
{
    uint32_t d = (uint32_t)dst, s = (uint32_t)src, sr, t;
    if (!n)
        return 0;
    if (mode == DMA_CPU || !dmac_on || ((d | s | n) & 3) || !dma_reach(d, n) || !dma_reach(s, n) || q_w - q_r >= DMAC_Q) {
        memcpy(dst, src, n);
        dma_copy_cpu++;
        return 0;
    }
    sr = irq_disable();
    t = ++t_issued;
    if (!t)
        t = t_issued = 1;                           /* 0 is "done by the CPU" */
    q[q_w & (DMAC_Q - 1)] = (struct dmac_job){ d, s, n, t, mode == DMA_FAST ? 0u : 1u };
    q_w++;
    if (!running)
        dmac_kick();
    irq_restore(sr);
    dma_copy_jobs++;
    return t;
}

uint32_t dma_copy(void *dst, const void *src, uint32_t n)
{
    return dma_copy_ex(dst, src, n, DMA_SHARE);
}

int dma_copy_done(uint32_t t)
{
    return t == 0 || (int32_t)(t_done - t) >= 0;
}

int dma_copy_wait(uint32_t t)
{
    uint32_t t0 = uptime_ms(), sr, k;
    while (!dma_copy_done(t)) {
        for (k = 0; k < 64; k++)                    /* between looks, nothing on the bus: the DMA has it (chip: */
            __asm volatile ("nop");                 /* a wait that polled the SDRAM made 102 KB take 5.4 ms, not ~3) */
        __asm volatile ("move.w %%sr,%0" : "=d"(sr));
        if (((sr >> 8) & 7) >= DMAC_IPL) {          /* the interrupt is masked here: its work by hand */
            sr = irq_disable();
            if (running && (DSR_DMA(DMAC_CH) & DSR_DONE))
                dmac_done();
            irq_restore(sr);
        }
        if (uptime_ms() - t0 > 100) {
            dmac_err++;
            return -1;
        }
    }
    return 0;
}

int dma_copy_sync(void *dst, const void *src, uint32_t n)
{
    return dma_copy_wait(dma_copy(dst, src, n));
}

uint32_t dma_copy_errors(void)
{
    return dmac_err;
}
