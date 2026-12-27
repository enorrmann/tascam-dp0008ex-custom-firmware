/* SPDX-License-Identifier: MIT
 * The scheduler's heap (../heap.c) and its task hash (rtos.h RT_HASH, rt_cf.S tcb_of) on the PC.
 *   make -C drum_machine/kernel/rtos/test
 * The heap: random allocations and frees against a shadow list: every block 16-aligned, inside the heap, no two
 * overlapping, its bytes kept; the free count back to the start when all is freed (the neighbours merged); a
 * request too big refused through vApplicationMallocFailedHook.  The hash: 16 one-bit values, 16 different slots.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>

/* rtos.h stands in: the heap needs the lock, the assert and the failure hook */
#define RTOS_H
static volatile uint32_t rt_lock;
static int fails, asserts;
static inline void rt_lock_all(void) { rt_lock++; }
static long rt_unlock_all(void) { rt_lock--; return 0; }
#define configASSERT(x) do { if (!(x)) asserts++; } while (0)
static void vApplicationMallocFailedHook(void) { fails++; }
void *pvPortMalloc(size_t n);
void vPortFree(void *v);
size_t xPortGetFreeHeapSize(void);
#include "../heap.c"

#define RT_HASH(b)  ((((uint32_t)(b) * 0x0F65u) >> 12) & 15u)   /* as rtos.h */

#define N 400
static struct { uint8_t *p; size_t n; uint8_t fill; } live[N];

static int check(const char *what)
{
    int i, j, bad = 0;
    for (i = 0; i < N; i++) {
        if (!live[i].p)
            continue;
        if ((uintptr_t)live[i].p & 15u)
            bad++, printf("%s: block %d not 16-aligned\n", what, i);
        if (live[i].p < ucHeap || live[i].p + live[i].n > ucHeap + HEAP_SIZE)
            bad++, printf("%s: block %d outside the heap\n", what, i);
        for (j = 0; j < (int)live[i].n; j++)
            if (live[i].p[j] != live[i].fill) {
                bad++, printf("%s: block %d overwritten at %d\n", what, i, j);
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
    int bad = 0, i, k, slot[16];
    size_t start;
    srand(1);
    vPortFree(pvPortMalloc(1));
    start = xPortGetFreeHeapSize();
    for (k = 0; k < 20000; k++) {
        i = rand() % N;
        if (live[i].p) {
            vPortFree(live[i].p);
            live[i].p = NULL;
        } else {
            size_t n = (rand() & 1) ? (size_t)(rand() % 64 + 1) : (size_t)(rand() % 8000 + 1);
            live[i].p = pvPortMalloc(n);
            live[i].n = n;
            live[i].fill = (uint8_t)k;
            if (live[i].p)
                memset(live[i].p, live[i].fill, n);
        }
        if (k % 1000 == 0)
            bad += check("random");
    }
    bad += check("random");
    for (i = 0; i < N; i++)
        if (live[i].p)
            vPortFree(live[i].p), live[i].p = NULL;
    if (xPortGetFreeHeapSize() != start)
        bad++, printf("all freed: %zu B free, %zu at the start (blocks not merged)\n", xPortGetFreeHeapSize(), start);
    if (!pvPortMalloc(start - 16) || fails)
        bad++, printf("the whole heap as one block refused\n");
    if (pvPortMalloc(HEAP_SIZE) || fails != 1)
        bad++, printf("a block over the heap not refused through the hook\n");
    if (asserts || rt_lock)
        bad++, printf("asserts %d, lock %u\n", asserts, (unsigned)rt_lock);

    memset(slot, -1, sizeof slot);
    for (i = 0; i < 16; i++) {
        unsigned h = RT_HASH(1u << i);
        if (slot[h] >= 0)
            bad++, printf("hash: bits %d and %d in slot %u\n", slot[h], i, h);
        slot[h] = i;
    }
    printf("heap_test: %s (%d)\n", bad ? "FAIL" : "ok", bad);
    return bad != 0;
}
