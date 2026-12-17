/* SPDX-License-Identifier: MIT
 * blktest.c: a DSP effect module by blocks against its model, the module as it ran a frame a call before (ref/, the
 * same source as it was: built with fx_module renamed fx_module_ref).  The same input, the same parameters at the
 * same frames, the same words out: every block size 1..FX_BLOCK / div, every rate the module takes, random
 * parameters (list ends included) changed between blocks, a send of noise bursts, steady levels and silence, the R
 * channel also as a steady control word (the keyed modules), the third send (FXH_MUX) on host->aux.
 *   blk_MODULE [seeds]      exit 1 and the first frame that differs.  One case a process (fork): the runtime
 *                           clears a module's variables before init(), the ones of a case must not leak to the next */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include "fxsim.h"
char _image_end[4], _bss_end[4];
extern const struct fx_module fx_module, fx_module_ref;
static struct fx_sim sm, sr;                         /* the runtime's host (fxsim.h): the module's, the model's */
static uint32_t rs;
static uint32_t rnd(uint32_t n) { rs = rs * 1664525u + 1013904223u; return (rs >> 8) % n; }

static void both(int id, int v) { fx_module.set_param((uint32_t)id, v); fx_module_ref.set_param((uint32_t)id, v); }
static void rnd_param(void)
{
    int id = (int)rnd(fx_module.nparams), lo = fx_module.p[id].min, hi = fx_module.p[id].max;
    int v = rnd(4) ? lo + (int)rnd((uint32_t)(hi - lo + 1)) : rnd(2) ? lo : hi;
    both(id, v);
}

int main(int argc, char **argv)
{
    int seeds = argc > 1 ? atoi(argv[1]) : 16, s, d;
    struct { uint64_t frames; int peak; uint32_t used[2], io; } *t =
        mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (strcmp(fx_module.name, fx_module_ref.name) || fx_module.nparams != fx_module_ref.nparams) { puts("not the same module"); return 1; }
    for (s = 0; s < seeds; s++)
        for (d = (int)fx_module.min_div; d <= FX_DIV_MAX; d++) {
            uint32_t i = 0, N = 44100u * 4 / (uint32_t)d, bmax = FX_BLOCK / (uint32_t)d, fix = s % 4 == 1 ? bmax : 0;
            int st, amp = 0, ctl = 0, mode = 0;
            fflush(stdout);
            if (fork()) {
                wait(&st);
                if (st) return 1;
                continue;
            }
            fx_sim_init(&sm, (uint32_t)d);
            fx_sim_init(&sr, (uint32_t)d);
            rs = (uint32_t)(s * 16 + d) * 2654435761u;
            fx_sim_use(&sm);
            if (fx_module.init(&sm.h)) { printf("init\n"); fflush(stdout); _exit(1); }
            fx_sim_use(&sr);
            if (fx_module_ref.init(&sr.h)) { printf("model's init\n"); fflush(stdout); _exit(1); }
            if (s) for (int k = 0; k < 2 * (int)fx_module.nparams; k++) rnd_param();
            while (i < N) {
                int32_t in[2 * FX_BLOCK], a[2 * FX_BLOCK], b[2 * FX_BLOCK], ax[FX_BLOCK];
                uint32_t n = fix ? fix : 1 + rnd(bmax), k;
                if (i % 2000 < n || !i) {                      /* a new stretch of input */
                    static const int A[6] = { 32767, 20000, 8000, 1000, 100, 0 };
                    static const int C[6] = { 0, 100, 600, 3000, 8000, 30000 };
                    mode = (int)rnd(4); amp = A[rnd(6)]; ctl = C[rnd(6)] * (rnd(2) ? 1 : -1);
                }
                for (k = 0; k < n; k++) {
                    int32_t l = mode == 3 ? 0 : (int)rnd(2u * (uint32_t)amp + 1) - amp;
                    in[2 * k] = l;
                    in[2 * k + 1] = mode == 1 ? ctl : mode == 2 ? l : (int)rnd(2u * (uint32_t)amp + 1) - amp;
                    ax[k] = rnd(3) ? (int)rnd(2u * (uint32_t)amp + 1) - amp : 0;
                }
                memcpy(a, in, sizeof a);
                memcpy(sm.aux, ax, sizeof sm.aux);
                fx_sim_use(&sm);
                if (fx_module.hflags & FXH_BLOCK) fx_module.process(a, a, n);   /* in place, as the runtime */
                else for (k = 0; k < n; k++) fx_module.process(a + 2 * k, a + 2 * k, 1);
                fx_sim_use(&sr);                               /* the model: a frame a call, its aux in [0] */
                for (k = 0; k < n; k++) { sr.aux[0] = ax[k]; fx_module_ref.process(in + 2 * k, b + 2 * k, 1); }
                for (k = 0; k < 2 * n; k++) {
                    if (a[k] != b[k]) {
                        printf("%s seed %d div %d block %u: frame %u %c: %d, the model %d\n", fx_module.name, s, d,
                               (unsigned)n, (unsigned)(i + k / 2), "LR"[k & 1], (int)a[k], (int)b[k]);
                        fflush(stdout);
                        _exit(1);
                    }
                    if (abs(a[k]) > t->peak) t->peak = abs(a[k]);
                }
                i += n;
                if (rnd(30) == 0) rnd_param();
            }
            t->frames += i;
            t->used[0] = sm.used, t->used[1] = sr.used;
            t->io += sm.io_calls;
            fflush(stdout);
            _exit(0);
        }
    printf("%s = its model: %llu frames, %d seeds, div %u..%d; peak %d; memory %u B (the model %u)\n", fx_module.name,
           (unsigned long long)t->frames, seeds, (unsigned)fx_module.min_div, FX_DIV_MAX, t->peak, (unsigned)t->used[0],
           (unsigned)t->used[1]);
    return 0;
}
