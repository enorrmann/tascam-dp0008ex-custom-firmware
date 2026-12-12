/*
 * Kernel DSP library service (kernel/dsplib): at boot, before the app
 * starts, the EMAC filter loops are checked against the C model on this
 * chip (qemu's EMAC model differs from the CFPRM, so only the unit can
 * check them).  A loop that does not match is not used: flt_ladder /
 * flt_svf / flt_mix stay 0 and the callers use their fallback (the C
 * model, or their own integer loops).
 */
#include "kernel.h"
#include "dsplib.h"

static uint32_t probe, fail_l = ~0u, fail_m = ~0u, fail_s = ~0u;

void dsplib_init(void)
{
    probe = flt_emac_probe();
    if (probe == 0x20000000) {
        fail_l = flt_ladder_check(flt_ladder_emac, 300);
        fail_m = flt_mix_check(flt_mix_emac, 300);
        fail_s = flt_svf_check(flt_svf_emac, 500);
    }
    klog("fltemac probe %08x fallas ladder %u svf %u mix %u", (unsigned)probe, (unsigned)fail_l,
         (unsigned)fail_s, (unsigned)fail_m);
    flt_ladder = fail_l ? 0 : flt_ladder_emac;
    flt_mix = fail_m ? 0 : flt_mix_emac;
    flt_svf = fail_s ? 0 : flt_svf_emac;
}

int dsplib_emac_ok(void)
{
    return flt_ladder != 0;
}
