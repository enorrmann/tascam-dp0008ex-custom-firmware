/* TRANCE: render cost per 64-frame block, N voices held (PLAY off).
 * ./run.sh trance <voices> <blocks> [preset [emac 1/0 [chords 1/0 [osc 0 super / 1 saw / 2 square]]]]:
 * (chords: the notes as tracker chords of 4, one paraphonic voice each) qemu counts the instructions
 * between the two markers (bench_mark). Prints lr[0] and the output's hash (EMACSIM / CF_NO_EMAC). */
#include <stdint.h>
#include "xeng.h"
#include "dsplib.h"
extern const struct xeng xeng_trance;
void trance_bench_emac(void);
void bench_puts(const char *s);
void bench_putu(uint32_t v);
int bench_atoi(const char *s);
void __attribute__((noinline)) bench_mark(void) { __asm__ volatile("" ::: "memory"); }
static int32_t lr[2 * 64], snd[2 * 64];
int main(int argc, char **argv)
{
    int voices = bench_atoi(argv[1]), blocks = bench_atoi(argv[2]), preset = argc > 3 ? bench_atoi(argv[3]) : 0, i;
    const struct xeng *e = &xeng_trance;
    uint32_t h = 0, k;
    flt_svf = flt_svf_emac;                          /* as on the unit (qemu's EMAC results differ: counts only) */
#ifdef EMAC_CHECK
    flt_svf = flt_svf_c;                             /* EMACSIM=1 / CF_NO_EMAC=1: the same filter, the outputs compared */
#endif
    e->init(44100);
    if (argc > 4 ? bench_atoi(argv[4]) : 1) trance_bench_emac();   /* 5th arg 0: the C models */
    e->preset(preset);
    e->vals[21] = 0;                                 /* PLAY off: keys play straight */
    if (argc > 6) e->vals[0] = (int16_t)bench_atoi(argv[6]);   /* 7th arg: osc (MODE) 0 super, 1 saw, 2 square */
    e->apply();
    e->post(XC_VOICES, 16, 0);
    if (argc > 5 && bench_atoi(argv[5])) {
        e->render(lr, snd, 64);
        for (i = 0; i < voices; i++) e->trk_note(48 + 7 * i, 100, i / 4, i % 4 > 0);
    } else
        for (i = 0; i < voices; i++) e->post(XC_KEY_ON, 48 + 7 * i, 100);
    for (i = 0; i < 40; i++) e->render(lr, snd, 64);  /* past the attack */
    bench_mark();
    for (i = 0; i < blocks; i++) {
        e->render(lr, snd, 64);
#ifdef EMAC_CHECK                                    /* (not in the counted runs) */
        for (k = 0; k < 128; k++) h = (h ^ (uint32_t)lr[k]) * 16777619u, h ^= h >> 15;   /* the output's hash */
#endif
    }
    bench_mark();
    bench_putu((uint32_t)lr[0]); bench_puts(" out "); bench_putu(h); bench_puts("\n");
    return 0;
}
