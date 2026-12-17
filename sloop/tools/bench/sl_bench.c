/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP's render in qemu (cfv4e): the core (port/sloop.c, as on the unit: -O2, the EMAC forms of port/slk.h and
 * cfint.h on the kernel's EMAC model, qemu's own is wrong) playing a scenario, the blocks between two bench_mark() calls counted per function by
 * count.py.  ./run.sh (README.md).  Instructions, not cycles: no SDRAM wait states (the CPU log on the unit has
 * those), but it shows which code runs and how often.
 *   sl_bench ENGINE PRESET VOICES DRUMS KIT WARM BLOCKS [RETRIG]
 *   ENGINE -1: no part plays; VOICES: notes held on part 1; DRUMS 1: kick / snare / hats on the drum track (KIT);
 *   RETRIG n > 1: the notes let go every n blocks and played again the next block (the note-on's blocks: count.py's
 *   worst block).  bench_mark() before each counted block and after the last: count.py gets each block apart */
#include "../../port/sloop.c"
#include "slk.h"
void bench_puts(const char *s);
int bench_atoi(const char *s);
uint32_t cpu_us(void) { return 0; }
uint16_t sl_pt(void) { return 0; }
void vTaskSuspendAll(void) {}
long xTaskResumeAll(void) { return 0; }
slk_fns_t slk;
void slk_select(void) { slk = slk_emac; }      /* (the EMAC on the kernel's model: run.sh) */
void slk_tables(const int16_t *a, const int16_t *b, const int8_t *c, const int16_t *d) { (void)a, (void)b, (void)c, (void)d; }
__attribute__((noinline)) void bench_mark(void) { __asm__ volatile(""); }

static void step(uint32_t f, int drums)
{
    int32_t lr[2 * CTL], send[2 * CTL], aux[CTL];
    uint32_t fp = f % (2u * FS);
    if (drums && fp % (FS / 4u) < CTL)
        drum_on(fp % (FS / 2u) < CTL ? 36u : (fp / (FS / 4u)) % 4u == 3u ? 38u : 42u, 100u);
    sl_render(lr, send, aux, CTL);              /* (aux: the chorus send, as the unit) */
    sl_post(lr, CTL);
}

int main(int argc, char **argv)
{
    int eng = argc > 1 ? bench_atoi(argv[1]) : -1, pre = argc > 2 ? bench_atoi(argv[2]) : 0;
    int nv = argc > 3 ? bench_atoi(argv[3]) : 0, drums = argc > 4 ? bench_atoi(argv[4]) : 0;
    int kit = argc > 5 ? bench_atoi(argv[5]) : 5, warm = argc > 6 ? bench_atoi(argv[6]) : 200;
    int blocks = argc > 7 ? bench_atoi(argv[7]) : 100, rt = argc > 8 ? bench_atoi(argv[8]) : 0;
    static const uint8_t K[8] = {7, 11, 14, 18, 9, 12, 16, 19};
    uint32_t i, f = 0, k2 = 0;
    track_t *t = &trk[0];
    sl_init();
    for (i = 0; i < G_COUNT; i++) song.g[i] = GP[i].def;
    for (i = 0; i < NTRK; i++) trk[i].p[P_MUTE] = (int16_t)(i != 0 && i != TRK_DRUM);
    TDRUM->p[P_E0] = (int16_t)kit;
    if (eng >= 0) {
        const preset_t *p;
        for (i = 0; i < P_E0; i++) t->p[i] = TP[i].def;
        t->eng_req = t->engine = (uint8_t)eng;
        p = &ENGINES[eng]->presets[(uint32_t)pre % ENGINES[eng]->npresets];
        for (i = 0; i < 8; i++) t->p[P_E0 + i] = p->e[i];
        t->p[P_ATK] = p->env[0], t->p[P_DEC] = p->env[1], t->p[P_SUS] = p->env[2], t->p[P_REL] = p->env[3];
        preset_extras(t->p, p);
        fm6_track_loaded(t);
        t->p[P_VOICE] = V_POLY;
        t->p[P_CHOR] = 24, t->p[P_DLY] = 28, t->p[P_REV] = 36;
        for (i = 0; i < (uint32_t)nv && i < 8u; i++) k2 |= 1u << K[i];
    }
    song.sel = 0;
    song.master_q12 = 4096;
    for (i = 0; i < (uint32_t)warm; i++, f += CTL) {
        fm1_in.notes = i > 2 ? k2 : 0;
        step(f, drums);
    }
    for (i = 0; i < (uint32_t)blocks; i++, f += CTL) {
        if (rt > 1)
            fm1_in.notes = i % (uint32_t)rt == 0 ? 0 : k2;
        bench_mark();
        step(f, drums);
    }
    bench_mark();
    bench_puts("done\n");
    return 0;
}
