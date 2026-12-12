/* SPDX-License-Identifier: GPL-3.0-only
 * port/slk.h's loops against their models (port/slk_c.c) in qemu (cfv4e): the integer forms, and the EMAC ones
 * (port/slk_emac.S) on drum_machine/kernel/tools/emacsim's model of the EMAC (qemu's own is wrong).  The same
 * random blocks as the boot check (port/slk_check.c), with SLOOP's own SINE table.  ./check.sh */
#include <stdint.h>
#include "slk.h"
#include "plat.h"
#undef SL_S0R
#define SL_S0R
#include "felucca_tables.h"
static const int16_t IMA_STEP[89] = {7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55,
    60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544,
    598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660,
    4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500,
    20350, 22385, 24623, 27086, 29794, 32767};
static const int8_t IMA_IDX[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
void bench_puts(const char *s);
void bench_putu(uint32_t v);
extern uint32_t emac_sim_unsupported;

static int report(const char *nm, const uint32_t bad[5], uint32_t runs)
{
    uint32_t n = bad[0] + bad[1] + bad[2] + bad[3] + bad[4];
    bench_puts(nm);
    if (!n) {
        bench_puts(" = model, ");
        bench_putu(runs);
        bench_puts(" runs (op, op0, fb, vout, smp)\n");
        return 0;
    }
    bench_puts(" DIFFERS: op ");
    bench_putu(bad[0]); bench_puts(" op0 "); bench_putu(bad[1]); bench_puts(" fb "); bench_putu(bad[2]);
    bench_puts(" vout "); bench_putu(bad[3]); bench_puts(" smp "); bench_putu(bad[4]); bench_puts("\n");
    return 1;
}

/* port/plat.h's 64-bit products from 16-bit pieces against the 64-bit casts they replace (lib64.c's __muldi3) */
static uint32_t ms = 777;
static uint32_t mr(void) { ms ^= ms << 13; ms ^= ms >> 17; ms ^= ms << 5; return ms; }
static int mul64_check(void)
{
    uint32_t t, bad = 0;
    for (t = 0; t < 200000; t++) {
        uint32_t a = mr(), b = mr(), s = mr() % 64u;
        if (t & 1) a >>= mr() % 32u;
        if (t & 2) b >>= mr() % 32u;
        if (sl_umulsh(a, b, s) != (uint32_t)(((uint64_t)a * b) >> s)) bad++;
        if (sl_smulsh((int32_t)a, (int32_t)b, s) != (int32_t)(((int64_t)(int32_t)a * (int32_t)b) >> s)) bad++;
        if (sl_usmulsh(a, (int32_t)b, s) != (int32_t)(((int64_t)(uint64_t)a * (int32_t)b) >> s)) bad++;
        {
            int32_t c = (int32_t)mr(), d = (int32_t)mr();
            if (t & 4) c = (int32_t)a, d = (int32_t)b + (int32_t)(mr() % 3u) - 1;   /* (equal products, near) */
            if (sl_sge((int32_t)a, (int32_t)b, c, d) != ((int64_t)(int32_t)a * (int32_t)b >= (int64_t)c * d)) bad++;
        }
    }
    bench_puts(bad ? "plat.h sl_*mulsh DIFFER\n" : "plat.h sl_umulsh / sl_smulsh / sl_usmulsh / sl_sge = 64-bit casts, 200000 runs\n");
    return bad != 0;
}

int main(void)
{
    uint32_t bad[5];
    int r = mul64_check();
    slk_tables(SINE, IMA_STEP, IMA_IDX, TANH_Q15);
    slk_check(&slk_ints, 5000, bad);
    r |= report("slk_c.c integer", bad, 5000);
    slk_check(&slk_emac, 2000, bad);
    bad[0] += emac_sim_unsupported;
    r |= report("slk_emac.S (EMAC model)", bad, 2000);
    return r;
}
