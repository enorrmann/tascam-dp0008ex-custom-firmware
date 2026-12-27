/* PADLOOP: the voices' prefetch on the unit is the kernel's (prefetch.h, k2.1; the drum machine's: OPTIMIZATIONS.md
 * 3b, 6c): DMA3 copies the frames the next voice will read into SRAM1 while the CPU mixes the voice before it.  Always
 * on.  A CHECK=1 build tests it at start (a copy, then the same voices with and without it: the output must be the
 * same); the times go to the kernel log.  A DMA error or a copy that never ends stops the app (no fallback). */
#include <string.h>
#include "kernel.h"
#include "mempool.h"
#include "pl.h"
#include "prefetch.h"
#include "app.h"

#ifdef DM_BOOTCHECK
static uint32_t fnv(const int32_t *p, uint32_t n, uint32_t h)
{
    while (n--) h = (h ^ (uint32_t)*p++) * 16777619u;
    return h;
}

/* 8 voices (mono, stereo, pitched up and down, one reversed) for 300 blocks: us, the output's hash */
static uint32_t bench(uint32_t *hash)
{
    static int32_t lr[2 * PL_BLK], send[2 * PL_BLK];
    uint32_t t0, t = 0, h = 2166136261u, i;
    pl_ctl()->max_voices = 16;
    pl_ctl()->shed = 0;
    for (i = 0; i < 8; i++) pl_pad_on((int)i, 100, 0);
    for (i = 0; i < 300; i++) {
        t0 = cpu_us();
        pl_render(lr, send, PL_BLK);
        t += cpu_us() - t0;
        h = fnv(lr, 2 * PL_BLK, h);
    }
    for (i = 0; i < 8; i++) pl_pad_stop((int)i);
    for (i = 0; i < 64; i++) pl_render(lr, send, PL_BLK);
    *hash = h;
    return t;
}

static void prefetch_check(void)
{
    static pl_smp_t fake[2];
    int16_t *src;
    uint32_t i, t_off, t_on, h_off, h_on;
    src = (int16_t *)pool_alloc(65536u * 2u * 2u + 64u);
    BOOTCHECK("prefetch memory", !src);
    for (i = 0; i < 65536u * 2u; i++) src[i] = (int16_t)(i * 2654435761u >> 16);
    BOOTCHECK("prefetch copy", pf_check_copy(src));   /* 1: the kernel's copy test, an odd 2-byte start */
    for (i = 0; i < 2; i++) {             /* 2: the engine with and without it, samples in SDRAM */
        memset(&fake[i], 0, sizeof fake[i]);
        fake[i].pcm = src;
        fake[i].stereo = (uint8_t)(i == 0);
        fake[i].frames = i ? 131072u - PL_PADF : 65536u - PL_PADF;
        fake[i].users = 1;
    }
    for (i = 0; i < 8; i++) {
        pl_pad_t *p = pl_pad((int)i);
        p->smp = 0;
        p->start = 0;
        p->end = fake[i & 1u].frames;
        p->lpt = 0;
        p->pitch = (int8_t)((int)(i * 3u) - 9);
        p->rev = (uint8_t)(i == 5);
        p->smp = &fake[i & 1u];
    }
    pl_pad_changed();
    pl_prefetch(0, 0, 0, 0, 0);
    t_off = bench(&h_off);
    pl_prefetch(pf_start, pf_wait, pf_buf[0], pf_buf[1], PF_CAP);
    t_on = bench(&h_on);
    klog("prefetch: off %uus on %uus", (unsigned)t_off, (unsigned)t_on);
    BOOTCHECK("prefetch output", h_on != h_off);
    for (i = 0; i < 8; i++) pl_pad((int)i)->smp = 0;
    pool_free(src);
    pl_init();                            /* (the engine as it was: no pad, no voice) */
}
#endif

void prefetch_init(void)
{
#ifdef DM_BOOTCHECK
    prefetch_check();
#endif
    pl_prefetch(pf_start, pf_wait, pf_buf[0], pf_buf[1], PF_CAP);
}
