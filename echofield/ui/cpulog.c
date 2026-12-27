/* SPDX-License-Identifier: MIT
 * ECHOFIELD on the DP-008EX: the CPU and effects log (diagnostic, `make image LOG=1`; not with CHECK=1: the DSP's
 * runtime does not fit its 8 KB with both its reports and its boot check).
 * Once a second one line into RAM, every 10 s appended to /CPU.LOG (from the UI task: no file access from
 * the audio); at power off the rest.  The kernel's own log is /KERNEL.LOG.
 *
 * Columns:
 *   t        seconds since boot
 *   tot      the whole CPU, %: 100 - the free time (the idle loop's passes, k2.1 rt_idle_n, against their count at
 *            boot with the audio not started)
 *   app      ECHOFIELD's render + post stage, % of real time;  a w  the guard's mean / worst block (%)
 *   g        grains sounding / max (! some shed);  ov un  audio overloads / underruns (kernel totals)
 *   in       the codec's input (kernel 1.59): on, interrupts a second, PDIR1 overruns, frames lost (totals); the
 *            input into the chain (ef_in_mix): mx 1 heard, w the last second's worst slack (frames: 24 after a
 *            measure), lag the frames in its ring at the last read, cut reads without their frames, mv moves (totals)
 *   pk       the levels along the chain, the last second's peaks, 32768 = full scale (ef_levels): ca cb the
 *            codec's input A and B, dr the bus after the gate (the drone), ad the input as added, ch the bus into the filter
 *            (after the tape), id the input's dry (in dry) as added, dy the dry out, sd the send, mx the dry + the DSP's return, o the output; full the
 *            input's frames at full gain (22050 = all the second); gt the play gain, df the dry factor, ms the
 *            master, tp the tape's mix (Q15, now)
 *   fxp      the DSP effect's values as sent (ef.h FXP_*: time fb echo ping rev t60 damp shim dry width)
 *   fx ...   the DSP's report (kernel dspfx_stats): up / DOWN, the module's name, d the rate divider (2 = 22.05 kHz),
 *            m the mode, st reports seen, L the DSP's load, mx its longest block (us), ov un the link's PDIR2 overruns
 *            / PDOR3 underruns on the DSP, in out the DSP's input / output peaks (16-bit), c commands, ld loads, f,
 *            pool, gap the longest time the DSP did not look at the link (us) @ where (1 loop top, 2 before the
 *            module, 3 inside the module, 4 commands), stl stalls, x exception format @ pc, rx bytes / bad
 *   snd ...  the main CPU's side of the link: i send interrupts, u send underruns, d frames dropped, x IIS2 TX
 *            under/overruns, sr send resyncs, rr return resyncs, st storm, lat the wet latency (frames)
 *   k hb irq the kernel's audio task without the app, its half-rate stage, the audio interrupts' bodies / a second
 *   hp       the heap's peak, KB (k2.1: of 1024, to size it)
 *   tk       each task's share (the scheduler's run-time stats)
 * A line starting with '#' comes first and whenever what plays changes (preset, sample, play, freeze, rec from).
 */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "kernel.h"
#include "audio.h"
#include "dspfx.h"
#include "FreeRTOS.h"
#include "task.h"
#include "ff.h"
#include "cpulog.h"

#ifdef EF_CPULOG

#define LOGF "/CPU.LOG"                  /* the card's root, with KERNEL.LOG and AUDIO.LOG */
#define BUF  6144

static uint32_t cal;                     /* spins a second with nothing else running */
static char buf[BUF];
static uint32_t blen, t_last, s_last, n_lines, app_last, irq_last;
static struct audio_prof ap_last;


static void put(const char *fmt, ...)
{
    va_list ap;
    int n;
    if (blen >= BUF - 1) return;
    va_start(ap, fmt);
    n = vsnprintf(buf + blen, BUF - blen, fmt, ap);
    va_end(ap);
    if (n > 0) blen += (uint32_t)n < BUF - blen ? (uint32_t)n : BUF - 1 - blen;
}

void cpulog_flush(void)
{
    FIL f;
    UINT w;
    if (!blen || !fs_mounted()) return;
    if (f_open(&f, LOGF, FA_WRITE | FA_OPEN_APPEND) == FR_OK) {
        f_write(&f, buf, blen, &w);
        f_close(&f);
    }
    blen = 0;
}

/* tenths of a percent: part of whole (both in the same unit, whole < 4.29e6 or scaled down first) */
static uint32_t tenths(uint32_t part, uint32_t whole)
{
    while (part > 4000000u || whole > 4000000u) part >>= 1, whole >>= 1;
    return whole ? part * 1000u / whole : 0;
}
static void pc(const char *name, uint32_t t)
{
    put(" %s%u.%u", name, (unsigned)(t / 10), (unsigned)(t % 10));
}

#define NT 16
static TaskStatus_t ts[NT];
static struct { TaskHandle_t h; uint32_t rt; } tprev[NT];
static void tasks(uint32_t el)
{
    UBaseType_t n = uxTaskGetSystemState(ts, NT, NULL), i, j;
    put(" | tk");
    for (i = 0; i < n; i++) {
        uint32_t d = ts[i].ulRunTimeCounter, m;
        for (j = 0; j < NT; j++)
            if (tprev[j].h == ts[i].xHandle) { d -= tprev[j].rt; break; }
        if (j == NT)
            for (j = 0; j < NT; j++)
                if (!tprev[j].h) { tprev[j].h = ts[i].xHandle; break; }
        if (j < NT) tprev[j].rt = ts[i].ulRunTimeCounter;
        m = tenths(d, el);                       /* (the run-time counter is cpu_us) */
        if (m) pc(ts[i].pcTaskName, m);
    }
}

