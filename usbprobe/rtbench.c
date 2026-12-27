/* SPDX-License-Identifier: MIT
 * usbprobe: the kernel's own costs on the chip, into /RTBENCH.TXT (the card's root) at boot, after EMUCAL.TXT.
 * README.md "Kernel costs".  The lines are EMUCAL.TXT's ("name value unit # what"): tools/calcmp.py compares the
 * chip's file with the emulator's (emu/tools/chipcal.sh RTBENCH.TXT).
 *
 * The probe: a loop in SRAM0 reads TIMER0 (PROF_HZ: 16 CPU cycles a count) and adds up every jump of GAP counts or
 * more, the time something else took (an interrupt, another task), less the loop's own pass.  It runs as a task at
 * the top priority (7, the panel's: the panel task suspended) with the interrupt mask raised, so only the levels
 * above the mask come in: 7 DMA0, 6 the send / DMA1 / the input, 5 UART, 4 QSPI, 3 the tick, 2 DMAC.  Two windows
 * one level apart give that level's cost; divided by its interrupts (the kernel's counters) a cost each.  The probe
 * runs on its task's stack in the SDRAM (the heap, as most tasks') or on a stack in SRAM1 (probe_on: the SP moved
 * for the window): an interrupt saves what it saves on the stack it comes on.
 *
 * Each figure is measured both ways where there are two:
 *   - the level-6 entry of 1.59 (the handler's registers on the interrupted stack: send_isr_old) or 1.60's
 *     (ISR6_ENTRY: on the kernel's stack, 2.1), the vector switched for the window;
 *   - (kernel 2.0, the rt scheduler) task switches by notification, a task of priority 5 and one of 4 handing the
 *     CPU to each other (the audio paused), their stacks and control blocks in the SDRAM or in SRAM1, the I-cache
 *     warm or emptied before each;
 *   - the CPU everything else takes at rest (the probe above the idle loop only), with either level-6 entry.
 * While the probe holds a mask of 3 or more the tick stops: the audio task starves (underruns, silence).
 */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "mempool.h"
#include "audio.h"
#include "FreeRTOS.h"
#include "task.h"
#include "rtbench.h"

#define CYC      16u                     /* CPU cycles a TIMER0 count (140 MHz / 8.75 MHz) */
#define GAP      3u                      /* counts: a jump this long is someone else's time */
#define WIN      (PROF_HZ / 4u)          /* a window: 250 ms */
#define TOP      (configMAX_PRIORITIES - 1)
#define STK      256u                    /* words, a test task's stack */
#define PING     5u                      /* the switches' pair: the ping above the pong, both above the app (2) */
#define PONG     4u
#define INT_BASE 64u                     /* audio.c: secondary interrupt n = vector 64 + n */
#define INT_SEND 3u                      /* IIS2 TX empty: the effect send */
#define INT_IN   0u                      /* PDIR1 full: the codec's input */
#define NYLD     1000u                   /* switches timed */
#define NCRIT    64u                     /* critical sections a run (~25 us: the send interrupt comes every 91) */
#define FILL(i)  (0xDEADBEEFu ^ (uint32_t)(i))

void send_irq(void);                     /* audio.c (1.60): the handlers behind ISR6_ENTRY, and the entries */
void input_irq(void);
void audio_send_isr(void);
void audio_input_isr(void);

/* the 1.59 entry: the handler and its registers on the interrupted stack (8 longs for the send, 13 the input) */
static SRAM_CODE __attribute__((interrupt_handler)) void send_isr_old(void) { send_irq(); }
static SRAM_CODE __attribute__((interrupt_handler)) void input_isr_old(void) { input_irq(); }

static void vec_set(int old)
{
    volatile uint32_t *vbr = kernel_vbr;
    vbr[INT_BASE + INT_SEND] = (uint32_t)(old ? send_isr_old : audio_send_isr);
    vbr[INT_BASE + INT_IN] = (uint32_t)(old ? input_isr_old : audio_input_isr);
}

