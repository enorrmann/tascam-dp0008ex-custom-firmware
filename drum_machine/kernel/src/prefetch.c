/* SPDX-License-Identifier: MIT
 * The samplers' voice prefetch by DMA3 (prefetch.h).  pf_start / pf_poll / pf_wait run while a copy may be under
 * way: in SRAM, so no instruction fetch waits for the SDRAM the DMA uses.  MCF5249 UM ch. 14. */
#include "kernel.h"
#include "mcf5249.h"
#include "prefetch.h"

#define PF_CH 3
int16_t pf_buf[2][PF_BYTES / 2] __attribute__((section(KSEC(".sram1m.bss")), aligned(16)));

SRAM_CODE const void *pf_start(void *dst, const void *src, uint32_t bytes)
{
    uint32_t s = (uint32_t)src, adj = s & 15u, n = (bytes + adj + 15u) & ~15u;
    DCR_DMA(PF_CH) = 0;
    DSR_DMA(PF_CH) = DSR_DONE;                 /* clear status */
    SAR_DMA(PF_CH) = s - adj;                  /* whole 16-byte lines: the SDRAM's burst (chip: 1 KB in 21 us, 45 by
                                                * longs; usbprobe dma_rd_*). Up to 30 bytes more than asked: PF_SLACK */
    DAR_DMA(PF_CH) = (uint32_t)dst;
    BCR_DMA(PF_CH) = (MPARK & MPARK_BCR24BIT) ? n : n << 16;
    DCR_DMA(PF_CH) = DCR_SINC | DCR_SSIZE(3) | DCR_DINC | DCR_DSIZE(3) | DCR_BWC(1) | DCR_START;   /* BWC 1: yields
                                                * to the core (MPARK park on core) */
    return (const uint8_t *)dst + adj;
}

/* pf_poll (the drum machine) and pf_wait (PADLOOP): each in its own section, the port's unused one dropped */
#define PF_OWN __attribute__((section(KSEC(".sram.text")), noinline))
PF_OWN int pf_poll(void)
{
    uint32_t spin = 0;
    uint8_t st;
    while (!((st = DSR_DMA(PF_CH)) & DSR_DONE))
        if (++spin > 200000u) { DCR_DMA(PF_CH) = 0; return -1; }
    DSR_DMA(PF_CH) = DSR_DONE;
    return (st & (DSR_BES | DSR_BED)) ? -2 : 0;
}

PF_OWN void pf_wait(void)
{
    int r = pf_poll();
    if (r) panic("prefetch DMA %d", r);       /* (the bus or the channel broke: no fallback) */
}

int pf_check_copy(const int16_t *src)
{
    uint32_t i, t0, bad = 0;
    const int16_t *v;
    int r;
    t0 = cpu_us();
    v = (const int16_t *)pf_start(pf_buf[0], src + 1, PF_CAP);
    r = pf_poll();
    t0 = cpu_us() - t0;
    klog("prefetch DMA: %uB %uus", (unsigned)PF_CAP, (unsigned)t0);
    if (r) return r;
    for (i = 0; i < PF_CAP / 2u; i++)
        if (v[i] != src[1 + i]) bad++;
    return (int)bad;
}
