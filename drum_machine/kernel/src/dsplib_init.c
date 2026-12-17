/*
 * Kernel DSP library service (kernel/dsplib): the EMAC filter loops are in use from the start (fltemac.c); they give
 * their C models' words on this chip (OPTIMIZATIONS.md §2c). A CHECK=1 build checks them again at boot: a mismatch
 * stops the app.  qemu's EMAC is not the chip's, so the PC checks run on the kernel's model (tools/emacsim).
 */
#include "kernel.h"
#include "dsplib.h"

void dsplib_init(void)
{
    BOOTCHECK("fltemac probe", flt_emac_probe() != 0x20000000u);
    BOOTCHECK("flt_ladder", flt_ladder_check(flt_ladder_emac, 300));
    BOOTCHECK("flt_mix", flt_mix_check(flt_mix_emac, 300));
    BOOTCHECK("flt_svf", flt_svf_check(flt_svf_emac, 500));
}
