/*
 * The samplers' inner voice loop on the device (dsplib/mixspan.h; k2.1: in the kernel, the drum machine's and
 * PADLOOP's): the EMAC loops, with no choice. They give the C reference's words on this chip (checked in every test
 * build since 1.33: always 0 failures; OPTIMIZATIONS.md §2c).  qemu cannot check EMAC; the MULS.L loops are checked
 * there (drum_machine/host/test_mixspan.c).  A CHECK=1 (or TEST=1) build checks the EMAC loops again at boot: a
 * mismatch stops the app (kernel.h BOOTCHECK).
 */
#include "kernel.h"
#include "mixspan.h"

mix_span_fn mix_span_mono SRAM_DATA = mix_span_mono_emac;
mix_span_fn mix_span_stereo SRAM_DATA = mix_span_stereo_emac;
mix_span_fn mix_span_mono_u SRAM_DATA = mix_span_mono_u_emac;
mix_span_fn mix_span_stereo_u SRAM_DATA = mix_span_stereo_u_emac;

void mixspan_select(void)
{
    BOOTCHECK("mixspan emac", mixspan_check(mix_span_mono_emac, mix_span_stereo_emac, 2000));
    BOOTCHECK("mixspan 1:1 emac", mixspan_check_unity(mix_span_mono_u_emac, mix_span_stereo_u_emac, 2000));
}
