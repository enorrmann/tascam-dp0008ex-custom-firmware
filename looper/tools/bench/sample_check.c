/* SPDX-License-Identifier: MIT
 * LOOPER: the samples' way to a loop (core/sample.c) as numbers: a hash of what sm_render / sm_convert make of the same
 * noise at many rates and lengths, on the emulated chip (EMAC) and on the PC (the C models).  sample_check.sh. */
#include <stdint.h>
#include "sample.h"
#include "rsdot.h"
void bench_puts(const char *s);
void bench_putu(uint32_t v);
void bench_exit(int c);

#define N 9000u
static uint32_t x[N], h, got, sd = 0x1234567u;
static uint8_t work[SM_WORK] __attribute__((aligned(16)));
static uint32_t rnd(void) { sd ^= sd << 13, sd ^= sd >> 17, sd ^= sd << 5; return sd; }
static int get(void *c, uint32_t p, uint32_t n, uint32_t *d) { (void)c; while (n--) *d++ = x[p++]; return 0; }
static int put(void *c, const uint32_t *y, uint32_t n) { (void)c; got += n; while (n--) h = (h ^ *y++) * 16777619u; return 0; }
static void say(const char *w, uint32_t a, uint32_t b, int e)
{
    bench_puts(w), bench_putu(a), bench_puts(" -> "), bench_putu(b), bench_puts(": "), bench_putu((uint32_t)e), bench_puts(" ");
    bench_putu(got), bench_puts(" frames, "), bench_putu(h), bench_puts("\n");
}
int main(void)
{
    static const uint32_t F[] = { 48000, 32000, 96000, 22050, 47999, 176400, 192000, 8000 };
    static const uint32_t M[] = { 6487, 9000, 12000, 3245, 6500, 2251, 30001 };       /* (6487: the unit's 244718 -> 176400) */
    sm_src_t s = { get, 0, N };
    sm_dst_t d = { put, 0, 0 };
    uint32_t i, k;
    for (i = 0; i < N; i++) x[i] = i % 700u < 40u ? (i & 16u ? 0x7fff8000u : 0x80007fffu) : rnd();       /* (full scale too: it saturates) */
    for (i = 0; i < sizeof F / sizeof F[0]; i++) {
        uint32_t n = N * 441u / (F[i] / 100u);
        h = 2166136261u, got = 0;
        k = (uint32_t)sm_convert(&s, F[i], 44100, n, &d, work);
        say("rate ", F[i], 44100, (int)k);
    }
    for (i = 0; i < 2u * sizeof M / sizeof M[0]; i++) {
        sm_par_t p = { i & 1u ? SM_STRETCH : SM_REPITCH, 0, 0, 0, 0, N, M[i / 2u] };
        p.pitch = i & 1u ? 3 : 0;
        h = 2166136261u, got = 0;
        k = (uint32_t)sm_render(&s, &p, &d, work);
        say(i & 1u ? "stretch " : "tape ", N, M[i / 2u], (int)k);
    }
    bench_exit(0);
    return 0;
}
