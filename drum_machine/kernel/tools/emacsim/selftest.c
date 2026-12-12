/* emac_sim.c checked against what the chip does: dsplib's EMAC loops
 * (fltemac_cf.S, bit for bit equal to their C models on the unit: the
 * boot log's "fltemac ... ok L0 S0 M0"), rewritten by emacify.py, must
 * equal fltemac.c under the model too; plus the probe 0.5 x 0.5 = 0x20000000.
 * ./selftest.sh */
#include <stdint.h>
#include "fltemac.h"
void bench_puts(const char *s);
void bench_putu(uint32_t v);
extern uint32_t emac_sim_unsupported;
int main(void)
{
    uint32_t p = flt_emac_probe(), l = flt_ladder_check(flt_ladder_emac, 4000), m = flt_mix_check(flt_mix_emac, 4000),
             s = flt_svf_check(flt_svf_emac, 4000);
    bench_puts("probe "); bench_putu(p); bench_puts(p == 0x20000000u ? " ok" : " WRONG");
    bench_puts("\nladder "); bench_putu(l); bench_puts(" mix "); bench_putu(m); bench_puts(" svf "); bench_putu(s);
    bench_puts(" (fails of 4000)\nunsupported "); bench_putu(emac_sim_unsupported); bench_puts("\n");
    return p != 0x20000000u || l || m || s || emac_sim_unsupported;
}
