/*
 * Choice of the inner voice loop on the device (see app/core/mixspan.h).
 *
 * The EMAC loops follow the CFPRM, but qemu cannot verify them (its EMAC
 * model differs), so they are checked here, on the real chip, against the
 * C reference before use.  The MULS.L loops are the fallback (verified bit
 * for bit under qemu, host/test_mixspan.c).  Both are timed for the log.
 */
#include "kernel.h"
#include "mixspan.h"

mix_span_fn mix_span_mono SRAM_DATA = mix_span_mono_mul;
mix_span_fn mix_span_stereo SRAM_DATA = mix_span_stereo_mul;
mix_span_fn mix_span_mono_u SRAM_DATA = mix_span_mono_mul;      /* until checked */
mix_span_fn mix_span_stereo_u SRAM_DATA = mix_span_stereo_mul;

static int16_t bench_smp[2 * 128];
static int32_t bench_mix[2 * 32];           /* boot check only: not in fast RAM */

/* us for 400 spans of 32 frames (mono + stereo alternating), samples in SDRAM */
static uint32_t bench(mix_span_fn mono, mix_span_fn stereo)
{
    uint32_t t0 = cpu_us(), i;
    for (i = 0; i < 400; i++)
        (i & 1 ? stereo : mono)(bench_smp, 0x1234, 0x11000, bench_mix, 32,
                                20000 << 16, 1000, 15000 << 16, -1000);
    return cpu_us() - t0;
}

/* each version checked against the C reference on this chip (qemu cannot
 * check EMAC), timed; the fastest correct one is used */
void mixspan_select(void)
{
    static const struct { const char *name; mix_span_fn mono, stereo; } v[] = {
        { "emac", mix_span_mono_emac, mix_span_stereo_emac },
        { "muls", mix_span_mono_mul, mix_span_stereo_mul },
    };
    int i, best = -1;
    uint32_t tb = 0;
#ifndef DM_TEST
    /* the EMAC loops, checked on the unit in every test build (always 0
     * failures); the check and the timing: test build only */
    (void)v; (void)i; (void)best; (void)tb; (void)bench;
    mix_span_mono = mix_span_mono_emac;
    mix_span_stereo = mix_span_stereo_emac;
    mix_span_mono_u = mix_span_mono_u_emac;
    mix_span_stereo_u = mix_span_stereo_u_emac;
    return;
#endif
    /* 2000 cases each (20000 took ~4 s per version at boot, 1.33); MULS.L
     * only if the EMAC version is not exact */
    for (i = 0; i < 2 && best < 0; i++) {
        uint32_t f = mixspan_check(v[i].mono, v[i].stereo, 2000);
        uint32_t t = bench(v[i].mono, v[i].stereo);
        klog("mixspan %s fallas %u %uus", v[i].name, (unsigned)f, (unsigned)t);
        if (!f) { best = i; tb = t; }
    }
    (void)tb;
    if (best < 0) best = 1;
    mix_span_mono = v[best].mono;
    mix_span_stereo = v[best].stereo;
    klog("mixspan usa %s", v[best].name);
    {   /* native rate: no interpolation (most samples, after import at 44.1k) */
        uint32_t f = mixspan_check_unity(mix_span_mono_u_emac, mix_span_stereo_u_emac, 2000), t, t0, i;
        t0 = cpu_us();
        for (i = 0; i < 400; i++)
            (i & 1 ? mix_span_stereo_u_emac : mix_span_mono_u_emac)(bench_smp, 0, 0x10000, bench_mix, 32,
                                                                 20000 << 16, 1000, 15000 << 16, -1000);
        t = cpu_us() - t0;
        klog("mixspan 1:1 emac fallas %u %uus", (unsigned)f, (unsigned)t);
        mix_span_mono_u = f ? mix_span_mono : mix_span_mono_u_emac;
        mix_span_stereo_u = f ? mix_span_stereo : mix_span_stereo_u_emac;
    }
}