static inline uint16_t ipl_set(unsigned ipl)
{
    uint16_t sr, n;
    __asm volatile ("move.w %%sr,%0" : "=d"(sr));
    n = (uint16_t)((sr & 0xF8FFu) | (ipl << 8));
    __asm volatile ("move.w %0,%%sr" :: "d"(n) : "memory");
    return sr;
}
static inline void sr_put(uint16_t sr) { __asm volatile ("move.w %0,%%sr" :: "d"(sr) : "memory"); }
/* the CACR the kernel runs with (kboot: the flash loader's) and CINV: the I-cache emptied */
static inline void icache_inv(void) { __asm volatile ("move.l #0x81000500,%%d0\n\tmovec %%d0,%%cacr" ::: "d0", "memory"); }

/* ---------------------------------------------------------------- the probe */
struct win { uint32_t sum, n, mx, el, pass; };

void rtb_probe(struct win *w, uint32_t counts);
SRAM_CODE __attribute__((noinline)) void rtb_probe(struct win *w, uint32_t counts)
{
    uint32_t el = 0, sum = 0, n = 0, mx = 0, pass = 0;
    uint16_t p = TCN0;
    __asm volatile ("" : "+d"(counts));  /* in a register: the loop must not touch its stack (it may be in the SDRAM) */
    while (el < counts) {
        uint16_t t = TCN0, d = (uint16_t)(t - p);
        p = t;
        el += d;
        pass++;
        if (d >= GAP) {
            sum += d;
            n++;
            if (d > mx) mx = d;
        }
    }
    w->sum = sum, w->n = n, w->mx = mx, w->el = el, w->pass = pass;
}

/* the probe on the stack whose top is top (NULL: the task's own); the old SP kept on the new stack's top */
static SRAM_CODE void probe_on(struct win *w, uint32_t counts, uint32_t *top)
{
    if (!top) {
        rtb_probe(w, counts);
        return;
    }
    __asm volatile ("move.l %%sp,-(%0)\n\t"
                    "move.l %0,%%sp\n\t"
                    "move.l %2,-(%%sp)\n\t"
                    "move.l %1,-(%%sp)\n\t"
                    "jsr    rtb_probe\n\t"
                    "addq.l #8,%%sp\n\t"
                    "move.l (%%sp),%%sp"
                    : "+a"(top) : "r"(w), "r"(counts) : "d0", "d1", "a0", "a1", "memory", "cc");
}

/* the time taken, 1/256 count: the jumps less a pass each (the mean of the others) */
static uint32_t stolen256(const struct win *w)
{
    uint32_t np = w->pass - w->n, pm = np ? ((w->el - w->sum) << 8) / np : 0, s = w->sum << 8, k = w->n * pm;
    return s > k ? s - k : 0;
}
/* CPU cycles a second the window lost */
static uint32_t cyc_s(const struct win *w) { return stolen256(w) / (w->el / 1000u) * 8750u / 16u; }
/* events a second over the window */
static uint32_t ev_s(uint32_t ev, const struct win *w) { return ev * 8750u / (w->el / 1000u); }

enum { E_SEND, E_DMA1, E_DMA0, E_IN, E_TICK, E_N };
struct job { unsigned ipl; uint32_t counts, *top; struct win w; uint32_t e[E_N]; };

static void ev_read(uint32_t *e)
{
    e[E_SEND] = audio_send_irqs, e[E_DMA1] = audio_in_irqs, e[E_DMA0] = audio_irqs;
    e[E_IN] = audio_input_irqs, e[E_TICK] = xTaskGetTickCount();
}

static TaskHandle_t waiter;
static struct job *volatile cur;

/* the counters are read outside the raised mask */
static SRAM_CODE void probe_task(void *arg)
{
    (void)arg;
    for (;;) {
        struct job *j;
        uint32_t e0[E_N], k;
        uint16_t sr;
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        j = cur;
        ev_read(e0);
        sr = ipl_set(j->ipl);
        probe_on(&j->w, j->counts, j->top);
        sr_put(sr);
        ev_read(j->e);
        for (k = 0; k < E_N; k++)
            j->e[k] -= e0[k];
        xTaskNotifyGive(waiter);
    }
}

