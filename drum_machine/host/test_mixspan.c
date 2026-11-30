/*
 * Voice loops (app/core/mixspan_cf.S) vs the C reference, under
 * qemu-m68k -cpu cfv4e (Makefile target "cf").  No libc: Linux syscalls
 * through trap #0.
 *
 * Expected: the MULS.L versions match (0 mismatches).  The EMAC versions
 * are reported only: qemu's EMAC model does not follow the CFPRM (word
 * operand sign extension and product scaling differ), so the device
 * checks them on the real chip at boot instead.
 */
#include <stdint.h>
#include "mixspan.h"

static long sys3(long n, long a, long b, long c)
{
    register long d0 __asm__("d0") = n;
    register long d1 __asm__("d1") = a;
    register long d2 __asm__("d2") = b;
    register long d3 __asm__("d3") = c;
    __asm__ volatile ("trap #0" : "+d"(d0) : "d"(d1), "d"(d2), "d"(d3) : "memory");
    return d0;
}
static void out(const char *s)
{
    long n = 0;
    while (s[n]) n++;
    sys3(4, 1, (long)s, n);
}
static void outn(uint32_t v)
{
    char b[12];
    int i = 11;
    b[i] = 0;
    do { b[--i] = (char)('0' + v % 10); v /= 10; } while (v);
    out(b + i);
}

void _start(void)
{
    const uint32_t n = 200000;
    uint32_t fm = mixspan_check(mix_span_mono_mul, mix_span_stereo_mul, n);
    uint32_t fe = mixspan_check(mix_span_mono_emac, mix_span_stereo_emac, n);
    out("mixspan muls.l: "); outn(n); out(" cases, "); outn(fm); out(" mismatches\n");
    out("mixspan emac (qemu, informative): "); outn(fe); out(" mismatches\n");
    /* native-rate loops: the MULS.L reference for unity cases is the general loop */
    fe = mixspan_check_unity(mix_span_mono_mul, mix_span_stereo_mul, n);
    out("mixspan muls unity cases vs C: "); outn(fe); out(" mismatches\n");
    fe = mixspan_check_unity(mix_span_mono_u_emac, mix_span_stereo_u_emac, n);
    out("mixspan 1:1 emac (qemu, informative): "); outn(fe); out(" mismatches\n");
    fe = mixspan_compare_unity(mix_span_mono_emac, mix_span_stereo_emac, mix_span_mono_u_emac, mix_span_stereo_u_emac, n);
    out("mixspan 1:1 emac vs emac, unity cases (qemu): "); outn(fe); out(" mismatches\n");
    sys3(1, fm ? 1 : 0, 0, 0);
    for (;;) ;
}
