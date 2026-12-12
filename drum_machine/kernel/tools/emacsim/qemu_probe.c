#include <stdint.h>
void bench_puts(const char *s);
int32_t p_frac_mac(int32_t, int32_t, int32_t), p_int_mac(int32_t, int32_t, int32_t), p_int_msac(int32_t, int32_t, int32_t),
        p_int_macw(int32_t, int32_t, int32_t), p_int_macld(int32_t, int32_t, int32_t, int32_t);
static void hex(uint32_t v) { static const char h[] = "0123456789abcdef"; char b[10]; int i; for (i = 0; i < 8; i++) b[i] = h[v >> (28 - 4 * i) & 15]; b[8] = 0; bench_puts(b); }
static void row(const char *what, uint32_t want, uint32_t got)
{
    bench_puts(what); bench_puts(": manual "); hex(want); bench_puts(", qemu "); hex(got);
    bench_puts(want == got ? "  same\n" : "  WRONG\n");
}
int main(void)
{
    row("fractional mac.l 0.5 x 0.5 (MACSR 0x20)", 0x20000000u, (uint32_t)p_frac_mac(0, 0x40000000, 0x40000000));
    row("integer mac.l 5 + -3 x 7      ", (uint32_t)-16, (uint32_t)p_int_mac(5, -3, 7));
    row("integer msac.l 5 - -3 x 7     ", 26u, (uint32_t)p_int_msac(5, -3, 7));
    row("integer mac.w 5 + -3 x 7 (words)", (uint32_t)-16, (uint32_t)p_int_macw(5, 0x1234fffd, 0x56780007));
    row("integer mac.l with load 5 + -3 x 7, + 100", 84u, (uint32_t)p_int_macld(5, -3, 7, 100));
    return 0;
}
