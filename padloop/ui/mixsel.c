/* PADLOOP: the voice loops on the device are the kernel's (dsplib/mixspan.h, src/mixspan_sel.c: the EMAC loops, no
 * choice; they give the C model's words on this chip: OPTIMIZATIONS.md 2c).  A CHECK=1 build checks them again at
 * boot, reverse (negative steps) included, and the kernel's dsplib its own (cfint, flt_svf, the half-band): a mismatch
 * stops the app (kernel.h BOOTCHECK). */
#include "kernel.h"
#include "mixspan.h"
#include "plcheck.h"
#include "pl.h"

void pl_emac_check(void)
{
    mixspan_select();                     /* the kernel's: the drum machine's checks */
    BOOTCHECK("padloop span fwd+rev emac", pl_span_check(mix_span_mono_emac, mix_span_stereo_emac, 4000, 0x5eed));
    BOOTCHECK("padloop import sinc rs_dot emac", pl_rsdot_check(4000, 0x51c));
}
