/* SPDX-License-Identifier: GPL-3.0-only
 * port/lib64.c's 64-bit helpers (renamed, see check.sh) against the PC's own 64-bit arithmetic: random and edge
 * operands, every path of __udivmoddi4 (32 / 32, 64 / 32 by divlu, 64 / 64) and the signed ones.  (__muldi3 is
 * left out: its union is big-endian, the unit's order, and the PC is little-endian.) */
#include <stdio.h>
#include <stdint.h>
uint64_t t_udivmoddi4(uint64_t n, uint64_t d, uint64_t *rem);
int64_t t_divdi3(int64_t n, int64_t d);
int64_t t_moddi3(int64_t n, int64_t d);

static uint64_t st = 88172645463325252ull;
static uint64_t rnd(void) { st ^= st << 13; st ^= st >> 7; st ^= st << 17; return st; }
static uint64_t shape(uint64_t x, unsigned k)      /* operands of every size */
{
    unsigned b = (unsigned)(rnd() % 65u);
    x = b == 64 ? x : x & ((1ull << b) - 1);
    if (k % 7u == 0) x |= 1ull << 63;
    return x;
}

int main(void)
{
    unsigned long n, bad = 0, runs = 5000000;
    for (n = 0; n < runs; n++) {
        uint64_t a = shape(rnd(), (unsigned)n), d = shape(rnd(), (unsigned)n + 3u), r, q;
        if (!d) d = 1;
        q = t_udivmoddi4(a, d, &r);
        bad += q != a / d || r != a % d;
        if ((int64_t)d != -1 || (int64_t)a != INT64_MIN) {
            bad += t_divdi3((int64_t)a, (int64_t)d) != (int64_t)a / (int64_t)d;
            bad += t_moddi3((int64_t)a, (int64_t)d) != (int64_t)a % (int64_t)d;
        }
    }
    printf("port/lib64.c = 64-bit C, %lu runs: differ %lu\n", runs, bad);
    return bad != 0;
}
