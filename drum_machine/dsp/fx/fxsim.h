/* SPDX-License-Identifier: MIT
 * fxsim.h: the DSP effects runtime's host (rt.c) on the PC, the one every host test of a module uses: the same
 * struct fx_host (fxapi.h) filled as rt.c fills it, so a field the runtime gains is given here once, not in each test.
 *   pools     rt_alloc: B (FX_SIM_POOL_B) first if it fits, else A (FX_SIM_POOL_A), else 0; zeroed (calloc: ASan
 *             sees the ends of each block); avail() = the larger room left
 *   io        counted (io_calls); the test may hook it (on_io)
 *   aux/work  the runtime's buffers (FX_BLOCK values, FX_WORK words)
 * Several hosts at once (a module and its model): fx_sim_use() names the one the next calls into a module see.
 *   struct fx_sim s;  fx_sim_init(&s, div);  fx_sim_use(&s);  fx_module.init(&s.h);
 * PC builds only. */
#ifndef FXSIM_H
#define FXSIM_H
#include <stdlib.h>
#include <string.h>
#include "fxapi.h"

#define FX_SIM_POOL_A 0x12000u              /* rt.c: 0x70E000..0x720000 */
#define FX_SIM_POOL_B 0x4400u               /* rt.c: FX_SLOT_END..0x708000 */

struct fx_sim {
    struct fx_host h;
    uint32_t ua, ub, used;                  /* bytes given: from A, from B, in all */
    uint32_t io_calls;
    void (*on_io)(void);                    /* the test's look at the link, 0 = none */
    int32_t aux[FX_BLOCK], work[FX_WORK];
};
static struct fx_sim *fx_sim_cur;

static void *fx_sim_alloc(uint32_t n)
{
    struct fx_sim *s = fx_sim_cur;
    n = (n + 3) & ~3u;
    if (s->ub + n <= FX_SIM_POOL_B) s->ub += n;
    else if (s->ua + n <= FX_SIM_POOL_A) s->ua += n;
    else return 0;
    s->used += n;
    return calloc(1, n);
}
static uint32_t fx_sim_avail(void)
{
    struct fx_sim *s = fx_sim_cur;
    uint32_t a = FX_SIM_POOL_A - s->ua, b = FX_SIM_POOL_B - s->ub;
    return a > b ? a : b;
}
static void fx_sim_io(void)
{
    fx_sim_cur->io_calls++;
    if (fx_sim_cur->on_io) fx_sim_cur->on_io();
}
static inline void fx_sim_use(struct fx_sim *s) { fx_sim_cur = s; }
/* a fresh host at 44100 / div (the test may set h.fs after, for a module run at another rate) */
static void fx_sim_init(struct fx_sim *s, uint32_t div)
{
    memset(s, 0, sizeof *s);
    s->h.fs = 44100u / div;
    s->h.div = div;
    s->h.alloc = fx_sim_alloc;
    s->h.avail = fx_sim_avail;
    s->h.pool_a = FX_SIM_POOL_A;
    s->h.pool_b = FX_SIM_POOL_B;
    s->h.io = fx_sim_io;
    s->h.aux = s->aux;
    s->h.work = s->work;
    fx_sim_cur = s;
}
#endif
