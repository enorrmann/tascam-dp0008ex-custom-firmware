/* SPDX-License-Identifier: MIT
 * The sample pool (../../src/mempool.c) on the PC, with its two regions (kernel 2.1): [POOL_BASE, POOL_END) and
 * [_end, POOL_TOP), the kernel between them held by a used block that never moves.
 *   make -C drum_machine/kernel/rtos/test
 * The SDRAM's addresses are mapped at the same place (mmap, 0x10000 up), the kernel's end where PADLOOP's is
 * (POOL_KERNEL_END 0x75dbb0, the Makefile's).  Random allocations and frees against a shadow list: every block 16-aligned, in one of the two
 * regions, never on the kernel, no two overlapping, its bytes kept; the pool filled to the last byte reaches
 * pool_size(); all freed, pool_free_bytes() and pool_largest() as at the start.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/mman.h>
#include "../../src/mempool.c"

#define N 300
static struct { uint8_t *p; uint32_t n; uint8_t fill; } live[N];
static uint32_t lo_end, hi_start;
static unsigned long rnd = 12345;
static uint32_t rnd32(void) { rnd = rnd * 1103515245u + 12345u; return (uint32_t)(rnd >> 8); }

static int in_pool(uint8_t *p, uint32_t n)
{
    uint32_t a = (uint32_t)(uintptr_t)p;
    return (a >= POOL_BASE + HDR && a + n <= lo_end) || (a >= hi_start + HDR && a + n <= POOL_TOP);
}

static int check(const char *what)
{
    int i, j, bad = 0;
    for (i = 0; i < N; i++) {
        uint32_t k;
        if (!live[i].p)
            continue;
        if ((uintptr_t)live[i].p & 15u)
            bad++, printf("%s: block %d not 16-aligned\n", what, i);
        if (!in_pool(live[i].p, live[i].n))
            bad++, printf("%s: block %d at %p (%u B) outside the regions\n", what, i, (void *)live[i].p,
                          (unsigned)live[i].n);
        for (k = 0; k < live[i].n; k += 997)
            if (live[i].p[k] != live[i].fill) {
                bad++, printf("%s: block %d lost its bytes\n", what, i);
                break;
            }
        for (j = i + 1; j < N; j++)
            if (live[j].p && live[i].p < live[j].p + live[j].n && live[j].p < live[i].p + live[i].n)
                bad++, printf("%s: blocks %d and %d overlap\n", what, i, j);
    }
    return bad;
}

int main(void)
{
    int bad = 0, round, i, two = 0;
    uint32_t free0, big0, total;
    if (mmap((void *)0x10000, 0x7F0000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0)
        != (void *)0x10000) {
        printf("pool_test: cannot map the SDRAM's addresses (vm.mmap_min_addr?): skipped\n");
        return 0;
    }
    pool_init();
    lo_end = POOL_END - HDR;
    hi_start = (POOL_KERNEL_END + 15u) & ~15u;
    if (!gap)
        bad++, printf("no second region\n");
    free0 = pool_free_bytes(), big0 = pool_largest();
    if (pool_size() != (lo_end - POOL_BASE) + (POOL_TOP - hi_start))
        bad++, printf("pool_size %u, the regions %u\n", (unsigned)pool_size(),
                      (unsigned)((lo_end - POOL_BASE) + (POOL_TOP - hi_start)));
    for (round = 0; round < 20000; round++) {
        i = (int)(rnd32() % N);
        if (live[i].p) {
            pool_free(live[i].p);
            live[i].p = NULL;
        } else {
            uint32_t n = 1 + rnd32() % (round & 1 ? 400000u : 4000u);
            uint8_t *p = pool_alloc(n);
            if (p) {
                live[i].p = p, live[i].n = n, live[i].fill = (uint8_t)rnd32();
                memset(p, live[i].fill, n);
                if ((uint32_t)(uintptr_t)p >= hi_start)
                    two++;
            }
        }
        if (round % 1000 == 0)
            bad += check("random");
    }
    bad += check("random");
    for (i = 0; i < N; i++)
        if (live[i].p) {
            pool_free(live[i].p);
            live[i].p = NULL;
        }
    if (pool_free_bytes() != free0 || pool_largest() != big0)
        bad++, printf("all freed: free %u largest %u, at the start %u %u\n", (unsigned)pool_free_bytes(),
                      (unsigned)pool_largest(), (unsigned)free0, (unsigned)big0);
    /* filled: the two regions' bytes, less a header a block */
    total = 0;
    for (i = 0; i < N; i++) {
        uint32_t n = pool_largest();
        if (!n)
            break;
        live[i].p = pool_alloc(n), live[i].n = n, live[i].fill = (uint8_t)i;
        memset(live[i].p, (uint8_t)i, n);
        total += n + HDR;
    }
    bad += check("filled");
    if (total != pool_size())
        bad++, printf("filled: %u B in blocks, pool_size %u\n", (unsigned)total, (unsigned)pool_size());
    printf("pool_test: %s (%d), %u KB + %u KB, %d blocks in the second region\n", bad ? "FAILED" : "ok", bad,
           (unsigned)((lo_end - POOL_BASE) / 1024u), (unsigned)((POOL_TOP - hi_start) / 1024u), two);
    return bad != 0;
}
