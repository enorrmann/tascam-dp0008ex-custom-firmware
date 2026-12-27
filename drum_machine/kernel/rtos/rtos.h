/* SPDX-License-Identifier: MIT
 * rt: the DP-008EX kernel's own scheduler (kernel 2.0), made for this chip: the MCF5249 (ColdFire V2, ISA_A: no
 * FF1), no D-cache, the SDRAM ~24 cycles a read, SRAM 1 cycle, one A7.  ARCHITECTURE.md "The scheduler".
 *
 *  - Up to 16 tasks, each a bit of rt_ready; bit 0 is the highest priority.  The bit of the running task's top is
 *    the lowest set bit (x & -x: 3 instructions, no FF1 needed) and its control block comes from a 16-entry table
 *    by the bit's de Bruijn hash (one MULU.W): the same cost for every task, no lists to walk.
 *  - A tick that wakes nobody is ~20 instructions (rt_cf.S): rt_until counts down to the next timeout, so the
 *    tick looks at no task until one is due; then it looks at the sleeping ones only (rt_sleep).  (2.1) The tick
 *    also runs the front panel (panel.c panel_tick, every PANEL_MS): no panel task.
 *  - Only the tick (level 3) switches from an interrupt; every other wake-up from a task switches at once
 *    (TRAP #14), from another interrupt at the next tick.  The kernel's critical sections are a move to SR (IPL 4).
 *  - No idle task: with nothing to run, the CPU loops in rt_idle on the kernel stack (rt_kstack).  (2.1) One stack
 *    for the interrupts too: the tick, the idle loop and the level-6 handlers (audio.c ISR6_ENTRY) all use it.
 *  - The EMAC is switched lazily: its registers stay with the last task that uses it (rt_mac), and a task created
 *    with RT_NOMAC never moves them.
 *  - (2.1) The scheduler's variables and the task table live in the holes of the vector table's SRAM copy
 *    (start.S vbr_sram: vectors 16-23 and 48-63 are reserved on the V2).
 *  - Mutexes with priority inheritance by proxy: a task waiting for a mutex keeps its bit, and the scheduler runs
 *    the mutex's owner in its place (rt_pick), through any chain of owners.
 *
 * The FreeRTOS names the kernel and the applications use are kept (below): they are this scheduler's calls.
 */
#ifndef RTOS_H
#define RTOS_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(DM_TEST) || defined(DM_RTSTATS)
#define RT_STATS 1          /* LOG builds: the CPU time of each task (cpu_us at each switch), the stacks filled */
#else
#define RT_STATS 0
#endif

