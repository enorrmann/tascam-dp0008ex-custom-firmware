/* SPDX-License-Identifier: MIT
 * rt: the heap (pvPortMalloc / vPortFree), as FreeRTOS's heap_4 did it: first fit over a free list kept in address
 * order, a freed block merged with its free neighbours.  Every block starts on a 16-byte line (its header 16 bytes):
 * a buffer from here takes movem's line bursts (PORTING.md rule 25).  The lock is the scheduler's (no switch while
 * the list changes; the interrupts stay open).  rtos/test/heap_test.c runs it on the PC.
 */
#include "rtos.h"

/* The tasks' stacks and queues and the files' long names: 26 to 58 KB at the most, as the apps' CPU.LOGs have it (hp; the unit,
 * 2026-12-25/26), and the system screen's card test, 64 KB.  It was 1 MB (2.4): what is not here is the pool's */
#define HEAP_SIZE  (192u * 1024u)
#define USED       0x80000000u

typedef struct blk {
    struct blk *next;           /* the next free block (by address); NULL in a used one */
    uint32_t    size;           /* bytes, the header's 16 included; USED */
} __attribute__((aligned(16))) blk;   /* (16 on the PC too: test/heap_test.c) */
#define HDR ((uint32_t)sizeof(blk))
_Static_assert(sizeof(blk) == 16, "a block's header is a 16-byte line");

uint8_t ucHeap[HEAP_SIZE] __attribute__((aligned(16)));    /* (the emulator's name for it: emu dp8.c) */
static blk head, *tail;          /* head.next: the first free block; tail: the end marker (the top 16 bytes) */
static uint32_t free_b, min_b = HEAP_SIZE;   /* (2.1) min_b: the least free ever, the heap's peak (CPU.LOG) */

static void init(void)
{
    blk *b = (blk *)ucHeap;
    tail = (blk *)(ucHeap + HEAP_SIZE - HDR);
    tail->next = NULL;
    tail->size = USED;
    b->next = tail;
    b->size = HEAP_SIZE - HDR;
    head.next = b;
    free_b = b->size;
}

void *pvPortMalloc(size_t n)
{
    uint8_t *r = NULL;
    rt_lock_all();
    if (!tail)
        init();
    if (n && n < HEAP_SIZE) {
        uint32_t want = ((uint32_t)n + HDR + 15u) & ~15u;
        blk *p = &head, *b = head.next;
        while (b != tail && b->size < want)
            p = b, b = b->next;
        if (b != tail) {
            if (b->size - want >= 2 * HDR) {     /* the rest stays free, in b's place */
                blk *rest = (blk *)((uint8_t *)b + want);
                rest->size = b->size - want;
                rest->next = b->next;
                p->next = rest;
                b->size = want;
            } else {
                p->next = b->next;
            }
            free_b -= b->size;
            if (free_b < min_b)
                min_b = free_b;
            b->next = NULL;
            b->size |= USED;
            r = (uint8_t *)b + HDR;
        }
    }
    (void)rt_unlock_all();
    if (!r && n)
        vApplicationMallocFailedHook();
    return r;
}

void vPortFree(void *v)
{
    blk *b, *p, *nx;
    if (!v)
        return;
    b = (blk *)((uint8_t *)v - HDR);
    configASSERT(b->size & USED);
    rt_lock_all();
    b->size &= ~USED;
    free_b += b->size;
    for (p = &head; p->next < b; p = p->next)    /* (tail is above every block) */
        ;
    nx = p->next;
    if (nx != tail && (uint8_t *)b + b->size == (uint8_t *)nx) {
        b->size += nx->size;
        b->next = nx->next;
    } else {
        b->next = nx;
    }
    if (p != &head && (uint8_t *)p + p->size == (uint8_t *)b) {
        p->size += b->size;
        p->next = b->next;
    } else {
        p->next = b;
    }
    (void)rt_unlock_all();
}

size_t xPortGetMinimumEverFreeHeapSize(void) { return min_b; }
size_t xPortGetHeapSize(void) { return HEAP_SIZE; }

size_t xPortGetFreeHeapSize(void)
{
    return free_b;
}
