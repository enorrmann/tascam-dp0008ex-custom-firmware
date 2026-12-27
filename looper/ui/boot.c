/* SPDX-License-Identifier: MIT
 * LOOPER: the engine's DMA windows (kernel prefetch.h: DMA3 brings the next span into SRAM1 while this one is mixed) and
 * a CHECK=1 build's tests at start: the kernel's EMAC loops against their C models, the DMA's copy, and the engine with
 * and without it: the same words.  A mismatch stops the app (kernel.h BOOTCHECK: no fallback). */
#include <string.h>
#include "kernel.h"
#include "lp.h"
#include "mixspan.h"
#include "cfint.h"
#include "prefetch.h"
#include "app.h"

#ifdef DM_BOOTCHECK
/* six loops of different lengths (resident), levels moving, 400 blocks: the output's hash */
static uint32_t bench(uint32_t *us)
{
    static int32_t lr[2 * LP_BLK], send[2 * LP_BLK];
    static uint32_t w[LP_BLK];
    uint32_t h = 2166136261u, i, k, t0;
    for (i = 0; i < 6; i++) {
        lp_ply_t *p = lp_t[i].p;           /* (half of them at the bar's tempo, half at another) */
        p->len = p->bar = i & 1 ? 20011u + 977u * i : lp_e.bar_fr;
        p->bars = 1;
        p->nblk = (p->len + LP_BFR - 1u) >> LP_BSH;
        p->res = 1;
        for (k = 0; k < p->nblk; k++) p->map[k] = (uint8_t)(10u * i + k);
        p->ri = p->bar / lp_e.bar_fr;
        p->rf = cf_udiv64(p->bar % lp_e.bar_fr, 0, lp_e.bar_fr, 0) + (i & 1);
        lp_t[i].st = LP_LOOP;
        memset(lp_t[i].cur, 0, sizeof lp_t[i].cur);
        lp_gains((int)i, 90 + 5 * (int)i, 20 * (int)i, i & 1 ? 100 : 0);
    }
    lp_tempo(2000, 4);                    /* (52920 frames: seven blocks) */
    lp_cmd(OP_PLAY, 0);
    *us = 0;
    for (k = 0; k < 400; k++) {
        if (k == 200) for (i = 0; i < 6; i++) lp_gains((int)i, 30 + 15 * (int)i, 120 - 20 * (int)i, i & 1 ? 0 : 80);
        t0 = cpu_us();
        lp_post(lr, w, LP_BLK, lp_render(lr, send, LP_BLK));
        *us += cpu_us() - t0;
        for (i = 0; i < LP_BLK; i++) h = (h ^ w[i]) * 16777619u;
        for (i = 0; i < 2 * LP_BLK; i++) h = (h ^ (uint32_t)send[i]) * 16777619u;
    }
    lp_cmd(OP_STOP, 0);
    lp_render(lr, send, LP_BLK);
    for (i = 0; i < 6; i++) lp_t[i].st = LP_EMPTY, lp_t[i].p->len = lp_t[i].p->nblk = 0;
    return h;
}
void boot_check(void)
{
    uint32_t i, a, b, ua, ub;
    int16_t *m = lp_e.mem;
    mixspan_select();                     /* the kernel's voice loops, this engine's two among them */
    for (i = 0; i < 60u * LP_BFR * 2u; i++) m[i] = (int16_t)(i * 2654435761u >> 16);
    BOOTCHECK("prefetch copy", pf_check_copy(m));
    lp_prefetch(0, 0, 0, 0, 0);
    a = bench(&ua);
    lp_prefetch(pf_start, pf_wait, pf_buf[0], pf_buf[1], PF_CAP);
    b = bench(&ub);
    klog("looper: 400 blocks, 6 loops: no dma %uus, dma %uus", (unsigned)ua, (unsigned)ub);
    BOOTCHECK("looper dma output", a != b);
}
#endif

void boot_prefetch(void) { lp_prefetch(pf_start, pf_wait, pf_buf[0], pf_buf[1], PF_CAP); }
