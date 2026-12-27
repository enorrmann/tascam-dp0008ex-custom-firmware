/* PADLOOP host tests: the kernel's clock (the rest of it is not needed by the code under test) */
#ifndef KERNEL_H
#define KERNEL_H
#define KBSS16 __attribute__((aligned(16)))   /* (the kernel's: .bss.a16, placed on a line) */
#include <stdint.h>
#include <time.h>
static inline uint32_t uptime_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000u + t.tv_nsec / 1000000u);
}
#endif
