/* blktest.c: the DSP module by blocks (dspfx/echofx.c) against its frame by frame model (echofx_ref.c): the same
 * input, the same parameters at the same frames, the same words out.  Every block size 1..24, the rates the
 * module takes (div 2..4), settings that cut the block (an echo of a few ms), jump the time, stop and start the shimmer.
 *   blktest [seeds]      exit 1 and the first frame that differs */
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include "common.h"
#include "fxsim.h"
char _image_end[4], _bss_end[4];
extern const struct fx_module fx_module, fx_module_ref;
static struct fx_sim sm, sr;               /* the DSP runtime's host (fxsim.h): the module's, the model's */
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
    int seeds = argc > 1 ? atoi(argv[1]) : 24, s, d;
    /* a case a process: the runtime clears a module's variables before init() */
    struct { uint64_t frames; int peak, clipped; uint32_t used[2]; } *t = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    for (s = 0; s < seeds; s++)
        for (d = (int)fx_module.min_div; d <= FX_DIV_MAX; d++) {
            uint32_t i = 0, N = 44100u * 3 / (uint32_t)d, fix = (uint32_t)s < 24 ? (uint32_t)s + 1 : 0;
            int amp = s % 3 == 0 ? 32767 : s % 3 == 1 ? 8000 : 200;
            fx_sim_init(&sm, (uint32_t)d); fx_sim_init(&sr, (uint32_t)d);
            int st;
            fflush(stdout);
            if (fork()) {
                wait(&st);
                if (st) return 1;
                continue;
            }
            rs = (uint32_t)(s * 16 + d);
            fx_sim_use(&sm);
            if (fx_module.init(&sm.h)) { printf("init\n"); fflush(stdout); _exit(1); }
            fx_sim_use(&sr);
            if (fx_module_ref.init(&sr.h)) { printf("ref init\n"); fflush(stdout); _exit(1); }
            for (int k = 0; k < (int)fx_module.nparams; k++) if (s) rnd_param();
            if (s % 4 == 3) both(0, 1 + (int)rnd(4));              /* the echo shorter than a block */
            while (i < N) {
                int32_t in[2 * FX_BLOCK], a[2 * FX_BLOCK], b[2 * FX_BLOCK];
                uint32_t n = fix ? fix : 1 + rnd(FX_BLOCK / fx_module.min_div), k;
                for (k = 0; k < 2 * n; k++) in[k] = ((i + k / 2) / 4000) & 1 ? 0 : (int)rnd(2u * (uint32_t)amp + 1) - amp;
                memcpy(a, in, sizeof a);
                fx_sim_use(&sm);
                fx_module.process(a, a, n);                        /* in place, as the runtime */
                fx_sim_use(&sr);
                for (k = 0; k < n; k++) fx_module_ref.process(in + 2 * k, b + 2 * k, 1);
                for (k = 0; k < 2 * n; k++) {
                    if (a[k] != b[k]) {
                        printf("seed %d div %d block %u: frame %u %c: %d, the model %d\n", s, d, (unsigned)n, (unsigned)(i + k / 2), "LR"[k & 1], (int)a[k], (int)b[k]);
                        fflush(stdout);
                        _exit(1);
                    }
                    if (abs(a[k]) > t->peak) t->peak = abs(a[k]);
                    t->clipped += a[k] == 32767 || a[k] == -32768;
                }
                i += n;
                if (rnd(40) == 0) rnd_param();
            }
            t->frames += i;
            t->used[0] = sm.used, t->used[1] = sr.used;
            fflush(stdout);
            _exit(0);
        }
    printf("the module = the model: %llu frames, %d seeds, div %u..%d; peak %d, %d samples at full scale; memory %u B (the model %u)\n",
           (unsigned long long)t->frames, seeds, (unsigned)fx_module.min_div, FX_DIV_MAX, t->peak, t->clipped, (unsigned)t->used[0], (unsigned)t->used[1]);
    return 0;
}
