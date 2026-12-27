/* Minimal C library for the DP-008EX kernel (no libc, no libgcc). */
#include <string.h>
#include <stdint.h>

/* SDRAM has no cache and bursts only a 16-byte line a movem.l covers whole: 4 longs in 36 cycles against 4 x 24
 * one by one (usbprobe EMUCAL movem_sdram*, PORTING.md rule 25). The copies below move whole lines by movem once
 * the source is on a line; SRAM gains too (movem 5 cycles for 4 longs). */
static inline void line_cp(uint8_t *d, const uint8_t *s)
{
    __asm volatile ("movem.l (%1),%%d0-%%d1/%%a0-%%a1\n\tmovem.l %%d0-%%d1/%%a0-%%a1,(%0)"
                    : : "a"(d), "a"(s) : "d0", "d1", "a0", "a1", "memory");
}

/* (k2.1) gcc calls these by itself (struct copies, zeroing): an LTO link sees no call to them before it makes its
 * code, and would drop them without this */
#define KLIBC_USED __attribute__((used, externally_visible))

KLIBC_USED void *memset(void *d, int c, size_t n)
{
    uint8_t *p = d;
    uint32_t v = (uint8_t)c;
    v |= v << 8;
    v |= v << 16;
    while (n && ((uintptr_t)p & 3)) { *p++ = (uint8_t)c; n--; }
    while (n >= 4 && ((uintptr_t)p & 15)) { *(uint32_t *)p = v; p += 4; n -= 4; }
    if (n >= 16) {
        register uint32_t r0 __asm("d0") = v, r1 __asm("d1") = v;
        register uint32_t r2 __asm("a0") = v, r3 __asm("a1") = v;
        do {
            __asm volatile ("movem.l %%d0-%%d1/%%a0-%%a1,(%0)" : : "a"(p), "d"(r0), "d"(r1), "a"(r2), "a"(r3) : "memory");
            p += 16; n -= 16;
        } while (n >= 16);
    }
    while (n >= 4) { *(uint32_t *)p = v; p += 4; n -= 4; }
    while (n--) *p++ = (uint8_t)c;
    return d;
}

KLIBC_USED void *memcpy(void *d, const void *s, size_t n)
{
    uint8_t *dp = d;
    const uint8_t *sp = s;
    if ((((uintptr_t)dp ^ (uintptr_t)sp) & 3) == 0) {     /* the same alignment: bytes to a long, longs to a line */
        while (n && ((uintptr_t)sp & 3)) { *dp++ = *sp++; n--; }
        while (n >= 4 && ((uintptr_t)sp & 15)) { *(uint32_t *)dp = *(const uint32_t *)sp; dp += 4; sp += 4; n -= 4; }
        while (n >= 16) { line_cp(dp, sp); dp += 16; sp += 16; n -= 16; }
        while (n >= 4) { *(uint32_t *)dp = *(const uint32_t *)sp; dp += 4; sp += 4; n -= 4; }
    } else if ((((uintptr_t)dp ^ (uintptr_t)sp) & 1) == 0) {   /* the same parity: words */
        if (n && ((uintptr_t)sp & 1)) { *dp++ = *sp++; n--; }
        while (n >= 2) { *(uint16_t *)dp = *(const uint16_t *)sp; dp += 2; sp += 2; n -= 2; }
    }
    while (n--) *dp++ = *sp++;
    return d;
}

KLIBC_USED void *memmove(void *d, const void *s, size_t n)
{
    uint8_t *dp = d;
    const uint8_t *sp = s;
    if (dp <= sp || dp >= sp + n)
        return memcpy(d, s, n);
    dp += n; sp += n;
    while (n--) *--dp = *--sp;
    return d;
}

KLIBC_USED int memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *x = a, *y = b;
    if ((((uintptr_t)x | (uintptr_t)y) & 3) == 0)          /* longs while they are equal, then the byte that differs */
        for (; n >= 4 && *(const uint32_t *)x == *(const uint32_t *)y; n -= 4, x += 4, y += 4)
            ;
    for (; n; n--, x++, y++)
        if (*x != *y) return *x - *y;
    return 0;
}

size_t strlen(const char *s)
{
    const char *p = s;
    while (*p) p++;
    return (size_t)(p - s);
}

char *strcpy(char *d, const char *s)
{
    char *r = d;
    while ((*d++ = *s++) != 0) ;
    return r;
}

char *strncpy(char *d, const char *s, size_t n)
{
    char *r = d;
    while (n && (*d = *s) != 0) { d++; s++; n--; }
    while (n--) *d++ = 0;
    return r;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (uint8_t)*a - (uint8_t)*b;
}

int strncmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        if (*a != *b) return (uint8_t)*a - (uint8_t)*b;
        if (!*a) break;
    }
    return 0;
}

char *strchr(const char *s, int c)
{
    for (;; s++) {
        if (*s == (char)c) return (char *)s;
        if (!*s) return 0;
    }
}

char *strcat(char *d, const char *s)
{
    strcpy(d + strlen(d), s);
    return d;
}

char *strrchr(const char *s, int c)
{
    const char *r = 0;
    for (;; s++) {
        if (*s == (char)c) r = s;
        if (!*s) return (char *)r;
    }
}
