/* SPDX-License-Identifier: MIT
 * rt: the scheduler's C half (rtos.h): what does not run every period.  rt_cf.S has the hot half in assembly: the
 * tick and its wake-ups, the switch, the periodic calls (the delays, the notifications), the fast paths of the
 * semaphores and of xTaskResumeAll, and the routines this file calls (rt_unwait, rt_sleep_on, rt_check).
 *
 * Every call masks at IPL 4 (rt_mask: the tick is 3, the only interrupt that calls the scheduler) and switches with
 * TRAP #14 inside the mask: the task comes back there, with the mask it left with.  A task that blocks clears its bit
 * in rt_ready, and with a timeout sets it in rt_sleep and brings rt_until down to it; whatever wakes it (rt_unwait)
 * undoes both.  A task waiting for a mutex keeps its bit: rt_pick() runs the owner in its place.
 */
#include <string.h>
#include "rtos.h"
#include "board.h"
#include "kernel.h"

/* (2.1) the state (rt_cur, rt_ready, rt_sleep, rt_ticks, rt_until, rt_isp, rt_mac, rt_lock, rt_tcb, rt_crit,
 * rt_idle_n, rt_pdiv) is in start.S's vbr_sram, in the holes of the vector table's copy: in SRAM0 with it, or where
 * tools/rtsram.py puts the block */
extern volatile uint32_t rt_pdiv;        /* the tick's count to the panel's next scan */
uint32_t rt_kstack[RT_KSTACK / 4] __attribute__((aligned(16)));   /* the tick's, the idle loop's, the level-6 handlers' */
#if RT_POOL
rt_task rt_tpool[RT_POOL];               /* the first control blocks rt_create gives out (SRAM when room) */
static uint32_t rt_tpool_n;
#endif
static uint32_t rt_used;
const char *rt_names[RT_TASKS];          /* by RT_HASH(bit): what no switch reads stays out of the control block */
volatile uint8_t rt_started;
#if RT_STATS
static struct { uint32_t *lo; uint32_t words, run; } rt_dbg[RT_TASKS];   /* the stacks' bounds, the CPU time */
static uint32_t rt_t0, rt_idle_run;
#endif

/* rt_cf.S */
void rt_go(void) __attribute__((noreturn));
void rt_unwait(rt_task *t);                          /* (masked) t's wait over: off rt_sleep and its wq, ready */
void rt_sleep_on(rt_task *t, uint32_t timeout);      /* (masked) the timeout of the wait that follows */
long rt_check(void);                                 /* (masked, a task) a switch when another should run */
long rt_sem_take_slow(rt_sem *s, uint32_t timeout);  /* (rt_cf.S's fast paths fall into these) */
long rt_sem_give_slow(rt_sem *s);

_Static_assert(offsetof(rt_task, mtx) == 4 && offsetof(rt_task, bit) == 8 && offsetof(rt_task, wake) == 12 &&
               offsetof(rt_task, notify) == 16 && offsetof(rt_task, wq) == 20 && offsetof(rt_task, flags) == 24 &&
               offsetof(rt_task, ctx) == 28 && offsetof(rt_task, emac) == 88 && sizeof(rt_task) == 120 &&
               RT_F_WN == 1 && RT_F_SUSP == 2 && RT_F_MAC == 4, "rt_cf.S: the control block's offsets");
_Static_assert(offsetof(rt_sem, owner) == 0 && offsetof(rt_sem, waiters) == 4 && offsetof(rt_sem, kind) == 8 &&
               offsetof(rt_sem, count) == 9, "rt_cf.S: the semaphore's offsets");
_Static_assert(RT_KSTACK == 384, "rt_cf.S: KSTACK");

static inline __attribute__((always_inline)) uint32_t rt_mask(void)
{
    uint32_t sr;
    __asm volatile ("move.w %%sr,%0\n\tmove.w #0x2400,%%sr" : "=d"(sr) :: "memory", "cc");
    return sr;
}
static inline __attribute__((always_inline)) void rt_unmask(uint32_t sr)
{
    __asm volatile ("move.w %0,%%sr" :: "d"(sr) : "memory", "cc");
}

