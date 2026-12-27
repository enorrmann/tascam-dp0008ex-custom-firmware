/*
 * Voice prefetch on the unit (engine_set_prefetch): the kernel's (prefetch.h, k2.1): DMA3 copies the frames a voice
 * will read from SDRAM into SRAM1 while the CPU mixes the voice before it (the 5249 has no data cache; an SDRAM load
 * costs ~25 cycles, SRAM 1).  Here: the engine's hooks and its boot check.
 *
 * Always on (prefetch_select): on the unit the output is identical and the
 * render 6.2 % faster (OPTIMIZATIONS.md §3b).  A CHECK=1 build tests it at
 * start-up (a copy, then the same voices with and without it): a copy error or
 * a different output stops the app; the times go to the log.  A DMA error while
 * playing stops it too (engine.c: dm_fatal).
 */
#include <string.h>
#include "app.h"
#include "mcf5249.h"
#include "mempool.h"
#include "prefetch.h"

#ifdef DM_BOOTCHECK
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

static void prefetch_check(void)
{
    static struct sample fake[2];
    int16_t *src;
    uint32_t i, t_off, t_on, h_off, h_on, sdcr, dacr, dmr;
    /* SDRAM controller as the flash loader left it (UM ch. 7), for the record */
    sdcr = REG16(MBAR + 0x100);
    dacr = REG32(MBAR + 0x108);
    dmr = REG32(MBAR + 0x10c);
    klog("SDRAM DCR %04x DACR0 %08x", (unsigned)sdcr, (unsigned)dacr);
    klog("SDRAM DMR0 %08x CASL %u", (unsigned)dmr, (unsigned)((dacr >> 12) & 3));
    src = dm_alloc(65536 * 2 * 2);
    BOOTCHECK("prefetch memory", !src);
    for (i = 0; i < 65536 * 2; i++) src[i] = (int16_t)(i * 2654435761u >> 16);
    BOOTCHECK("prefetch copy", pf_check_copy(src));   /* 1: the kernel's copy test, an odd start */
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
    engine_prefetch_on(0);
    t_off = bench(&A.kit, &h_off);
    engine_prefetch_on(1);
    t_on = bench(&A.kit, &h_on);
    klog("prefetch: off %uus on %uus", (unsigned)t_off, (unsigned)t_on);
    klog("render: %u ns per voice-frame", (unsigned)(t_on * 10 / 1024));
    BOOTCHECK("prefetch output", h_on != h_off);
    for (i = 0; i < 8; i++) A.kit.s[i].smp = 0;
    dm_free(src);
}
#endif

void prefetch_select(void)
{
    engine_set_prefetch(pf_start, pf_poll, pf_buf[0], pf_buf[1], PF_CAP);
#ifdef DM_BOOTCHECK
    prefetch_check();
#endif
    engine_prefetch_on(1);
}