/* the kernel's audio profile (prof_t counts, PROF_HZ): the task without the app, its half-rate stage, the
 * interrupts' bodies and how many a second */
static void kprof(uint32_t el)
{
    struct audio_prof a;
    uint32_t elp = el / 8u * (PROF_HZ / 125000u);   /* el (us) in prof counts: PROF_HZ / 1e6 = 8.75 */
    audio_prof(&a);
    put(" | k");
    pc("", tenths((a.task - ap_last.task) - (a.app - ap_last.app), elp));
    put(" hb");
    pc("", tenths(a.fill - ap_last.fill, elp));
    put(" irq");
    pc("", tenths(a.isr - ap_last.isr, elp));
    put("/%u", (unsigned)((a.isr_n - ap_last.isr_n) * 1000u / (el / 1000u ? el / 1000u : 1u)));
    ap_last = a;
}

void cpulog_init(void)
{
    uint32_t a, t;
    /* (k2.1) the free spins: the idle loop's passes (rt_idle_n), no spinning task */
    vTaskDelay(pdMS_TO_TICKS(20));
    a = rt_idle_n;
    t = cpu_us();
    vTaskDelay(pdMS_TO_TICKS(300));          /* the audio not started yet: nearly all of it free */
    cal = (rt_idle_n - a) * 10u / ((cpu_us() - t) / 100000u ? (cpu_us() - t) / 100000u : 1u);   /* a second */
    t_last = cpu_us();
    s_last = rt_idle_n;
    put("=== %s, kernel %s: cpu log, 1 line/s (ui/cpulog.c); free spins/s %u\r\n", app_name, KERNEL_VERSION,
        (unsigned)cal);
}

void cpulog_context(const char *c)
{
    static char prev[200];
    if (!strcmp(c, prev)) return;
    snprintf(prev, sizeof prev, "%s", c);
    put("%5u.%u # %s\r\n", (unsigned)(uptime_ms() / 1000), (unsigned)(uptime_ms() / 100 % 10), c);
}

void cpulog_poll(const struct cpulog_app *s)
{
    uint32_t now = cpu_us(), el = now - t_last, sp, fr, k;
    char fx[240];
    ef_levels_t lv;
    if (el < 1000000u) return;
    ef_levels(&lv);                       /* (here: its peaks are the whole second's) */
    sp = rt_idle_n - s_last;
    fr = cal ? tenths(sp, cal / 1000u * (el / 1000u)) : 0;   /* free, 0.1 % (cal x el / 1e6 spins expected) */
    if (fr > 1000u) fr = 1000u;
    put("%5u", (unsigned)(uptime_ms() / 1000));
    pc("tot", 1000u - fr);
    pc("app", tenths(s->app_us - app_last, el));
    put(" a%u w%u | g%u/%u%s ov%u un%u | in%u %u/s ov%u lost%u mx%u w%d lag%d cut%u mv%u | fxp", (unsigned)s->ld_mean,
        (unsigned)s->ld_worst, (unsigned)s->grains, (unsigned)s->max_grains, s->shed ? "!" : "", (unsigned)audio_overloads,
        (unsigned)audio_underruns, (unsigned)s->in_on, (unsigned)((audio_input_irqs - irq_last) * 1000u / (el / 1000u)),
        (unsigned)audio_input_over, (unsigned)audio_input_lost, (unsigned)s->inx.on, (int)s->inx.worst, (int)s->inx.lag,
        (unsigned)s->inx.cuts, (unsigned)s->inx.moves);
    put(" | pk ca%d cb%d dr%d ad%d ch%d id%d dy%d sd%d mx%d o%d full%u gt%d df%d ms%d tp%d", (int)lv.ca, (int)lv.cb, (int)lv.drone, (int)lv.add,
        (int)lv.chain, (int)lv.indry, (int)lv.dry, (int)lv.send, (int)lv.mix, (int)lv.out, (unsigned)lv.full, (int)lv.gate,
        (int)lv.dry_f, (int)lv.master, (int)lv.tape);
    for (k = 0; k < FXP_N; k++) put(" %d", s->fxp[k]);
    dspfx_stats(fx, sizeof fx);
    put("%s", fx);
    kprof(el);
    put(" | hp%u", (unsigned)((xPortGetHeapSize() - xPortGetMinimumEverFreeHeapSize()) >> 10));   /* (k2.1) the heap's peak, KB */
    tasks(el);
    put("\r\n");
    app_last = s->app_us;
    irq_last = audio_input_irqs;
    t_last = now;
    s_last = rt_idle_n;
    if (++n_lines % 10u == 0) cpulog_flush();
}

#else
void cpulog_init(void) {}
void cpulog_context(const char *c) { (void)c; }
void cpulog_poll(const struct cpulog_app *s) { (void)s; }
void cpulog_flush(void) {}
#endif