#define RT_TASKS      16
#define RT_PRIOS      8               /* priorities 0 (lowest) .. 7, as FreeRTOS's configMAX_PRIORITIES */
#define RT_NOMAC      0x100u          /* OR it into a priority: the task never uses the EMAC (no EMAC switch for it) */
#define RT_KSTACK     384u            /* bytes: the kernel's stack: the tick (and the panel's scan in it), the idle loop,
                                         * the level-6 handlers and what comes on top (2.0 on the unit: 72 B the tick's,
                                         * 56 B the level-6 stack's) */
#define RT_KMAGIC     0x5254AB1EUL    /* rt_kstack[0]: the audio task checks it */
#define RT_FILL       0xa5a5a5a5UL    /* the stacks' fill (RT_STATS): stack_used() counts what is still this */
#ifndef RT_POOL
#define RT_POOL       2               /* control blocks rt_create takes before the heap (rt_tpool, SRAM when room): the
                                         * port's Makefile sets how many tasks it creates on the heap */
#endif

struct rt_sem;

/* The control block (rt_cf.S knows the offsets): 120 bytes.  It holds the task's context: a switch writes and reads
 * no stack but the 8-byte exception frame, and the block is in SRAM when it can be (tools/rtsram.py; the static ones,
 * the pool rt_create takes from).  (2.1) What a switch never reads is out of it: the name (rt_names), and in the
 * RT_STATS builds the stack's bounds and the CPU time (rt_dbg), both by the bit's hash. */
typedef struct rt_task {
    uint32_t        sp;      /*   0 the saved SP: the exception frame (format/SR, PC) */
    struct rt_sem  *mtx;     /*   4 the mutex it waits for: its bit stays set and the owner runs in its place */
    uint32_t        bit;     /*   8 1 << index (bit 0: the highest priority) */
    uint32_t        wake;    /*  12 the tick it wakes at (in rt_sleep) */
    uint32_t        notify;  /*  16 the notification count */
    uint32_t       *wq;      /*  20 the waiters word of what it waits on */
    uint8_t         flags;   /*  24 RT_F_* */
    uint8_t         prio;    /*  25 */
    uint8_t         res;     /*  26 1: woken by what it waited on (0: the timeout) */
    uint8_t         pad;
    uint32_t        ctx[15]; /*  28 d0-d7 a0-a6 */
    uint32_t        emac[8]; /*  88 MACSR ACC0-3 ACCEXT01 ACCEXT23 MASK, while another task has the EMAC */
} rt_task;

#define RT_F_WN    0x01      /* waits for a notification */
#define RT_F_SUSP  0x02      /* suspended (vTaskSuspend) */
#define RT_F_MAC   0x04      /* it uses the EMAC (not RT_NOMAC) */

/* a mutex or a binary semaphore */
typedef struct rt_sem {
    rt_task  *owner;         /* the mutex's owner, NULL: free */
    uint32_t  waiters;       /* their bits */
    uint8_t   kind;          /* 0 mutex, 1 binary semaphore */
    uint8_t   count;         /* the binary semaphore's */
    uint8_t   heap, pad;
} rt_sem;

/* ---------------------------------------------------------------- the scheduler's state (start.S vbr_sram: SRAM first) */
extern rt_task *volatile rt_cur;              /* the running task; NULL: the idle loop, or not started */
extern volatile uint32_t rt_ready, rt_sleep, rt_ticks, rt_until, rt_lock, rt_crit;
extern rt_task *rt_tcb[RT_TASKS];             /* by RT_HASH(bit) */
extern uint32_t rt_kstack[RT_KSTACK / 4];     /* (rt.c) */
extern volatile uint32_t rt_idle_n;           /* the idle loop's passes (the CPU logs' free spins) */

#define RT_HASH(b)  ((((uint32_t)(b) * 0x0F65u) >> 12) & 15u)   /* de Bruijn: 16 one-bit values, 16 slots */
#define RT_TCB(b)   (rt_tcb[RT_HASH(b)])

/* ---------------------------------------------------------------- the native calls */
typedef void (*TaskFunction_t)(void *);
rt_task  *rt_create(rt_task *t, TaskFunction_t fn, const char *name, void *arg, uint32_t *stack, uint32_t words,
                    unsigned prio);      /* t NULL: from rt_tpool, then the heap; stack NULL: the heap; prio | RT_NOMAC */
void      rt_start(void) __attribute__((noreturn));
void      rt_delay(uint32_t ticks);
int32_t   rt_delay_until(uint32_t *prev, uint32_t inc);
uint32_t  rt_notify_take(int clear, uint32_t timeout);
void      rt_notify_give(rt_task *t);
void      rt_notify_give_isr(rt_task *t, long *woken);
void      rt_suspend(rt_task *t);
void      rt_resume(rt_task *t);
/* no switch until rt_unlock_all (interrupts still in): one add, inline */
static inline void rt_lock_all(void) { rt_lock++; }
long      rt_unlock_all(void);
rt_sem   *rt_sem_init(rt_sem *s, int kind);  /* s NULL: from the heap */
void      rt_sem_free(rt_sem *s);
long      rt_sem_take(rt_sem *s, uint32_t timeout);
long      rt_sem_give(rt_sem *s);
long      rt_sem_give_isr(rt_sem *s);       /* from the tick: no switch here (1: it woke a task; the tick switches) */
const char *rt_name(rt_task *t);
uint32_t  rt_idle_us(void);                  /* RT_STATS: the idle loop's CPU time */
uint32_t  rt_stack_used(rt_task *t);         /* RT_STATS: the bytes of t's stack used (0: not RT_STATS) */
void     *pvPortMalloc(size_t n);
void      vPortFree(void *p);
size_t    xPortGetFreeHeapSize(void);
size_t    xPortGetMinimumEverFreeHeapSize(void);   /* (2.1) the least free ever: what the heap really needs */
size_t    xPortGetHeapSize(void);

/* a switch: TRAP #14 (rt_cf.S).  The scratch registers are the caller's to lose: only d2-d7/a2-a6 are saved. */
static inline __attribute__((always_inline)) void rt_yield(void)
{
    __asm volatile ("trap #14" ::: "d0", "d1", "a0", "a1", "memory", "cc");
}

/* ---------------------------------------------------------------- the FreeRTOS names */
typedef long          BaseType_t;
typedef unsigned long UBaseType_t;
typedef uint32_t      TickType_t;
typedef uint32_t      StackType_t;
typedef rt_task      *TaskHandle_t;
typedef rt_task       StaticTask_t;
typedef rt_sem       *SemaphoreHandle_t;
typedef rt_sem        StaticSemaphore_t;
typedef struct { TaskHandle_t xHandle; const char *pcTaskName; uint32_t ulRunTimeCounter; } TaskStatus_t;

#define pdFALSE                 0
#define pdTRUE                  1
#define pdPASS                  1
#define pdFAIL                  0
#define portMAX_DELAY           0xFFFFFFFFUL
#define configTICK_RATE_HZ      1000
#define portTICK_PERIOD_MS      1
#define pdMS_TO_TICKS(ms)       ((TickType_t)(ms))          /* 1 kHz */
#define configMAX_PRIORITIES    RT_PRIOS
#define configMINIMAL_STACK_SIZE 256
#define tskIDLE_PRIORITY        0
#define configMAX_SYSCALL_INTERRUPT_PRIORITY 4
#define taskSCHEDULER_SUSPENDED   0
#define taskSCHEDULER_NOT_STARTED 1
#define taskSCHEDULER_RUNNING     2
#define configASSERT(x)         do { if (!(x)) __asm volatile ("trap #15"); } while (0)

static inline BaseType_t xTaskCreate(TaskFunction_t f, const char *n, uint32_t words, void *a, UBaseType_t p,
                                     TaskHandle_t *h)
{
    rt_task *t = rt_create(NULL, f, n, a, NULL, words, (unsigned)p);
    if (h) *h = t;
    return t ? pdPASS : pdFAIL;
}
static inline TaskHandle_t xTaskCreateStatic(TaskFunction_t f, const char *n, uint32_t words, void *a,
                                             UBaseType_t p, StackType_t *s, StaticTask_t *tcb)
{
    return rt_create(tcb, f, n, a, s, words, (unsigned)p);
}
#define vTaskStartScheduler()          rt_start()
#define vTaskDelay(t)                  rt_delay(t)
#define vTaskDelayUntil(p, i)          ((void)rt_delay_until((p), (i)))
#define xTaskDelayUntil(p, i)          rt_delay_until((p), (i))
#define xTaskGetTickCount()            ((TickType_t)rt_ticks)
#define xTaskGetTickCountFromISR()     ((TickType_t)rt_ticks)
#define xTaskGetCurrentTaskHandle()    ((TaskHandle_t)rt_cur)
#define pcTaskGetName(t)               rt_name(t)
#define vTaskSuspend(t)                rt_suspend(t)
#define vTaskResume(t)                 rt_resume(t)
#define vTaskSuspendAll()              rt_lock_all()
#define xTaskResumeAll()               rt_unlock_all()
#define taskYIELD()                    rt_yield()
#define vTaskNotifyGiveFromISR(t, w)   rt_notify_give_isr((t), (w))
#define ulTaskNotifyTake(c, t)         rt_notify_take((c), (t))
static inline BaseType_t xTaskNotifyGive(TaskHandle_t t) { rt_notify_give(t); return pdPASS; }
extern volatile uint8_t rt_started;
#define xTaskGetSchedulerState() \
    (!rt_started ? taskSCHEDULER_NOT_STARTED : rt_lock ? taskSCHEDULER_SUSPENDED : taskSCHEDULER_RUNNING)
UBaseType_t uxTaskGetSystemState(TaskStatus_t *ts, UBaseType_t n, uint32_t *total);

#define xSemaphoreCreateMutex()        rt_sem_init(NULL, 0)
#define xSemaphoreCreateMutexStatic(b) rt_sem_init((b), 0)
#define xSemaphoreCreateBinary()       rt_sem_init(NULL, 1)
#define xSemaphoreTake(s, t)           rt_sem_take((s), (t))
#define xSemaphoreGive(s)              rt_sem_give(s)
#define vSemaphoreDelete(s)            rt_sem_free(s)
#define xSemaphoreCreateBinaryStatic(b) rt_sem_init((b), 1)
/* (2.1) no queues: the panel's events are a ring filled by the tick (panel.c), the only queue there was */

/* interrupts: IPL 4 (the tick is 3, QSPI 4; the audio's 5-7 stay open), FreeRTOS's critical sections */
#define portDISABLE_INTERRUPTS()   __asm volatile ("move.w #0x2400,%%sr" ::: "memory", "cc")
#define portENABLE_INTERRUPTS()    __asm volatile ("move.w #0x2000,%%sr" ::: "memory", "cc")
#define taskDISABLE_INTERRUPTS()   portDISABLE_INTERRUPTS()
#define taskENABLE_INTERRUPTS()    portENABLE_INTERRUPTS()
#define taskENTER_CRITICAL()       do { portDISABLE_INTERRUPTS(); rt_crit++; } while (0)
#define taskEXIT_CRITICAL()        do { if (--rt_crit == 0) portENABLE_INTERRUPTS(); } while (0)
#define portENTER_CRITICAL()       taskENTER_CRITICAL()
#define portEXIT_CRITICAL()        taskEXIT_CRITICAL()

/* the kernel's hooks */
void vApplicationStackOverflowHook(TaskHandle_t t, char *name);   /* panic.c */
void vApplicationMallocFailedHook(void);                          /* panic.c */

#ifdef __cplusplus
}
#endif

#endif /* RTOS_H */