/* the task that should run: the top ready bit, or the owner of the mutex it waits for, through a chain of owners;
 * a bit whose owner cannot run gives way to the next.  (uint32_t: rt_cf.S takes it from d0) */
uint32_t rt_pick(void)
{
    uint32_t m = rt_ready;
    while (m) {
        uint32_t b = m & -m;
        rt_task *t = RT_TCB(b);
        int n = RT_TASKS;
        while (t->mtx && t->mtx->owner && --n)
            t = t->mtx->owner;
        if (!t->mtx && (rt_ready & t->bit))
            return (uint32_t)t;
        m ^= b;
    }
    return 0;
}

#if RT_STATS
/* rt_cf.S, at each switch: the time since the last one to the task leaving (or to the idle loop), and its stack's
 * bounds (the SP it left with) */
void rt_account(void)
{
    uint32_t n = cpu_us();
    rt_task *t = rt_cur;
    if (t) {
        unsigned h = RT_HASH(t->bit);
        rt_dbg[h].run += n - rt_t0;
        if (t->sp < (uint32_t)rt_dbg[h].lo + 16u)
            vApplicationStackOverflowHook(t, (char *)rt_names[h]);
    } else {
        rt_idle_run += n - rt_t0;
    }
    rt_t0 = n;
}
uint32_t rt_idle_us(void) { return rt_idle_run; }
uint32_t rt_stack_used(rt_task *t)
{
    return t ? stack_used(rt_dbg[RT_HASH(t->bit)].lo, rt_dbg[RT_HASH(t->bit)].words) : 0;
}
#else
uint32_t rt_stack_used(rt_task *t) { (void)t; return 0; }
uint32_t rt_idle_us(void) { return 0; }
#endif

/* ---------------------------------------------------------------- notifications */
/* from an interrupt (or a task that wants no switch here): a switch it calls for comes at the next tick */
void rt_notify_give_isr(rt_task *t, long *woken)
{
    uint32_t sr = rt_mask();
    t->notify++;
    if ((t->flags & RT_F_WN)) {
        rt_unwait(t);
        if (rt_pick() != (uint32_t)rt_cur) {
            rt_until = 1;                        /* the next tick: rt_due() switches */
            if (woken)
                *woken = 1;
        }
    }
    rt_unmask(sr);
}

/* ---------------------------------------------------------------- suspend */
void rt_suspend(rt_task *t)
{
    uint32_t sr = rt_mask();
    if (!t)
        t = rt_cur;
    t->flags |= RT_F_SUSP;
    rt_ready &= ~t->bit;
    if (t == rt_cur)
        rt_yield();
    rt_unmask(sr);
}

/* (as FreeRTOS) back to ready: what it waited for, if anything, ends as a timeout */
void rt_resume(rt_task *t)
{
    uint32_t sr = rt_mask();
    if (t->flags & RT_F_SUSP) {
        t->flags &= (uint8_t)~RT_F_SUSP;
        rt_unwait(t);
        rt_check();
    }
    rt_unmask(sr);
}

/* ---------------------------------------------------------------- mutexes, binary semaphores */
rt_sem *rt_sem_init(rt_sem *s, int kind)
{
    int heap = !s;
    if (!s && !(s = pvPortMalloc(sizeof *s)))
        return NULL;
    memset(s, 0, sizeof *s);
    s->kind = (uint8_t)kind;
    s->heap = (uint8_t)heap;
    return s;
}

void rt_sem_free(rt_sem *s)
{
    if (s && s->heap)
        vPortFree(s);
}

