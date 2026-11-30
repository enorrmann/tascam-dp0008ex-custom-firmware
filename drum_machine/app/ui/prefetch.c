/*
 * Voice prefetch on the unit (engine_set_prefetch): DMA3 copies the frames
 * a voice will read from SDRAM into SRAM1 while the CPU mixes the voice
 * before it (the 5249 has no data cache; an SDRAM load costs ~25 cycles,
 * SRAM 1).  Memory-to-memory, started by software (DCR START, no request
 * line), long words, MCF5249 UM ch. 14.
 *
 * At start-up (prefetch_select): a copy test, then the same voices are
 * rendered with and without the prefetch; it stays on only if the output
 * is identical and the time is lower.  Everything goes to the log.
 */
#include <string.h>
#include "app.h"
#include "mcf5249.h"
#include "mempool.h"

#define PF_CH     3
#define PF_BYTES  5120
static int16_t pf_buf[2][PF_BYTES / 2] __attribute__((section(".sram1hi.bss"), aligned(16)));

/* both run while a copy may be under way: in SRAM, so no instruction fetch
 * waits for the SDRAM the DMA is using */
DM_FAST_CODE static const void *pf_start(void *dst, const void *src, uint32_t bytes)
{
    uint32_t s = (uint32_t)src, adj = s & 3;
    DCR_DMA(PF_CH) = 0;
    DSR_DMA(PF_CH) = DSR_DONE;                 /* clear status */
    SAR_DMA(PF_CH) = s - adj;
    DAR_DMA(PF_CH) = (uint32_t)dst;
    BCR_DMA(PF_CH) = (bytes + adj + 3) & ~3u;  /* BCR24BIT = 1 on this unit (MPARK 0x41) */
    DCR_DMA(PF_CH) = DCR_SINC | DCR_SSIZE(0) | DCR_DINC | DCR_DSIZE(0) | (1UL << 25) | DCR_START;
    return (const uint8_t *)dst + adj;
}

DM_FAST_CODE static int pf_wait(void)
{
    uint32_t spin = 0;
    uint8_t st;
    while (!((st = DSR_DMA(PF_CH)) & DSR_DONE))
        if (++spin > 200000) { DCR_DMA(PF_CH) = 0; return -1; }
    DSR_DMA(PF_CH) = DSR_DONE;
    return (st & (DSR_BES | DSR_BED)) ? -2 : 0;
}

static uint32_t fnv(const int32_t *p, uint32_t n)
{
    uint32_t h = 2166136261u;
    while (n--) h = (h ^ (uint32_t)*p++) * 16777619u;
    return h;
}

/* render 8 voices for 200 blocks of 64 frames; time in us, output hash */
static uint32_t bench(struct kit *k, uint32_t *hash)
{
    static int32_t out[2 * 64];
    uint32_t t0, t = 0, h = 2166136261u, i;
    engine_kill_all();
    for (i = 0; i < 8; i++) engine_trigger((int)i, 100, (int)(i * 3) - 9);
    (void)k;
    for (i = 0; i < 200; i++) {
        t0 = cpu_us();
        engine_render(out, 64);
        t += cpu_us() - t0;
        h = (h ^ fnv(out, 128)) * 16777619u;
    }
    engine_kill_all();
    *hash = h;
    return t;
}

void prefetch_select(void)
{
    static struct sample fake[2];
    int16_t *src;
    uint32_t i, t_off, t_on, h_off, h_on, t0, bad = 0, sdcr, dacr, dmr;
    int r;
    /* SDRAM controller as the flash loader left it (UM ch. 7), for the record */
    sdcr = REG16(MBAR + 0x100);
    dacr = REG32(MBAR + 0x108);
    dmr = REG32(MBAR + 0x10c);
    klog("SDRAM DCR %04x DACR0 %08x", (unsigned)sdcr, (unsigned)dacr);
    klog("SDRAM DMR0 %08x CASL %u", (unsigned)dmr, (unsigned)((dacr >> 12) & 3));
    src = dm_alloc(65536 * 2 * 2);
    if (!src) { klog("prefetch: no memory to test"); return; }
    for (i = 0; i < 65536 * 2; i++) src[i] = (int16_t)(i * 2654435761u >> 16);
    /* 1: copy test, odd start (2-byte aligned source) */
    t0 = cpu_us();
    pf_start(pf_buf[0], src + 1, PF_BYTES - 8);
    r = pf_wait();
    t0 = cpu_us() - t0;
    if (!r) for (i = 0; i < (PF_BYTES - 8) / 2; i++) if (((int16_t *)((uint8_t *)pf_buf[0] + 2))[i] != src[1 + i]) bad++;
    klog("prefetch DMA: r%d bad %u %uB %uus", r, (unsigned)bad, (unsigned)(PF_BYTES - 8), (unsigned)t0);
    if (r || bad) { dm_free(src); return; }
    /* 2: the engine with and without it: stereo + mono samples in SDRAM */
    for (i = 0; i < 2; i++) {
        memset(&fake[i], 0, sizeof fake[i]);
        fake[i].data = src;
        fake[i].channels = (uint8_t)(2 - i);
        fake[i].frames = fake[i].loaded = i ? 131072 : 65536;
        fake[i].rate = 44100;
        strcpy(fake[i].name, "bench");
    }
    for (i = 0; i < 8; i++) {
        A.kit.s[i].smp = &fake[i & 1];
        A.kit.s[i].stream = 0;
    }
    engine_set_prefetch(pf_start, pf_wait, pf_buf[0], pf_buf[1], PF_BYTES);
    engine_prefetch_on(0);
    t_off = bench(&A.kit, &h_off);
    engine_prefetch_on(1);
    t_on = bench(&A.kit, &h_on);
    {
        uint32_t pe, ph;
        int on = engine_prefetch_state(&pe, &ph);
        int use = on && !pe && h_on == h_off && t_on < t_off;
        klog("prefetch: off %uus on %uus", (unsigned)t_off, (unsigned)t_on);
        klog("render: %u ns per voice-frame", (unsigned)((use ? t_on : t_off) * 10 / 1024));
        klog("prefetch: same %d err %u -> %s", h_on == h_off, (unsigned)pe, use ? "ON" : "off");
        engine_prefetch_on(use);
    }
    for (i = 0; i < 8; i++) A.kit.s[i].smp = 0;
    dm_free(src);
}