static uint32_t stk_probe[STK] SRAM1_BSS;    /* the probe's stack in SRAM1 */

/* a window: s = 1 on the stack in SRAM1 */
static void run(TaskHandle_t t, struct job *j, unsigned ipl, uint32_t counts, unsigned s)
{
    j->ipl = ipl, j->counts = counts, j->top = s ? stk_probe + STK : NULL;
    cur = j;
    xTaskNotifyGive(t);
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
}

/* ---------------------------------------------------------------- task switches */
/* kernel 2.0: a yield goes to the top ready task, never to one of the same priority (no round robin): the switch is
 * timed between a ping (PING) and a pong (PONG).  A round: the ping gives the pong a notification and takes one (it
 * blocks: to the pong), the pong takes its own (there) and gives the ping one (the ping is above: back to it).  Two
 * switches and four calls; self: the ping yields to itself (TRAP #14, the save, the dispatch, the load). */
struct yjob { uint32_t n, sum, min; int cold, self; TaskHandle_t pong; volatile int wake, stop; };

static SRAM_CODE void ping_task(void *arg)
{
    struct yjob *y = arg;
    for (;;) {
        uint32_t i, sum = 0, mn = 0xFFFFu, n, cold, self;
        TaskHandle_t pong;
        uint16_t p;
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (y->wake) {                   /* woken by its delay every tick, until stopped (rt_wake) */
            cold = (uint32_t)y->cold;
            while (!y->stop) {
                if (cold)
                    icache_inv();
                vTaskDelay(1);
            }
            xTaskNotifyGive(waiter);
            continue;
        }
        n = y->n + 4u, cold = (uint32_t)y->cold, self = (uint32_t)y->self, pong = y->pong;
        __asm volatile ("" : "+d"(n), "+d"(cold), "+d"(self));   /* in registers: the loop reads no memory of its own */
        p = TCN0;
        for (i = 0; i < n; i++) {
            uint16_t t, d;
            if (cold)
                icache_inv();
            if (self) {
                taskYIELD();
            } else {
                xTaskNotifyGive(pong);
                ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            }
            t = TCN0;
            d = (uint16_t)(t - p);
            p = t;
            if (i >= 4u) {
                sum += d;
                if (d < mn) mn = d;
            }
        }
        y->sum = sum, y->min = mn;
        xTaskNotifyGive(waiter);
    }
}

static SRAM_CODE void pong_task(void *arg)
{
    TaskHandle_t *ping = arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        xTaskNotifyGive(*ping);
    }
}

static struct yjob yj[2];
static TaskHandle_t yt[2], pt2[2];       /* 0: the SDRAM pair; 1: the SRAM1 pair (ping, pong) */

/* cycles x10 a switch (self: a yield), mean and least */
static void yields(int pair, int self, int cold, uint32_t *mean10, uint32_t *min10)
{
    uint32_t per = self ? 1u : 2u;
    yj[pair].n = NYLD, yj[pair].cold = cold, yj[pair].self = self, yj[pair].pong = pt2[pair], yj[pair].wake = 0;
    xTaskNotifyGive(yt[pair]);
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    *mean10 = yj[pair].sum * CYC * 10u / (NYLD * per);
    *min10 = yj[pair].min * CYC * 10u / per;
}

/* ---------------------------------------------------------------- critical sections, calls */
static SRAM_CODE uint32_t crit_t(int kind, int cold)
{
    uint32_t i;
    TaskHandle_t me = xTaskGetCurrentTaskHandle();
    uint16_t a = TCN0, b;
    for (i = 0; i < NCRIT; i++) {
        if (cold)
            icache_inv();
        if (kind == 1) {
            taskENTER_CRITICAL();
            taskEXIT_CRITICAL();
        } else if (kind == 2) {
            vTaskSuspendAll();
            xTaskResumeAll();
        } else if (kind == 3) {
            xTaskNotifyGive(me);
            ulTaskNotifyTake(pdTRUE, 0);
        }
        __asm volatile ("" ::: "memory");
    }
    b = TCN0;
    return (uint16_t)(b - a);
}
/* cycles x10 a pair, best of 5, the empty loop taken off */
static uint32_t crit10(int kind, int cold)
{
    uint32_t best = 0xFFFFFFFFu, base = 0xFFFFFFFFu, r, t;
    for (r = 0; r < 5; r++) {
        t = crit_t(0, cold);
        if (t < base) base = t;
        t = crit_t(kind, cold);
        if (t < best) best = t;
    }
    return best > base ? (best - base) * CYC * 10u / NCRIT : 0;
}

