/* PADLOOP tools/bench: the voice loops (drum_machine/app/core/mixspan_cf.S, EMAC) against their C model as this
 * engine calls them, reverse (negative steps) included (core/plcheck.c), and the import's sinc dot product
 * (dsplib/rsdot.c, EMAC) against its model, on the emulated chip (emu/out/cfrun: its EMAC model is checked against the
 * chip; qemu's EMAC is wrong).  span_check.sh builds and runs it. */
#include <stdint.h>
#include "mixspan.h"
#include "plcheck.h"

void bench_puts(const char *s);
void bench_putu(uint32_t v);
void bench_exit(int c);

int main(int argc, char **argv)
{
    uint32_t n = 20000, a, b, c, d;
    (void)argc;
    (void)argv;
    a = pl_span_check(mix_span_mono_emac, mix_span_stereo_emac, n, 0x5eed);
    b = mixspan_check(mix_span_mono_emac, mix_span_stereo_emac, n / 4);
    c = mixspan_check_unity(mix_span_mono_u_emac, mix_span_stereo_u_emac, n / 4);
    d = pl_rsdot_check(n, 0x51c);
    bench_puts("span fwd+rev emac: "); bench_putu(n); bench_puts(" cases, "); bench_putu(a); bench_puts(" mismatches\n");
    bench_puts("mixspan emac: "); bench_putu(b); bench_puts(" mismatches, 1:1 emac: "); bench_putu(c); bench_puts("\n");
    bench_puts("import sinc rs_dot emac: "); bench_putu(n); bench_puts(" cases, "); bench_putu(d); bench_puts(" mismatches\n");
    bench_exit(a || b || c || d);
    return 0;
}
