/* ECHOFIELD: render + post cost per 64-frame block in qemu (instructions,
 * per function; no SDRAM wait states: the grains' block copies cost more on
 * the unit, ~25 us each: their count is printed).  A block is the kernel's:
 * 64 output frames, the engine's 64 EF_SR / 44100 (32 at 22.05 kHz).
 * ./run.sh <grains cap> <blocks> [preset] [mode] */
#include <stdint.h>
#include "ef.h"
#include "params.h"
#include "dsplib.h"
void bench_puts(const char *s);
void bench_putu(uint32_t v);
int bench_atoi(const char *s);
void __attribute__((noinline)) bench_mark(void) { __asm__ volatile("" ::: "memory"); }
int snprintf(char *b, unsigned long n, const char *f, ...) { if (n) b[0] = 0; return 0; }
#define BN (64u * EF_SR / 44100u)
static int32_t lr[2 * 64], snd[2 * 64];
static int16_t pcm[88200] __attribute__((aligned(16)));   /* as the unit's pool: grain_load's cf_lines path */
int main(int argc, char **argv)
{
    int cap = bench_atoi(argv[1]), blocks = bench_atoi(argv[2]), preset = argc > 3 ? bench_atoi(argv[3]) : 0, i;
    ef_ctl_t *c = ef_ctl();
    int32_t v[P_COUNT];
    static ef_source_t s;
    uint32_t x = 1, k, h = 0;
    flt_svf = flt_svf_emac;
#ifdef EMAC_CHECK
    flt_svf = flt_svf_c;                     /* EMACSIM=1 / CF_NO_EMAC: the same filter in both, the outputs compared */
#endif
    for (k = 0; k < 88200; k++) {            /* a sound: a saw and some noise */
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        pcm[k] = (int16_t)((int32_t)((k * 220u * 65536u / 44100u) & 0xffff) - 32768 + (int32_t)(x >> 20) - 2048) / 2;
    }
    s.pcm = pcm; s.frames = 88200; s.rate = 44100;
    ef_init();
    pdefaults(v);
    if (preset >= 0) factory_values(preset, v, v);
    if (argc > 4) v[P_MODE] = bench_atoi(argv[4]) << 16;
    for (i = 0; i < P_COUNT; i++) c->p[i] = v[i];
    c->max_grains = (uint8_t)cap;
    c->play = 1;
    ef_set_source(&s);
    for (i = 0; i < 400; i++) { ef_render(lr, snd, BN); ef_post(lr, BN, 32768); }   /* the cloud builds up */
    k = ef_meter()->loads;
    bench_mark();
    for (i = 0; i < blocks; i++) {
        ef_render(lr, snd, BN); ef_post(lr, BN, 32768);
        for (k = 0; k < 2 * BN; k++) h = (h ^ (uint32_t)lr[k]) * 16777619u, h ^= h >> 15;   /* the output's hash */
    }
    bench_mark();
    bench_puts("grains "); bench_putu(ef_meter()->grains);
    bench_puts(" loads "); bench_putu(ef_meter()->loads - k); bench_puts(" in "); bench_putu((uint32_t)blocks); bench_puts(" blocks, out ");
    bench_putu(h); bench_puts("\n");
    return 0;
}