/* ---------------------------------------------------------------- output */
static rtb_out_fn out;

static void put(const char *name, uint32_t v10, const char *unit, const char *what)
{
    char s[200];
    snprintf(s, sizeof s, "%-14s %u.%u %s # %s", name, (unsigned)(v10 / 10u), (unsigned)(v10 % 10u), unit, what);
    out(s);
}
/* v100: two decimals */
static void put2(const char *name, uint32_t v100, const char *unit, const char *what)
{
    char s[200];
    snprintf(s, sizeof s, "%-14s %u.%02u %s # %s", name, (unsigned)(v100 / 100u), (unsigned)(v100 % 100u), unit, what);
    out(s);
}
static void put_i(const char *name, uint32_t v, const char *unit, const char *what)
{
    char s[200];
    snprintf(s, sizeof s, "%-14s %u %s # %s", name, (unsigned)v, unit, what);
    out(s);
}
/* (a - b) cycles a second over n a second: x10 */
static uint32_t per10(uint32_t a, uint32_t b, uint32_t n)
{
    return n && a > b ? (a - b) / n * 10u + (a - b) % n * 10u / n : 0;
}

static void in_null(const int32_t *lr, uint32_t frames, void *ctx) { (void)lr, (void)frames, (void)ctx; }

static StackType_t stk_sr[2][STK] SRAM1_BSS;   /* the SRAM1 pair's stacks and control blocks */
static StaticTask_t tcb_sr[2] SRAM1_BSS;
static StaticTask_t tcb_pr[2] SRAM1_BSS;       /* (2.1) the probes' control blocks (RT_POOL 0 here: the heap otherwise;
                                                 * 2.0 gave them rt_tpool's, in SRAM), their stacks on the heap */

