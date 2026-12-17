/* an xhost engine (eng/xhost.c: ACID, ACID2 ...): render cost per 64-frame block of the DP-008EX's
 * 44.1 kHz (the engine's 32 kHz inside), its sequencer playing pattern <preset>.
 * ./run.sh <engine> <ignored> <blocks> [pattern]: the engine without its own <engine>_bench.c;
 * -DXENG=xeng_<engine> (run.sh). Prints the output's hash. */
#include <stdint.h>
#include "xeng.h"
extern const struct xeng XENG;
void bench_puts(const char *s);
void bench_putu(uint32_t v);
int bench_atoi(const char *s);
void __attribute__((noinline)) bench_mark(void) { __asm__ volatile("" ::: "memory"); }
static int32_t lr[2 * 64], snd[2 * 64];
static int find(const char *name)                     /* a value by its row's name, -1: none */
{
    int p, i;
    for (p = 0; p < XENG.npages; p++)
        for (i = 0; XENG.pages[p].items && i < XENG.pages[p].n; i++) {
            const char *a = XENG.pages[p].items[i].name, *b = name;
            while (*a && *a == *b) a++, b++;
            if (!*a && !*b) return XENG.pages[p].items[i].idx;
        }
    return -1;
}
int main(int argc, char **argv)
{
    int blocks = bench_atoi(argv[2]), pat = argc > 3 ? bench_atoi(argv[3]) : 0, i, v;
    uint32_t h = 0, k;
    XENG.init(44100);
    if ((v = find("pattern")) >= 0) XENG.vals[v] = (int16_t)pat;
    XENG.apply();
    if ((v = find("play")) >= 0) XENG.vals[v] = 1;
    XENG.apply();
    for (i = 0; i < 100; i++) XENG.render(lr, snd, 64);   /* into the bar */
    bench_mark();
    for (i = 0; i < blocks; i++) {
        XENG.render(lr, snd, 64);
#ifdef EMAC_CHECK
        for (k = 0; k < 128; k++) h = (h ^ (uint32_t)lr[k]) * 16777619u, h ^= h >> 15;
#endif
    }
    bench_mark();
    bench_puts("out "); bench_putu(h); bench_puts("\n");
    (void)k;
    return 0;
}
