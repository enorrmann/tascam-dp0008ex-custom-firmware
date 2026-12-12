/* bench runtime for qemu-m68k -cpu cfv4e: no libc (Debian's is 68020 code) */
#include <stdint.h>
#include <stddef.h>
int main(int argc, char **argv);

static long sys3(long n, long a, long b, long c)
{
    register long d0 __asm__("d0") = n;
    register long d1 __asm__("d1") = a;
    register long d2 __asm__("d2") = b;
    register long d3 __asm__("d3") = c;
    __asm__ volatile("trap #0" : "+d"(d0) : "d"(d1), "d"(d2), "d"(d3) : "memory");
    return d0;
}
void bench_exit(int c) { sys3(1, c, 0, 0); for (;;); }
void bench_puts(const char *s) { size_t n = 0; while (s[n]) n++; sys3(4, 1, (long)s, (long)n); }
void bench_putu(uint32_t v)
{
    char b[12]; int i = 11;
    b[i] = 0;
    do { b[--i] = (char)('0' + v % 10); v /= 10; } while (v);
    bench_puts(b + i);
}
int bench_atoi(const char *s) { int v = 0, neg = *s == '-'; if (neg) s++; while (*s >= '0' && *s <= '9') v = v * 10 + *s++ - '0'; return neg ? -v : v; }

void *memset(void *d, int c, size_t n) { uint8_t *p = d; while (n--) *p++ = (uint8_t)c; return d; }
void *memcpy(void *d, const void *s, size_t n) { uint8_t *p = d; const uint8_t *q = s; while (n--) *p++ = *q++; return d; }
void *memmove(void *d, const void *s, size_t n)
{
    uint8_t *p = d; const uint8_t *q = s;
    if (p < q) while (n--) *p++ = *q++; else { p += n; q += n; while (n--) *--p = *--q; }
    return d;
}
int memcmp(const void *a, const void *b, size_t n) { const uint8_t *p = a, *q = b; for (; n; n--, p++, q++) if (*p != *q) return *p - *q; return 0; }
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }

/* the stack at entry: argc, argv[] */
__asm__(".globl _start\n_start:\n"
        "  movel %sp@, %d0\n  lea %sp@(4), %a0\n"
        "  movel %a0, %sp@-\n  movel %d0, %sp@-\n"
        "  jsr main\n  movel %d0, %sp@-\n  jsr bench_exit\n");
