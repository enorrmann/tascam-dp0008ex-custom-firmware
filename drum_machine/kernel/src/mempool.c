/* Sample memory pool (see mempool.h): first fit, boundary tags, coalescing. */
#include "kernel.h"
#include "mempool.h"
#include "FreeRTOS.h"
#include "semphr.h"

struct blk {                    /* 16 bytes, keeps the payload 16-byte aligned */
    uint32_t size;              /* whole block, header included */
    uint32_t prev;              /* size of the previous block, 0 = first */
    uint32_t used;
    uint32_t magic;
};
#define MAGIC   0x504f4f4cUL     /* "POOL" */
#define HDR     sizeof(struct blk)

static SemaphoreHandle_t mtx;

extern uint8_t _end[];                  /* kernel.ld: the kernel's image, .bss and reset stack end here */
#ifndef POOL_KERNEL_END
#define POOL_KERNEL_END ((uint32_t)(uintptr_t)_end)   /* (rtos/test/pool_test.c sets it: PADLOOP's) */
#endif
static uint32_t top, gap;               /* (2.1) the list's end; the bridge's size (the kernel, not the pool's) */

static struct blk *first(void) { return (struct blk *)POOL_BASE; }
static struct blk *next(struct blk *b) { return (struct blk *)((uint8_t *)b + b->size); }
static int is_end(struct blk *b) { return (uint32_t)(uintptr_t)b >= top; }
static struct blk *prevb(struct blk *b) { return b->prev ? (struct blk *)((uint8_t *)b - b->prev) : 0; }

static void lock(void)   { if (mtx) xSemaphoreTake(mtx, portMAX_DELAY); }
static void unlock(void) { if (mtx) xSemaphoreGive(mtx); }

/* (2.1) two regions in one list: [POOL_BASE, POOL_END - HDR) free; a used block (the bridge) from POOL_END - HDR up
 * to _end, over the kernel, never freed; [_end, POOL_TOP) free.  The blocks keep their boundary tags across it: the
 * bridge is used, so nothing merges into it. */
void pool_init(void)
{
    struct blk *b = first(), *br, *hi;
    uint32_t lo_end = POOL_END - HDR, hi_start = (POOL_KERNEL_END + 15u) & ~15u;
    top = POOL_END;
    gap = 0;
    b->size = POOL_END - POOL_BASE;
    b->prev = 0;
    b->used = 0;
    b->magic = MAGIC;
    if (hi_start + 64u * 1024u <= POOL_TOP) {    /* worth a region: 64 KB at least */
        b->size = lo_end - POOL_BASE;
        br = (struct blk *)(uintptr_t)lo_end;
        br->size = hi_start - lo_end;
        br->prev = b->size;
        br->used = 1;
        br->magic = MAGIC;
        hi = (struct blk *)(uintptr_t)hi_start;
        hi->size = POOL_TOP - hi_start;
        hi->prev = br->size;
        hi->used = 0;
        hi->magic = MAGIC;
        top = POOL_TOP;
        gap = br->size;
    }
    if (!mtx)
        mtx = xSemaphoreCreateMutex();
    klog("pool %uK @%06x + %uK @%06x", (unsigned)((POOL_END - POOL_BASE) / 1024), (unsigned)POOL_BASE,
         (unsigned)(gap ? (POOL_TOP - hi_start) / 1024 : 0), (unsigned)hi_start);
}

void *pool_alloc(uint32_t bytes)
{
    struct blk *b, *n;
    uint32_t need = ((bytes + 15) & ~15UL) + HDR;
    void *res = 0;
    if (!bytes)
        return 0;
    lock();
    for (b = first(); !is_end(b); b = next(b)) {
        if (b->magic != MAGIC)
            panic("pool corrupt @%08x", (unsigned)(uintptr_t)b);
        if (b->used || b->size < need)
            continue;
        if (b->size - need >= HDR + 64) {          /* split */
            n = (struct blk *)((uint8_t *)b + need);
            n->size = b->size - need;
            n->prev = need;
            n->used = 0;
            n->magic = MAGIC;
            b->size = need;
            if (!is_end(next(n)))
                next(n)->prev = n->size;
        }
        b->used = 1;
        res = (uint8_t *)b + HDR;
        break;
    }
    unlock();
    return res;
}

void pool_free(void *p)
{
    struct blk *b, *n, *pv;
    if (!p)
        return;
    b = (struct blk *)((uint8_t *)p - HDR);
    if (b->magic != MAGIC || !b->used)
        panic("pool_free bad %08x", (unsigned)(uintptr_t)p);
    lock();
    b->used = 0;
    n = next(b);
    if (!is_end(n) && !n->used) {                  /* merge with the next */
        b->size += n->size;
        n->magic = 0;
        if (!is_end(next(b)))
            next(b)->prev = b->size;
    }
    pv = prevb(b);
    if (pv && !pv->used) {                         /* merge with the previous */
        pv->size += b->size;
        b->magic = 0;
        if (!is_end(next(pv)))
            next(pv)->prev = pv->size;
    }
    unlock();
}

static uint32_t walk(int largest)
{
    struct blk *b;
    uint32_t tot = 0, big = 0;
    lock();
    for (b = first(); !is_end(b); b = next(b))
        if (!b->used) {
            tot += b->size - HDR;
            if (b->size - HDR > big) big = b->size - HDR;
        }
    unlock();
    return largest ? big : tot;
}

uint32_t pool_free_bytes(void) { return walk(0); }
uint32_t pool_largest(void)    { return walk(1); }
uint32_t pool_size(void)       { return top - POOL_BASE - gap; }   /* (the bridge, its header included, out) */