void rtbench_run(rtb_out_fn o)
{
    static struct job w6[2], w5[2][2], w5i[2][2], w3[2], w2[2], wr[2], wk[4];
    TaskHandle_t pt, low;
    uint32_t i, s, e, m10, n10, l6[2][2], c6, c5;
    char nm[24], wh[120];

    out = o;
    waiter = xTaskGetCurrentTaskHandle();
    pt = rt_create(&tcb_pr[0], probe_task, "prb", NULL, NULL, STK, TOP);
    low = rt_create(&tcb_pr[1], probe_task, "prb_lo", NULL, NULL, STK, tskIDLE_PRIORITY + 1);
    xTaskCreate(ping_task, "ping_sd", STK, &yj[0], PING, &yt[0]);
    xTaskCreate(pong_task, "pong_sd", STK, &yt[0], PONG, &pt2[0]);
    yt[1] = xTaskCreateStatic(ping_task, "ping_sr", STK, &yj[1], PING, stk_sr[0], &tcb_sr[0]);
    pt2[1] = xTaskCreateStatic(pong_task, "pong_sr", STK, &yt[1], PONG, stk_sr[1], &tcb_sr[1]);
    if (!pt || !low || !yt[0] || !yt[1] || !pt2[0] || !pt2[1]) {
        out("# rtbench: a task could not be created");
        return;
    }
    snprintf(wh, sizeof wh, "# RTBENCH: kernel %s (rt), the probe's windows %u ms, a cycle = 1/140 us", KERNEL_VERSION,
             (unsigned)(WIN / (PROF_HZ / 1000u)));
    out(wh);
    for (i = 0; i < 200 && lcd_busy(); i++)
        delay_ms(1);
    panel_suspend(1);
    {   /* (2.1) the kernel's stack (the tick's with the panel's scan, the idle loop's, the level-6 handlers') under
         * its magic, at mask 6: none of them runs */
        uint16_t sr = ipl_set(6);
        for (i = 1; i < RT_KSTACK / 4u; i++)
            rt_kstack[i] = FILL(i);
        sr_put(sr);
    }

    /* level 7 alone (mask 6), then 6 and 7 (mask 5) with either entry; s: the probe's stack (0 SDRAM, 1 SRAM1).
     * (2.1) The audio task is masked there: the send's ring ran dry and every interrupt took the rare path (the
     * C one through ISR6_ENTRY); audio_send_bench keeps it full, as in an app, the common path timed (and the send
     * unparked: no render here, its ring only zeros: audio.c send_park; a few blocks for the audio task to see it) */
    audio_send_bench = 1;
    vTaskDelay(20);
    for (s = 0; s < 2; s++) {
        run(pt, &w6[s], 6, WIN, s);
        for (e = 0; e < 2; e++) {
            vec_set((int)e);
            run(pt, &w5[s][e], 5, WIN, s);
        }
        vec_set(0);
        c6 = cyc_s(&w6[s].w);
        for (e = 0; e < 2; e++) {
            struct job *j = &w5[s][e];
            c5 = cyc_s(&j->w);
            l6[s][e] = per10(c5, c6, ev_s(j->e[E_SEND] + j->e[E_DMA1], &j->w));
        }
    }
    audio_send_bench = 0;
    put("rt_dma0_cyc", per10(cyc_s(&w6[0].w), 0, ev_s(w6[0].e[E_DMA0], &w6[0].w)), "cyc",
        "DMA0's interrupt (level 7, 344.5 a second), the probe's stack in the SDRAM");
    put_i("rt_send_hz", ev_s(w5[0][0].e[E_SEND], &w5[0][0].w), "Hz", "the send's interrupts a second (11025 expected)");
    put("rt_l6_old_sd", l6[0][1], "cyc", "a level-6 interrupt (the send, DMA1), the 1.59 entry, on a stack in the SDRAM");
    put("rt_l6_new_sd", l6[0][0], "cyc", "the same, the 1.60 entry (ISR6_ENTRY: onto the kernel's stack)");
    put("rt_l6_old_sr", l6[1][1], "cyc", "the 1.59 entry, the interrupted stack in SRAM1");
    put("rt_l6_new_sr", l6[1][0], "cyc", "the 1.60 entry, the interrupted stack in SRAM1");
    {   /* what 1.60 saves at 44.1 kHz: the difference a send interrupt x their rate, % of the CPU x100 */
        uint32_t d = l6[0][1] > l6[0][0] ? l6[0][1] - l6[0][0] : 0, hz = ev_s(w5[0][0].e[E_SEND], &w5[0][0].w);
        put("rt_l6_gain", d * hz / 1400000u, "%", "(1.59 - 1.60 on a stack in the SDRAM) x the send's rate: the CPU 1.60 saves");
    }

    /* the input on (14,700 interrupts a second): mask 5 again, either entry; the input's cost = the difference */
    audio_input_start(in_null, NULL);
    delay_ms(30);
    for (s = 0; s < 2; s++)
        for (e = 0; e < 2; e++) {
            vec_set((int)e);
            run(pt, &w5i[s][e], 5, WIN, s);
        }
    vec_set(0);
    audio_input_stop();
    {
        uint32_t hz = ev_s(w5i[0][0].e[E_IN], &w5i[0][0].w);
        put_i("rt_in_hz", hz, "Hz", hz ? "the input's interrupts a second (~14700 expected)" :
              "the input's interrupts a second: NONE (the emulator has no PDIR1)");
        for (s = 0; s < 2; s++)
            for (e = 0; e < 2; e++) {
                struct job *j = &w5i[s][e];
                snprintf(nm, sizeof nm, "rt_in_%s_%s", e ? "old" : "new", s ? "sr" : "sd");
                snprintf(wh, sizeof wh, "the input's interrupt, the %s entry, the interrupted stack in %s",
                         e ? "1.59" : "1.60", s ? "SRAM1" : "the SDRAM");
                put(nm, per10(cyc_s(&j->w), cyc_s(&w5[s][e].w), ev_s(j->e[E_IN], &j->w)), "cyc", wh);
            }
        put_i("rt_in_over", audio_input_over, "n", "PDIR1 overruns since boot (the interrupt late)");
    }

    /* the tick (level 3): mask 2 against mask 3, the probe on top (nothing else runs) */
    for (s = 0; s < 2; s++) {
        run(pt, &w3[s], 3, WIN, s);
        run(pt, &w2[s], 2, WIN, s);
        snprintf(nm, sizeof nm, "rt_tick_%s", s ? "sr" : "sd");
        snprintf(wh, sizeof wh, "the tick's interrupt (1 kHz: rt_tick, the jog; no timeout due), "
                 "the interrupted stack in %s", s ? "SRAM1" : "the SDRAM");
        put(nm, per10(cyc_s(&w2[s].w), cyc_s(&w3[s].w), ev_s(w2[s].e[E_TICK], &w2[s].w)), "cyc", wh);
    }
    put_i("rt_tick_hz", ev_s(w2[0].e[E_TICK], &w2[0].w), "Hz", "ticks a second (1000 expected)");

    /* task switches: the ping and the pong (the audio paused: its task would come in every 2 ms) */
    audio_pause(1);
    for (s = 0; s < 2; s++)
        for (e = 0; e < 2; e++) {
            yields((int)s, 0, (int)e, &m10, &n10);
            snprintf(nm, sizeof nm, "rt_sw_%s%s", s ? "sr" : "sd", e ? "_cold" : "");
            snprintf(wh, sizeof wh, "a task switch by notification (half a ping-pong round: give, take, the switch), "
                     "stacks and control blocks in %s, the I-cache %s; least %u.%u", s ? "SRAM1" : "the SDRAM",
                     e ? "emptied before each" : "warm", (unsigned)(n10 / 10u), (unsigned)(n10 % 10u));
            put(nm, m10, "cyc", wh);
        }
    for (e = 0; e < 2; e++) {
        yields(0, 1, (int)e, &m10, &n10);
        put(e ? "rt_yld_self_c" : "rt_yld_self", m10, "cyc",
            e ? "a yield back to the same task, the I-cache emptied" : "a yield back to the same task (TRAP #14, "
            "the save, the dispatch, the load)");
    }
    /* (2.0) what a periodic task costs the scheduler: the ping woken by vTaskDelay(1) every tick (the tick's
     * wake-up, the switch in, the call, the switch out), the low probe under it at mask 0 (a raised mask would
     * look like an interrupt handler to the tick: no switch), against the same window
     * with the ping idle; and from it the scheduler's share of the CPU with a kernel's periodic load (the tick, the
     * audio task woken every 2 ms; 2.1: the panel scans in the tick, no task) */
    {   /* k: 0 the SDRAM pair (stack, control block, context in the SDRAM: a heap task's), warm; 1 the same, cold;
         * 2 the SRAM1 pair (as the audio task) */
        static const char *const nm3[3] = { "rt_wake_sd", "rt_wake_sd_c", "rt_wake_sr" };
        uint32_t base, w10[3], k, t10 = per10(cyc_s(&w2[0].w), cyc_s(&w3[0].w), ev_s(w2[0].e[E_TICK], &w2[0].w));
        run(low, &wk[0], 0, WIN, 0);
        base = cyc_s(&wk[0].w);
        for (k = 0; k < 3; k++) {
            struct yjob *y = &yj[k == 2];
            y->wake = 1, y->stop = 0, y->cold = k == 1;
            xTaskNotifyGive(yt[k == 2]);
            run(low, &wk[1 + k], 0, WIN, 0);
            y->stop = 1;
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            y->wake = 0;
            w10[k] = per10(cyc_s(&wk[1 + k].w), base, ev_s(wk[1 + k].e[E_TICK], &wk[1 + k].w));
            snprintf(wh, sizeof wh, "a task woken by vTaskDelay(1) each tick (the wake-up, two switches, the call), "
                     "its stack and control block in %s%s", k == 2 ? "SRAM1" : "the SDRAM",
                     k == 1 ? ", the I-cache emptied before each" : "");
            put(nm3[k], w10[k], "cyc", wh);
        }
        /* 1000 ticks + 500 wake-ups a second (the audio every 2 ms; 2.0 had the panel's 500 more): % of 140 MHz,
         * x100 */
        put2("rt_sched_pct", (t10 + w10[2] / 2u) / 140u, "%",
             "the scheduler's CPU at the kernel's periodic load: 1000 ticks + 500 wake-ups of an SRAM task a second");
        put2("rt_sched_pct_sd", (t10 + w10[0] / 2u) / 140u, "%", "the same, the task woken in the SDRAM (a heap task)");
        /* (2.1) the panel's scan in the tick: the same window with it on, against base (off), per pass (2 ticks) */
        panel_suspend(0);
        run(low, &wk[0], 0, WIN, 0);
        panel_suspend(1);
        put("rt_panel", 2u * per10(cyc_s(&wk[0].w), base, ev_s(wk[0].e[E_TICK], &wk[0].w)), "cyc",
            "the panel's scan, a pass every 2 ticks (panel_tick in the tick: keys, a pot, the LEDs; 2.0: a task)");
    }
    audio_pause(0);
    panel_suspend(0);

    put("rt_crit", crit10(1, 0), "cyc", "taskENTER_CRITICAL + taskEXIT_CRITICAL (inline: a move to SR, a count)");
    put("rt_crit_cold", crit10(1, 1), "cyc", "the same, the I-cache emptied before each");
    put("rt_lock_pair", crit10(2, 0), "cyc", "vTaskSuspendAll + xTaskResumeAll (the heap's lock)");
    put("rt_api_pair", crit10(3, 0), "cyc", "xTaskNotifyGive to itself + ulTaskNotifyTake(0): two calls, no switch");
    put("rt_api_pair_c", crit10(3, 1), "cyc", "the same, the I-cache emptied before each");

    /* at rest: the probe above the idle task only, mask 0: everything else's share of the CPU, either entry */
    for (e = 0; e < 2; e++) {
        uint32_t u0 = cpu_us(), us;
        vec_set((int)e);
        run(low, &wr[e], 0, PROF_HZ, 0);
        us = cpu_us() - u0;
        snprintf(nm, sizeof nm, "rt_rest_%s", e ? "old" : "new");
        snprintf(wh, sizeof wh, "the CPU the kernel takes at rest (audio, panel, tick, interrupts), the %s entry; "
                 "longest away %u us; window %u us of %u", e ? "1.59" : "1.60",
                 (unsigned)(wr[e].w.mx * 4u / 35u), (unsigned)(wr[e].w.el * 4u / 35u), (unsigned)us);
        put(nm, cyc_s(&wr[e].w) / 140000u, "%", wh);
    }
    vec_set(0);

    for (i = 1; i < RT_KSTACK / 4u; i++)
        if (rt_kstack[i] != FILL(i))
            break;
    put_i("rt_kstack_depth", (RT_KSTACK / 4u - i) * 4u, "B", "the kernel's stack's deepest use (the tick and the "
          "panel's scan, the idle loop, the level-6 handlers, the interrupts on them), of 384 (4 the magic)");
    put_i("rt_underruns", audio_underruns, "frames", "the audio output's underruns since boot (the masked windows)");
    put_i("heap_peak", (uint32_t)((xPortGetHeapSize() - xPortGetMinimumEverFreeHeapSize()) >> 10), "KB",
          "(2.1) the heap's most used since boot, of 1024 (to size it: the rest to the sample pool)");
    put_i("pool_kb", pool_size() >> 10, "KB", "(2.1) the sample pool: 0x10000-0x5F0000 and the SDRAM above the kernel");
}