/* (the tick) a binary semaphore given: its top waiter woken, no switch here (1: the tick looks) */
long rt_sem_give_isr(rt_sem *s)
{
    uint32_t sr = rt_mask();
    long woke = 0;
    if (s->waiters) {
        rt_task *t = RT_TCB(s->waiters & -s->waiters);
        t->res = 1;
        rt_unwait(t);
        woke = 1;
    } else {
        s->count = 1;
    }
    rt_unmask(sr);
    return woke;
}

/* (inside rt_mask) a wait on a waiters word; 1 = woken by what it waited on, 0 = the timeout */
static int rt_wait_on(rt_task *me, uint32_t *wq, uint32_t timeout)
{
    me->res = 0;
    me->wq = wq;
    *wq |= me->bit;
    rt_ready &= ~me->bit;
    rt_sleep_on(me, timeout);
    rt_yield();
    return me->res;
}

/* (rt_cf.S rt_sem_take: the mutex held, the semaphore not given) */
long rt_sem_take_slow(rt_sem *s, uint32_t timeout)
{
    rt_task *me = rt_cur;
    uint32_t sr = rt_mask();
    long got;
    if (!s->kind) {                                       /* a mutex (before the start: me NULL, always free) */
        if (!s->owner) {
            s->owner = me;
        } else if (timeout && me && s->owner != me) {
            me->mtx = s;                                  /* its bit stays: rt_pick runs the owner in its place */
            me->wq = &s->waiters;
            s->waiters |= me->bit;
            rt_sleep_on(me, timeout);
            rt_yield();                                   /* back with the mutex (rt_sem_give) or the timeout */
        }
        got = s->owner == me;
    } else if (s->count) {
        s->count = 0;
        got = 1;
    } else {
        got = timeout && me ? rt_wait_on(me, &s->waiters, timeout) : 0;
    }
    rt_unmask(sr);
    return got;
}

/* (rt_cf.S rt_sem_give: someone waits, or not the owner) */
long rt_sem_give_slow(rt_sem *s)
{
    uint32_t sr = rt_mask();
    long ok = 1;
    if (!s->kind && s->owner != rt_cur) {
        ok = 0;                                           /* not its owner */
    } else if (s->waiters) {
        rt_task *t = RT_TCB(s->waiters & -s->waiters);    /* the top waiter: handed over */
        if (!s->kind)
            s->owner = t;
        t->res = 1;
        rt_unwait(t);
        rt_check();
    } else if (!s->kind) {
        s->owner = NULL;
    } else {
        s->count = 1;
    }
    rt_unmask(sr);
    return ok;
}

/* ---------------------------------------------------------------- tasks */
static void rt_exit(void)
{
    panic("task returned: %s", rt_name(NULL));
}

/* the free bit for a priority: after every task of this priority or above (the first created wins a tie), before
 * every task below; its home (2 bits a priority) when free */
static int rt_bit_for(unsigned prio)
{
    int lo = 0, hi = RT_TASKS - 1, i, home = 2 * (RT_PRIOS - 1 - (int)prio);
    for (i = 0; i < RT_TASKS; i++)
        if (rt_used & (1u << i)) {
            if (RT_TCB(1u << i)->prio >= prio)
                lo = i + 1;
            else if (hi >= i)
                hi = i - 1;
        }
    if (home < lo)
        home = lo;
    if (home > hi)
        home = hi;
    for (i = home; i <= hi; i++)
        if (!(rt_used & (1u << i)))
            return i;
    for (i = home - 1; i >= lo; i--)
        if (!(rt_used & (1u << i)))
            return i;
    return -1;
}

