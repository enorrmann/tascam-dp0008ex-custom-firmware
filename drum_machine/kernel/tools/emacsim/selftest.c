/* emac_sim.c checked against what the chip does: dsplib's EMAC loops
 * (fltemac_cf.S, bit for bit equal to their C models on the unit: the
 * boot log's "fltemac ... ok L0 S0 M0"), rewritten by emacify.py, must
 * equal fltemac.c under the model too; plus the probe 0.5 x 0.5 = 0x20000000.
 * And the boot checks catch a wrong loop: the C models with one word changed must fail.
 * ./selftest.sh */
#include <stdint.h>
#include "fltemac.h"
void bench_puts(const char *s);
void bench_putu(uint32_t v);
extern uint32_t emac_sim_unsupported;
/* the C models, one output word off by one LSB: each case the check runs must fail */
static void bad_ladder(int32_t *t, uint32_t m, int32_t *st, const struct flt_lad *k, uint32_t *nz, int acid)
{ flt_ladder_c(t, m, st, k, nz, acid); t[2 * m - 1] ^= 1; }
static void bad_mix(const int32_t *t, int32_t *mix, uint32_t m, int stereo, int32_t gl, int32_t dgl, int32_t gr, int32_t dgr)
{ flt_mix_c(t, mix, m, stereo, gl, dgl, gr, dgr); mix[m - 1] ^= 1; }
static void bad_svf(int32_t *t, uint32_t m, int32_t *st, const struct flt_svf *k, int type)
{ flt_svf_c(t, m, st, k, type); st[1] ^= 1; }
int main(void)
{
    uint32_t bl = flt_ladder_check(bad_ladder, 300), bm = flt_mix_check(bad_mix, 300), bs = flt_svf_check(bad_svf, 500);
    bench_puts("wrong loops caught: ladder "); bench_putu(bl); bench_puts("/300 mix "); bench_putu(bm);
    bench_puts("/300 svf "); bench_putu(bs); bench_puts(bl == 300 && bm == 300 && bs == 500 ? "/500 ok\n" : "/500 MISSED\n");
    if (bl != 300 || bm != 300 || bs != 500) return 1;
    {
    uint32_t p = flt_emac_probe(), l = flt_ladder_check(flt_ladder_emac, 4000), m = flt_mix_check(flt_mix_emac, 4000),
             s = flt_svf_check(flt_svf_emac, 4000);
    bench_puts("probe "); bench_putu(p); bench_puts(p == 0x20000000u ? " ok" : " WRONG");
    bench_puts("\nladder "); bench_putu(l); bench_puts(" mix "); bench_putu(m); bench_puts(" svf "); bench_putu(s);
    bench_puts(" (fails of 4000)\nunsupported "); bench_putu(emac_sim_unsupported); bench_puts("\n");
    return p != 0x20000000u || l || m || s || emac_sim_unsupported;
    }
}