rt_task *rt_create(rt_task *t, TaskFunction_t fn, const char *name, void *arg, uint32_t *stack, uint32_t words,
                   unsigned prio)
{
    unsigned p = prio & 0xFFu;
    uint32_t *top, sr;
    int i;
    if (p >= RT_PRIOS)
        p = RT_PRIOS - 1;
#if RT_POOL
    if (!t && rt_tpool_n < RT_POOL)              /* the pool first: its blocks are in SRAM when there is room */
        t = &rt_tpool[rt_tpool_n++];
#endif
    if (!stack) {                                /* stack and control block in one heap block (16-aligned) */
        stack = pvPortMalloc(words * 4u + (t ? 0 : sizeof *t));
        if (!stack)
            return NULL;
        if (!t)
            t = (rt_task *)(stack + words);
    } else if (!t && !(t = pvPortMalloc(sizeof *t))) {
        return NULL;
    }
    memset(t, 0, sizeof *t);
#if RT_STATS
    for (i = 0; i < (int)words; i++)
        stack[i] = RT_FILL;
#endif
    top = stack + words;
    t->flags = (prio & RT_NOMAC) ? 0 : RT_F_MAC; /* its EMAC registers start at 0 (memset) */
    *--top = (uint32_t)arg;
    *--top = (uint32_t)rt_exit;                  /* the return address of fn */
    *--top = (uint32_t)fn;                       /* the exception frame: PC, */
    *--top = 0x40002000UL;                       /* format 4, SR supervisor, IPL 0; the registers 0 (memset) */
    t->sp = (uint32_t)top;
    t->prio = (uint8_t)p;
    sr = rt_mask();
    i = rt_bit_for(p);
    if (i < 0)
        panic("rt: no room for %s (prio %u)", name, p);
    t->bit = 1u << i;
    RT_TCB(t->bit) = t;
    rt_names[RT_HASH(t->bit)] = name;
#if RT_STATS
    rt_dbg[RT_HASH(t->bit)].lo = stack;
    rt_dbg[RT_HASH(t->bit)].words = words;
    rt_dbg[RT_HASH(t->bit)].run = 0;
#endif
    rt_used |= t->bit;
    rt_ready |= t->bit;
    rt_check();
    rt_unmask(sr);
    return t;
}

const char *rt_name(rt_task *t)
{
    if (!t)
        t = rt_cur;
    return t ? rt_names[RT_HASH(t->bit)] : "idle";
}

/* the CPU logs: each task, then the idle loop ("IDLE") */
UBaseType_t uxTaskGetSystemState(TaskStatus_t *ts, UBaseType_t n, uint32_t *total)
{
    UBaseType_t k = 0;
    uint32_t i;
    rt_lock_all();
    for (i = 0; i < RT_TASKS && k < n; i++)
        if (rt_used & (1u << i)) {
            rt_task *t = RT_TCB(1u << i);
            ts[k].xHandle = t;
            ts[k].pcTaskName = rt_names[RT_HASH(t->bit)];
#if RT_STATS
            ts[k].ulRunTimeCounter = rt_dbg[RT_HASH(t->bit)].run;
#else
            ts[k].ulRunTimeCounter = 0;
#endif
            k++;
        }
    if (k < n) {
        ts[k].xHandle = (TaskHandle_t)(void *)rt_kstack;          /* (a handle the logs tell apart) */
        ts[k].pcTaskName = "IDLE";
        ts[k].ulRunTimeCounter = rt_idle_us();
        k++;
    }
    rt_unlock_all();
    if (total)
        *total = 0;
    return k;
}

void rt_start(void)
{
#if RT_STATS
    uint32_t i;
    for (i = 1; i < RT_KSTACK / 4; i++)
        rt_kstack[i] = RT_FILL;
#endif
    rt_mask();                                   /* (the tick stays out until the first task runs) */
    rt_kstack[0] = RT_KMAGIC;
    rt_until = 0x7FFFFFFFu;
    rt_pdiv = 2;                                 /* (rt_cf.S PANEL_T) */
    /* TIMER1: the stock RTOS tick (FUN_00052ce8) */
    TMR1 = 0;
    TCN1 = 0;
    TRR1 = TICK_TRR;
    TER1 = TER_REF | TER_CAP;
    ICR(2) = ICR_AVEC | ICR_IL(TICK_IRQ_LEVEL) | ICR_IP(0);
    TMR1 = TICK_TMR;
    IMR &= ~IMR_TIMER1;
    rt_started = 1;
    rt_go();
}
